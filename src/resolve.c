// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "knowledge_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_error(char *error, size_t size, const char *format, ...) {
    if (!error || size == 0) return;
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(error, size, format, arguments);
    va_end(arguments);
}

static int ascii_equal_fold(char left, char right) {
    if (left >= 'A' && left <= 'Z') left = (char)(left - 'A' + 'a');
    if (right >= 'A' && right <= 'Z') right = (char)(right - 'A' + 'a');
    return left == right;
}

static int suffix_fold(const char *value, const char *suffix) {
    size_t value_size = strlen(value), suffix_size = strlen(suffix);
    if (suffix_size > value_size) return 0;
    const char *tail = value + value_size - suffix_size;
    for (size_t i = 0; i < suffix_size; i++)
        if (!ascii_equal_fold(tail[i], suffix[i])) return 0;
    return 1;
}

static size_t markdown_stem_size(const char *value) {
    size_t size = strlen(value);
    static const char *suffixes[] = {".markdown", ".mdown", ".md"};
    for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); i++)
        if (suffix_fold(value, suffixes[i])) return size - strlen(suffixes[i]);
    return size;
}

static int has_non_markdown_extension(const char *target) {
    const char *base = strrchr(target, '/');
    base = base ? base + 1 : target;
    const char *dot = strrchr(base, '.');
    return dot && dot > base && !suffix_fold(base, ".md")
           && !suffix_fold(base, ".markdown") && !suffix_fold(base, ".mdown");
}

static int path_stem_equals(const char *id, const char *target) {
    size_t id_size = markdown_stem_size(id), target_size = markdown_stem_size(target);
    return id_size == target_size && memcmp(id, target, id_size) == 0;
}

static int basename_stem_equals(const char *id, const char *target) {
    const char *base = strrchr(id, '/');
    base = base ? base + 1 : id;
    const char *target_base = strrchr(target, '/');
    target_base = target_base ? target_base + 1 : target;
    return path_stem_equals(base, target_base);
}

static int normalized_join(const char *base, const char *target,
                           char output[SK_PATH_LIMIT + 1U]) {
    if (!base || !target || strchr(base, '\\') || strchr(target, '\\')) return -1;
    size_t base_size = strlen(base), target_size = strlen(target);
    if (base_size > SK_PATH_LIMIT || target_size > SK_PATH_LIMIT
        || base_size + target_size + 2U > SK_PATH_LIMIT * 2U + 2U) return -1;
    char combined[SK_PATH_LIMIT * 2U + 2U];
    if (target[0] == '/') (void)snprintf(combined, sizeof(combined), "%s", target + 1U);
    else if (base[0]) (void)snprintf(combined, sizeof(combined), "%s/%s", base, target);
    else (void)snprintf(combined, sizeof(combined), "%s", target);

    size_t used = 0, component_count = 0;
    size_t starts[SK_PATH_LIMIT / 2U + 2U];
    char *save = NULL;
    for (char *component = strtok_r(combined, "/", &save); component;
         component = strtok_r(NULL, "/", &save)) {
        if (strcmp(component, ".") == 0 || component[0] == '\0') continue;
        if (strcmp(component, "..") == 0) {
            if (component_count == 0) return -1;
            used = starts[--component_count];
            output[used] = '\0';
            continue;
        }
        size_t size = strlen(component);
        if (component_count >= sizeof(starts) / sizeof(starts[0])
            || used + (used ? 1U : 0U) + size > SK_PATH_LIMIT) return -1;
        starts[component_count++] = used;
        if (used) output[used++] = '/';
        memcpy(output + used, component, size);
        used += size;
        output[used] = '\0';
    }
    if (used == 0) output[0] = '\0';
    return 0;
}

static void source_directory(const sk_note *note, char output[SK_PATH_LIMIT + 1U]) {
    size_t size = strlen(note->id);
    if (size > SK_PATH_LIMIT) size = SK_PATH_LIMIT;
    memcpy(output, note->id, size);
    output[size] = '\0';
    char *slash = strrchr(output, '/');
    if (slash) *slash = '\0';
    else output[0] = '\0';
}

static int exact_path_index(const sk_vault *vault, const char *target, size_t *index_out) {
    for (size_t i = 0; i < vault->note_count; i++) {
        if (strcmp(vault->notes[i].id, target) == 0
            || path_stem_equals(vault->notes[i].id, target)) {
            *index_out = i;
            return 0;
        }
    }
    return -1;
}

static int add_candidate(sk_reference *reference, size_t index) {
    for (size_t i = 0; i < reference->candidate_count; i++)
        if (reference->candidates[i] == index) return 0;
    if (reference->candidate_count == reference->candidate_capacity) {
        size_t next = reference->candidate_capacity ? reference->candidate_capacity * 2U : 4U;
        if (next > SK_MAX_NOTES) next = SK_MAX_NOTES;
        if (next <= reference->candidate_count) { errno = E2BIG; return -1; }
        size_t *grown = realloc(reference->candidates, next * sizeof(*grown));
        if (!grown) return -1;
        reference->candidates = grown;
        reference->candidate_capacity = next;
    }
    reference->candidates[reference->candidate_count++] = index;
    return 0;
}

static int candidate_matches(const sk_note *note, const char *target) {
    if (basename_stem_equals(note->id, target)) return 1;
    for (size_t i = 0; i < note->alias_count; i++)
        if (strcmp(note->aliases[i], target) == 0) return 1;
    return 0;
}

static void set_destination(sk_reference *reference, size_t source, size_t destination) {
    reference->destination_index = destination;
    reference->status = source == destination ? SK_REF_SELF : SK_REF_RESOLVED;
}

static int resolve_markdown(const sk_vault *vault, sk_reference *reference,
                            char *error, size_t error_size) {
    if (reference->target[0] == '\0') {
        set_destination(reference, reference->source_index, reference->source_index);
        return 0;
    }
    if (has_non_markdown_extension(reference->target)) {
        reference->status = SK_REF_ATTACHMENT;
        return 0;
    }
    char base[SK_PATH_LIMIT + 1U], normalized[SK_PATH_LIMIT + 1U] = {0};
    source_directory(&vault->notes[reference->source_index], base);
    if (normalized_join(base, reference->target, normalized) != 0) {
        reference->status = SK_REF_MISSING;
        return 0;
    }
    size_t destination = SIZE_MAX;
    if (exact_path_index(vault, normalized, &destination) == 0)
        set_destination(reference, reference->source_index, destination);
    else reference->status = SK_REF_MISSING;
    (void)error; (void)error_size;
    return 0;
}

static int resolve_wikilink(const sk_vault *vault, sk_reference *reference,
                            char *error, size_t error_size) {
    if (reference->target[0] == '\0') {
        set_destination(reference, reference->source_index, reference->source_index);
        return 0;
    }
    if (has_non_markdown_extension(reference->target)) {
        reference->status = SK_REF_ATTACHMENT;
        return 0;
    }
    char normalized[SK_PATH_LIMIT + 1U] = {0};
    size_t destination = SIZE_MAX;
    if (normalized_join("", reference->target, normalized) == 0
        && exact_path_index(vault, normalized, &destination) == 0) {
        set_destination(reference, reference->source_index, destination);
        return 0;
    }
    char base[SK_PATH_LIMIT + 1U];
    source_directory(&vault->notes[reference->source_index], base);
    if (base[0] && normalized_join(base, reference->target, normalized) == 0
        && exact_path_index(vault, normalized, &destination) == 0) {
        set_destination(reference, reference->source_index, destination);
        return 0;
    }
    if (strchr(reference->target, '/')) {
        reference->status = SK_REF_MISSING;
        return 0;
    }
    for (size_t i = 0; i < vault->note_count; i++) {
        if (candidate_matches(&vault->notes[i], reference->target)
            && add_candidate(reference, i) != 0) {
            set_error(error, error_size, "cannot allocate ambiguous link candidates");
            return -1;
        }
    }
    if (reference->candidate_count == 1U)
        set_destination(reference, reference->source_index, reference->candidates[0]);
    else if (reference->candidate_count > 1U) reference->status = SK_REF_AMBIGUOUS;
    else reference->status = SK_REF_MISSING;
    return 0;
}

int sk_resolve_all(sk_vault *vault, char *error, size_t error_size) {
    if (!vault) return -1;
    for (size_t i = 0; i < vault->reference_count; i++) {
        sk_reference *reference = &vault->references[i];
        if (reference->source_index >= vault->note_count) {
            set_error(error, error_size, "link source is outside the note inventory");
            return -1;
        }
        if (reference->external) {
            reference->status = SK_REF_EXTERNAL;
            continue;
        }
        if (reference->kind == SK_LINK_IMAGE) {
            reference->status = SK_REF_ATTACHMENT;
            continue;
        }
        if (reference->kind == SK_LINK_MARKDOWN) {
            if (resolve_markdown(vault, reference, error, error_size) != 0) return -1;
        } else if (resolve_wikilink(vault, reference, error, error_size) != 0) return -1;
    }
    return 0;
}

int sk_find_note_query(const sk_vault *vault, const char *query, size_t *index_out,
                       char *error, size_t error_size) {
    if (!vault || !query || !query[0] || !index_out || strlen(query) > SK_PATH_LIMIT) {
        set_error(error, error_size, "note query is missing or exceeds bound");
        return -1;
    }
    char normalized[SK_PATH_LIMIT + 1U] = {0};
    size_t exact = SIZE_MAX;
    if (normalized_join("", query, normalized) == 0
        && exact_path_index(vault, normalized, &exact) == 0) {
        *index_out = exact;
        return 0;
    }
    size_t match = SIZE_MAX, count = 0;
    for (size_t i = 0; i < vault->note_count; i++) {
        if (candidate_matches(&vault->notes[i], query)) {
            match = i;
            count++;
        }
    }
    if (count == 1U) {
        *index_out = match;
        return 0;
    }
    set_error(error, error_size, count ? "note query is ambiguous" : "note does not exist");
    return -1;
}
