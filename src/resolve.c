// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "knowledge_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *value;
    size_t size;
    size_t note_index;
} resolver_key;

typedef struct {
    resolver_key *paths;
    resolver_key *basenames;
    resolver_key *aliases;
    size_t path_count;
    size_t basename_count;
    size_t alias_count;
} resolver_index;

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

static int resolver_key_compare(const void *left, const void *right) {
    const resolver_key *a = left, *b = right;
    size_t common = a->size < b->size ? a->size : b->size;
    int compared = memcmp(a->value, b->value, common);
    if (compared != 0) return compared;
    if (a->size < b->size) return -1;
    if (a->size > b->size) return 1;
    if (a->note_index < b->note_index) return -1;
    if (a->note_index > b->note_index) return 1;
    return 0;
}

static int key_to_text_compare(const resolver_key *key, const char *text,
                               size_t text_size) {
    size_t common = key->size < text_size ? key->size : text_size;
    int compared = memcmp(key->value, text, common);
    if (compared != 0) return compared;
    if (key->size < text_size) return -1;
    if (key->size > text_size) return 1;
    return 0;
}

static void resolver_index_free(resolver_index *index) {
    if (!index) return;
    free(index->paths);
    free(index->basenames);
    free(index->aliases);
    memset(index, 0, sizeof(*index));
}

static int resolver_index_build(const sk_vault *vault, resolver_index *index,
                                char *error, size_t error_size) {
    memset(index, 0, sizeof(*index));
    size_t aliases = 0;
    for (size_t i = 0; i < vault->note_count; i++) {
        if (vault->notes[i].alias_count > SIZE_MAX - aliases) {
            set_error(error, error_size, "alias resolver index exceeds bound");
            return -1;
        }
        aliases += vault->notes[i].alias_count;
    }
    if (vault->note_count > SIZE_MAX / sizeof(*index->paths)
        || aliases > SIZE_MAX / sizeof(*index->aliases)) {
        set_error(error, error_size, "resolver index allocation exceeds bound");
        return -1;
    }
    size_t note_allocation = vault->note_count ? vault->note_count : 1U;
    size_t alias_allocation = aliases ? aliases : 1U;
    index->paths = calloc(note_allocation, sizeof(*index->paths));
    index->basenames = calloc(note_allocation, sizeof(*index->basenames));
    index->aliases = calloc(alias_allocation, sizeof(*index->aliases));
    if (!index->paths || !index->basenames || !index->aliases) {
        resolver_index_free(index);
        set_error(error, error_size, "cannot allocate deterministic resolver index");
        return -1;
    }
    index->path_count = vault->note_count;
    index->basename_count = vault->note_count;
    index->alias_count = aliases;
    size_t alias_index = 0;
    for (size_t i = 0; i < vault->note_count; i++) {
        const sk_note *note = &vault->notes[i];
        const char *base = strrchr(note->id, '/');
        base = base ? base + 1 : note->id;
        index->paths[i] = (resolver_key){
            .value = note->id,
            .size = markdown_stem_size(note->id),
            .note_index = i
        };
        index->basenames[i] = (resolver_key){
            .value = base,
            .size = markdown_stem_size(base),
            .note_index = i
        };
        for (size_t j = 0; j < note->alias_count; j++) {
            index->aliases[alias_index++] = (resolver_key){
                .value = note->aliases[j],
                .size = strlen(note->aliases[j]),
                .note_index = i
            };
        }
    }
    qsort(index->paths, index->path_count, sizeof(*index->paths), resolver_key_compare);
    qsort(index->basenames, index->basename_count, sizeof(*index->basenames),
          resolver_key_compare);
    qsort(index->aliases, index->alias_count, sizeof(*index->aliases),
          resolver_key_compare);
    return 0;
}

static void key_range(const resolver_key *keys, size_t count, const char *query,
                      size_t query_size, size_t *start_out, size_t *end_out) {
    size_t low = 0, high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2U;
        if (key_to_text_compare(&keys[middle], query, query_size) < 0)
            low = middle + 1U;
        else high = middle;
    }
    size_t start = low;
    high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2U;
        if (key_to_text_compare(&keys[middle], query, query_size) <= 0)
            low = middle + 1U;
        else high = middle;
    }
    *start_out = start;
    *end_out = low;
}

static int exact_path_index(const resolver_index *index, const char *target,
                            size_t *index_out) {
    size_t start = 0, end = 0;
    key_range(index->paths, index->path_count, target, markdown_stem_size(target),
              &start, &end);
    if (start == end) return -1;
    *index_out = index->paths[start].note_index;
    return 0;
}

static int add_candidate(sk_reference *reference, size_t index) {
    for (size_t i = 0; i < reference->candidate_count; i++)
        if (reference->candidates[i] == index) return 0;
    if (reference->candidate_count == reference->candidate_capacity) {
        size_t next = reference->candidate_capacity
                      ? reference->candidate_capacity * 2U : 4U;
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

static int add_key_candidates(sk_reference *reference, const resolver_key *keys,
                              size_t count, const char *query, size_t query_size) {
    size_t start = 0, end = 0;
    key_range(keys, count, query, query_size, &start, &end);
    for (size_t i = start; i < end; i++)
        if (add_candidate(reference, keys[i].note_index) != 0) return -1;
    return 0;
}

static int size_index_compare(const void *left, const void *right) {
    size_t a = *(const size_t *)left, b = *(const size_t *)right;
    return a < b ? -1 : a > b ? 1 : 0;
}

static void set_destination(sk_reference *reference, size_t source,
                            size_t destination) {
    reference->destination_index = destination;
    reference->status = source == destination ? SK_REF_SELF : SK_REF_RESOLVED;
}

static int resolve_markdown(const sk_vault *vault, const resolver_index *index,
                            sk_reference *reference) {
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
    if (exact_path_index(index, normalized, &destination) == 0)
        set_destination(reference, reference->source_index, destination);
    else reference->status = SK_REF_MISSING;
    return 0;
}

static int resolve_wikilink(const sk_vault *vault, const resolver_index *index,
                            sk_reference *reference, char *error,
                            size_t error_size) {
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
        && exact_path_index(index, normalized, &destination) == 0) {
        set_destination(reference, reference->source_index, destination);
        return 0;
    }
    char base[SK_PATH_LIMIT + 1U];
    source_directory(&vault->notes[reference->source_index], base);
    if (base[0] && normalized_join(base, reference->target, normalized) == 0
        && exact_path_index(index, normalized, &destination) == 0) {
        set_destination(reference, reference->source_index, destination);
        return 0;
    }
    if (strchr(reference->target, '/')) {
        reference->status = SK_REF_MISSING;
        return 0;
    }
    if (add_key_candidates(reference, index->basenames, index->basename_count,
                           reference->target, markdown_stem_size(reference->target)) != 0
        || add_key_candidates(reference, index->aliases, index->alias_count,
                              reference->target, strlen(reference->target)) != 0) {
        set_error(error, error_size, "cannot allocate ambiguous link candidates");
        return -1;
    }
    if (reference->candidate_count > 1U)
        qsort(reference->candidates, reference->candidate_count,
              sizeof(*reference->candidates), size_index_compare);
    if (reference->candidate_count == 1U)
        set_destination(reference, reference->source_index, reference->candidates[0]);
    else if (reference->candidate_count > 1U) reference->status = SK_REF_AMBIGUOUS;
    else reference->status = SK_REF_MISSING;
    return 0;
}

int sk_resolve_all(sk_vault *vault, char *error, size_t error_size) {
    if (!vault) return -1;
    resolver_index index;
    if (resolver_index_build(vault, &index, error, error_size) != 0) return -1;
    for (size_t i = 0; i < vault->reference_count; i++) {
        sk_reference *reference = &vault->references[i];
        if (reference->source_index >= vault->note_count) {
            set_error(error, error_size, "link source is outside the note inventory");
            resolver_index_free(&index);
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
            (void)resolve_markdown(vault, &index, reference);
        } else if (resolve_wikilink(vault, &index, reference,
                                    error, error_size) != 0) {
            resolver_index_free(&index);
            return -1;
        }
    }
    resolver_index_free(&index);
    return 0;
}

int sk_find_note_query(const sk_vault *vault, const char *query, size_t *index_out,
                       char *error, size_t error_size) {
    if (!vault || !query || !query[0] || !index_out || strlen(query) > SK_PATH_LIMIT) {
        set_error(error, error_size, "note query is missing or exceeds bound");
        return -1;
    }
    resolver_index index;
    if (resolver_index_build(vault, &index, error, error_size) != 0) return -1;
    char normalized[SK_PATH_LIMIT + 1U] = {0};
    size_t exact = SIZE_MAX;
    if (normalized_join("", query, normalized) == 0
        && exact_path_index(&index, normalized, &exact) == 0) {
        *index_out = exact;
        resolver_index_free(&index);
        return 0;
    }
    sk_reference candidates = {0};
    int valid = add_key_candidates(&candidates, index.basenames, index.basename_count,
                                   query, markdown_stem_size(query)) == 0
                && add_key_candidates(&candidates, index.aliases, index.alias_count,
                                      query, strlen(query)) == 0;
    if (!valid) {
        free(candidates.candidates);
        resolver_index_free(&index);
        set_error(error, error_size, "cannot allocate note query candidates");
        return -1;
    }
    if (candidates.candidate_count > 1U)
        qsort(candidates.candidates, candidates.candidate_count,
              sizeof(*candidates.candidates), size_index_compare);
    if (candidates.candidate_count == 1U) {
        *index_out = candidates.candidates[0];
        free(candidates.candidates);
        resolver_index_free(&index);
        return 0;
    }
    set_error(error, error_size, candidates.candidate_count
              ? "note query is ambiguous" : "note does not exist");
    free(candidates.candidates);
    resolver_index_free(&index);
    return -1;
}
