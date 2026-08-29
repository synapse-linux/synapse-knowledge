// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "knowledge_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <openssl/evp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <synapse/core.h>

static void set_error(char *error, size_t size, const char *format, ...) {
    if (!error || size == 0) return;
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(error, size, format, arguments);
    va_end(arguments);
}

static int grow_array(void **items, size_t *capacity, size_t count, size_t item_size,
                      size_t maximum) {
    if (count < *capacity) return 0;
    if (count >= maximum) { errno = E2BIG; return -1; }
    size_t next = *capacity ? *capacity * 2U : 32U;
    if (next > maximum) next = maximum;
    if (next <= count || next > SIZE_MAX / item_size) { errno = EOVERFLOW; return -1; }
    void *grown = realloc(*items, next * item_size);
    if (!grown) return -1;
    memset((char *)grown + *capacity * item_size, 0,
           (next - *capacity) * item_size);
    *items = grown;
    *capacity = next;
    return 0;
}

static int utf8_valid(const unsigned char *data, size_t size) {
    size_t i = 0;
    while (i < size) {
        unsigned char ch = data[i++];
        if (ch < 0x80U) { if (ch == 0) return 0; continue; }
        unsigned length;
        uint32_t code;
        if ((ch & 0xe0U) == 0xc0U) { length = 2; code = ch & 0x1fU; if (code < 2) return 0; }
        else if ((ch & 0xf0U) == 0xe0U) { length = 3; code = ch & 0x0fU; }
        else if ((ch & 0xf8U) == 0xf0U) { length = 4; code = ch & 0x07U; }
        else return 0;
        if (i + length - 1U > size) return 0;
        for (unsigned j = 1; j < length; j++) {
            unsigned char next = data[i++];
            if ((next & 0xc0U) != 0x80U) return 0;
            code = (code << 6) | (next & 0x3fU);
        }
        if ((length == 3 && code < 0x800U) || (length == 4 && code < 0x10000U)
            || code > 0x10ffffU || (code >= 0xd800U && code <= 0xdfffU)) return 0;
    }
    return 1;
}

static int safe_path_component(const char *value, size_t size) {
    if (!utf8_valid((const unsigned char *)value, size)) return 0;
    for (size_t i = 0; i < size; i++) {
        unsigned char ch = (unsigned char)value[i];
        if (ch < 0x20U || ch == 0x7fU || ch == '/') return 0;
    }
    return 1;
}

static char *bounded_copy(const char *value, size_t limit) {
    if (!value) value = "";
    size_t size = strlen(value);
    if (size > limit || !utf8_valid((const unsigned char *)value, size)) {
        errno = EINVAL;
        return NULL;
    }
    char *copy = malloc(size + 1U);
    if (copy) memcpy(copy, value, size + 1U);
    return copy;
}

void sk_vault_init(sk_vault *vault) {
    if (vault) memset(vault, 0, sizeof(*vault));
}

void sk_vault_free(sk_vault *vault) {
    if (!vault) return;
    for (size_t i = 0; i < vault->note_count; i++) {
        sk_note *note = &vault->notes[i];
        free(note->id); free(note->absolute_path); free(note->title);
        for (size_t j = 0; j < note->alias_count; j++) free(note->aliases[j]);
        for (size_t j = 0; j < note->tag_count; j++) free(note->tags[j]);
        free(note->aliases); free(note->tags);
    }
    for (size_t i = 0; i < vault->reference_count; i++) {
        sk_reference *reference = &vault->references[i];
        free(reference->target); free(reference->heading); free(reference->block);
        free(reference->label); free(reference->candidates);
    }
    free(vault->notes); free(vault->references); free(vault->root);
    sk_vault_init(vault);
}

const char *sk_link_kind_name(sk_link_kind kind) {
    switch (kind) {
    case SK_LINK_WIKILINK: return "wikilink";
    case SK_LINK_EMBED: return "embed";
    case SK_LINK_MARKDOWN: return "markdown";
    case SK_LINK_IMAGE: return "image";
    }
    return "unknown";
}

const char *sk_reference_status_name(sk_reference_status status) {
    switch (status) {
    case SK_REF_RESOLVED: return "resolved";
    case SK_REF_SELF: return "self";
    case SK_REF_MISSING: return "missing";
    case SK_REF_AMBIGUOUS: return "ambiguous";
    case SK_REF_EXTERNAL: return "external";
    case SK_REF_ATTACHMENT: return "attachment";
    }
    return "unknown";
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

static int markdown_name(const char *name) {
    return suffix_fold(name, ".md") || suffix_fold(name, ".markdown")
           || suffix_fold(name, ".mdown");
}

static int control_directory(const char *name) {
    return strcmp(name, ".obsidian") == 0 || strcmp(name, ".git") == 0
           || strcmp(name, ".trash") == 0;
}

static char *fallback_title(const char *id) {
    const char *base = strrchr(id, '/');
    base = base ? base + 1 : id;
    size_t size = strlen(base);
    const char *dot = strrchr(base, '.');
    if (dot && dot > base) size = (size_t)(dot - base);
    if (size > SK_TITLE_LIMIT) size = SK_TITLE_LIMIT;
    char *title = malloc(size + 1U);
    if (!title) return NULL;
    memcpy(title, base, size); title[size] = '\0';
    return title;
}

static int add_note_path(sk_vault *vault, const char *relative, const struct stat *status,
                         char *error, size_t error_size) {
    size_t relative_size = strlen(relative), root_size = strlen(vault->root);
    if (relative_size == 0 || relative_size > SK_PATH_LIMIT
        || root_size + 1U + relative_size > SK_PATH_LIMIT) {
        set_error(error, error_size, "vault-relative path exceeds bound");
        return -1;
    }
    if (status->st_size < 0 || (uint64_t)status->st_size > SK_TOTAL_SOURCE_LIMIT
        || vault->total_source_bytes > SK_TOTAL_SOURCE_LIMIT - (size_t)status->st_size) {
        set_error(error, error_size, "vault Markdown bytes exceed 512 MiB");
        return -1;
    }
    if (grow_array((void **)&vault->notes, &vault->note_capacity, vault->note_count,
                   sizeof(*vault->notes), SK_MAX_NOTES) != 0) {
        set_error(error, error_size, "vault exceeds 32768 Markdown notes");
        return -1;
    }
    sk_note note = {0};
    note.id = bounded_copy(relative, SK_PATH_LIMIT);
    note.absolute_path = malloc(root_size + 1U + relative_size + 1U);
    note.title = fallback_title(relative);
    if (!note.id || !note.absolute_path || !note.title) {
        free(note.id); free(note.absolute_path); free(note.title);
        set_error(error, error_size, "cannot allocate note inventory");
        return -1;
    }
    memcpy(note.absolute_path, vault->root, root_size);
    note.absolute_path[root_size] = '/';
    memcpy(note.absolute_path + root_size + 1U, relative, relative_size + 1U);
    note.source_bytes = (size_t)status->st_size;
    vault->notes[vault->note_count++] = note;
    vault->total_source_bytes += note.source_bytes;
    return 0;
}

static int scan_directory(sk_vault *vault, int descriptor, const char *relative,
                          unsigned depth, char *error, size_t error_size) {
    if (depth > SK_MAX_DEPTH) {
        close(descriptor);
        set_error(error, error_size, "vault directory depth exceeds 64");
        return -1;
    }
    DIR *directory = fdopendir(descriptor);
    if (!directory) { close(descriptor); return -1; }
    errno = 0;
    struct dirent *entry;
    while ((entry = readdir(directory)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        size_t name_size = strlen(entry->d_name);
        if (name_size == 0 || name_size > SK_PATH_LIMIT
            || !safe_path_component(entry->d_name, name_size)) {
            set_error(error, error_size, "vault contains an invalid UTF-8 path component");
            closedir(directory);
            return -1;
        }
        struct stat status;
        if (fstatat(dirfd(directory), entry->d_name, &status, AT_SYMLINK_NOFOLLOW) != 0) {
            set_error(error, error_size, "cannot inspect vault entry");
            closedir(directory);
            return -1;
        }
        if (S_ISLNK(status.st_mode)) { vault->skipped_symlinks++; continue; }
        size_t relative_size = strlen(relative);
        if (relative_size + (relative_size ? 1U : 0U) + name_size > SK_PATH_LIMIT) {
            set_error(error, error_size, "vault-relative path exceeds bound");
            closedir(directory);
            return -1;
        }
        char child_relative[SK_PATH_LIMIT + 1U];
        if (relative_size)
            (void)snprintf(child_relative, sizeof(child_relative), "%s/%s",
                           relative, entry->d_name);
        else (void)snprintf(child_relative, sizeof(child_relative), "%s", entry->d_name);
        if (S_ISDIR(status.st_mode)) {
            if (control_directory(entry->d_name)) {
                vault->skipped_control_directories++;
                continue;
            }
            int child = openat(dirfd(directory), entry->d_name,
                               O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
            if (child < 0) {
                set_error(error, error_size, "cannot open vault subdirectory");
                closedir(directory);
                return -1;
            }
            if (scan_directory(vault, child, child_relative, depth + 1U,
                               error, error_size) != 0) {
                closedir(directory);
                return -1;
            }
        } else if (S_ISREG(status.st_mode) && markdown_name(entry->d_name)) {
            if (add_note_path(vault, child_relative, &status, error, error_size) != 0) {
                closedir(directory);
                return -1;
            }
        }
        errno = 0;
    }
    if (errno != 0) {
        set_error(error, error_size, "cannot enumerate vault directory");
        closedir(directory);
        return -1;
    }
    closedir(directory);
    return 0;
}

static int note_compare(const void *left, const void *right) {
    const sk_note *a = left, *b = right;
    return strcmp(a->id, b->id);
}

static json_object *parse_json_exact(const char *data, size_t size) {
    if (!data || size == 0 || size > INT32_MAX) return NULL;
    json_tokener *tokener = json_tokener_new_ex(128);
    if (!tokener) return NULL;
    json_object *root = json_tokener_parse_ex(tokener, data, (int)size);
    enum json_tokener_error status = json_tokener_get_error(tokener);
    size_t consumed = json_tokener_get_parse_end(tokener);
    while (consumed < size && (data[consumed] == ' ' || data[consumed] == '\t'
                              || data[consumed] == '\r' || data[consumed] == '\n')) consumed++;
    json_tokener_free(tokener);
    if (status != json_tokener_success || !root || consumed != size
        || !json_object_is_type(root, json_type_object)) {
        if (root) json_object_put(root);
        return NULL;
    }
    return root;
}

static int copy_json_member(json_object *destination, json_object *source,
                            const char *key) {
    json_object *value = NULL;
    if (!json_object_object_get_ex(source, key, &value)) return -1;
    json_object_object_add(destination, key, json_object_get(value));
    return 0;
}

static json_object *copy_json_array_fields(json_object *source,
                                           const char *const *fields,
                                           size_t field_count) {
    if (!json_object_is_type(source, json_type_array)) return NULL;
    json_object *copy = json_object_new_array();
    if (!copy) return NULL;
    size_t count = json_object_array_length(source);
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(source, i);
        json_object *item_copy = json_object_new_object();
        if (!item || !item_copy) {
            if (item_copy) json_object_put(item_copy);
            json_object_put(copy);
            return NULL;
        }
        for (size_t j = 0; j < field_count; j++) {
            if (copy_json_member(item_copy, item, fields[j]) != 0) {
                json_object_put(item_copy);
                json_object_put(copy);
                return NULL;
            }
        }
        json_object_array_add(copy, item_copy);
    }
    return copy;
}

static char *normalized_contract(const char *data, size_t size, size_t *size_out) {
    static const char *alias_fields[] = {"value", "startByte", "endByte"};
    static const char *tag_fields[] = {
        "value", "source", "startByte", "endByte"
    };
    static const char *link_fields[] = {
        "kind", "target", "heading", "block", "label", "external",
        "startByte", "endByte"
    };
    json_object *source = parse_json_exact(data, size);
    json_object *root = json_object_new_object();
    json_object *source_frontmatter = NULL, *source_aliases = NULL;
    json_object *source_tags = NULL, *source_links = NULL;
    json_object *frontmatter = json_object_new_object();
    json_object *aliases = NULL, *tags = NULL, *links = NULL;
    if (!source || !root || !frontmatter
        || !json_object_object_get_ex(source, "frontmatter", &source_frontmatter)
        || !json_object_object_get_ex(source_frontmatter, "aliases", &source_aliases)
        || !json_object_object_get_ex(source, "tags", &source_tags)
        || !json_object_object_get_ex(source, "links", &source_links)) goto fail;
    aliases = copy_json_array_fields(source_aliases, alias_fields,
                                     sizeof(alias_fields) / sizeof(alias_fields[0]));
    tags = copy_json_array_fields(source_tags, tag_fields,
                                  sizeof(tag_fields) / sizeof(tag_fields[0]));
    links = copy_json_array_fields(source_links, link_fields,
                                   sizeof(link_fields) / sizeof(link_fields[0]));
    if (!aliases || !tags || !links
        || copy_json_member(root, source, "schema") != 0
        || copy_json_member(root, source, "format") != 0
        || copy_json_member(root, source, "sourceSha256") != 0
        || copy_json_member(root, source, "sourceBytes") != 0
        || copy_json_member(frontmatter, source_frontmatter, "present") != 0
        || copy_json_member(frontmatter, source_frontmatter, "title") != 0) goto fail;
    json_object_object_add(frontmatter, "aliases", aliases); aliases = NULL;
    json_object_object_add(root, "frontmatter", frontmatter); frontmatter = NULL;
    json_object_object_add(root, "tags", tags); tags = NULL;
    json_object_object_add(root, "links", links); links = NULL;
    const char *text = json_object_to_json_string_ext(
        root, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    size_t output_size = strlen(text);
    if (output_size == 0 || output_size > SK_INDEX_CONTRACT_LIMIT) goto fail;
    char *output = malloc(output_size + 1U);
    if (!output) goto fail;
    memcpy(output, text, output_size + 1U);
    *size_out = output_size;
    json_object_put(root);
    json_object_put(source);
    return output;
fail:
    if (links) json_object_put(links);
    if (tags) json_object_put(tags);
    if (aliases) json_object_put(aliases);
    if (frontmatter) json_object_put(frontmatter);
    if (root) json_object_put(root);
    if (source) json_object_put(source);
    return NULL;
}

static const char *json_string_required(json_object *owner, const char *key, size_t limit) {
    json_object *value = NULL;
    if (!json_object_object_get_ex(owner, key, &value)
        || !json_object_is_type(value, json_type_string)) return NULL;
    const char *text = json_object_get_string(value);
    size_t size = (size_t)json_object_get_string_len(value);
    if (size > limit || !utf8_valid((const unsigned char *)text, size)) return NULL;
    return text;
}

static int json_size_required(json_object *owner, const char *key, size_t maximum,
                              size_t *result) {
    json_object *value = NULL;
    if (!json_object_object_get_ex(owner, key, &value)
        || !json_object_is_type(value, json_type_int)) return -1;
    int64_t number = json_object_get_int64(value);
    if (number < 0 || (uint64_t)number > maximum) return -1;
    *result = (size_t)number;
    return 0;
}

static int valid_sha256(const char *value) {
    if (!value || strlen(value) != 64U) return 0;
    for (size_t i = 0; i < 64U; i++)
        if (!((value[i] >= '0' && value[i] <= '9')
              || (value[i] >= 'a' && value[i] <= 'f'))) return 0;
    return 1;
}

static int valid_source_range(json_object *item, size_t source_bytes) {
    size_t start = 0, end = 0;
    return json_size_required(item, "startByte", source_bytes, &start) == 0
           && json_size_required(item, "endByte", source_bytes, &end) == 0
           && end >= start;
}

static int add_note_value(char ***values, size_t *count, size_t *capacity,
                          const char *value, char *error, size_t error_size) {
    for (size_t i = 0; i < *count; i++) if (strcmp((*values)[i], value) == 0) return 0;
    if (grow_array((void **)values, capacity, *count, sizeof(**values), SK_MAX_VALUES) != 0) {
        set_error(error, error_size, "vault metadata value count exceeds bound");
        return -1;
    }
    char *copy = bounded_copy(value, SK_VALUE_LIMIT);
    if (!copy) {
        set_error(error, error_size, "vault metadata value is invalid or too long");
        return -1;
    }
    (*values)[(*count)++] = copy;
    return 0;
}

static int parse_aliases(sk_note *note, json_object *frontmatter, size_t source_bytes,
                         char *error, size_t error_size) {
    const char *title = json_string_required(frontmatter, "title", SK_TITLE_LIMIT);
    json_object *aliases = NULL;
    if (!title || !json_object_object_get_ex(frontmatter, "aliases", &aliases)
        || !json_object_is_type(aliases, json_type_array)
        || json_object_array_length(aliases) > SK_MAX_VALUES) return -1;
    if (title[0]) {
        char *copy = bounded_copy(title, SK_TITLE_LIMIT);
        if (!copy) return -1;
        free(note->title);
        note->title = copy;
    }
    size_t count = json_object_array_length(aliases);
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(aliases, i);
        const char *value = item ? json_string_required(item, "value", SK_VALUE_LIMIT) : NULL;
        if (!value || !json_object_is_type(item, json_type_object)
            || json_object_object_length(item) != 3
            || !valid_source_range(item, source_bytes)
            || add_note_value(&note->aliases, &note->alias_count,
                                     &note->alias_capacity, value,
                                     error, error_size) != 0) return -1;
    }
    return 0;
}

static int parse_tags(sk_note *note, json_object *root, size_t source_bytes,
                      char *error, size_t error_size) {
    json_object *tags = NULL;
    if (!json_object_object_get_ex(root, "tags", &tags)
        || !json_object_is_type(tags, json_type_array)
        || json_object_array_length(tags) > SK_MAX_VALUES) return -1;
    size_t count = json_object_array_length(tags);
    for (size_t i = 0; i < count; i++) {
        json_object *item = json_object_array_get_idx(tags, i);
        const char *value = item ? json_string_required(item, "value", SK_VALUE_LIMIT) : NULL;
        const char *source = item ? json_string_required(item, "source", 32) : NULL;
        if (!value || !source || !json_object_is_type(item, json_type_object)
            || json_object_object_length(item) != 4
            || (strcmp(source, "frontmatter") != 0 && strcmp(source, "inline") != 0)
            || !valid_source_range(item, source_bytes)
            || add_note_value(&note->tags, &note->tag_count, &note->tag_capacity,
                                     value, error, error_size) != 0) return -1;
    }
    return 0;
}

static int parse_link_kind(const char *value, sk_link_kind *kind) {
    if (strcmp(value, "wikilink") == 0) *kind = SK_LINK_WIKILINK;
    else if (strcmp(value, "embed") == 0) *kind = SK_LINK_EMBED;
    else if (strcmp(value, "markdown") == 0) *kind = SK_LINK_MARKDOWN;
    else if (strcmp(value, "image") == 0) *kind = SK_LINK_IMAGE;
    else return -1;
    return 0;
}

static int add_reference(sk_vault *vault, size_t source_index, json_object *item,
                         char *error, size_t error_size) {
    const char *kind_text = json_string_required(item, "kind", 32);
    const char *target = json_string_required(item, "target", SK_VALUE_LIMIT);
    const char *heading = json_string_required(item, "heading", SK_VALUE_LIMIT);
    const char *block = json_string_required(item, "block", SK_VALUE_LIMIT);
    const char *label = json_string_required(item, "label", SK_VALUE_LIMIT);
    json_object *external_object = NULL;
    size_t start = 0, end = 0;
    sk_link_kind kind;
    if (!kind_text || !target || !heading || !block || !label
        || !json_object_is_type(item, json_type_object)
        || json_object_object_length(item) != 8
        || parse_link_kind(kind_text, &kind) != 0
        || !json_object_object_get_ex(item, "external", &external_object)
        || !json_object_is_type(external_object, json_type_boolean)
        || json_size_required(item, "startByte", vault->notes[source_index].source_bytes,
                              &start) != 0
        || json_size_required(item, "endByte", vault->notes[source_index].source_bytes,
                              &end) != 0 || end < start) {
        set_error(error, error_size, "Synapse Doc returned an invalid link contract");
        return -1;
    }
    if (grow_array((void **)&vault->references, &vault->reference_capacity,
                   vault->reference_count, sizeof(*vault->references),
                   SK_MAX_REFERENCES) != 0) {
        set_error(error, error_size, "vault exceeds 65536 link references");
        return -1;
    }
    sk_reference reference = {
        .source_index = source_index, .kind = kind,
        .start_byte = start, .end_byte = end,
        .external = json_object_get_boolean(external_object),
        .status = SK_REF_MISSING, .destination_index = SIZE_MAX
    };
    reference.target = bounded_copy(target, SK_VALUE_LIMIT);
    reference.heading = bounded_copy(heading, SK_VALUE_LIMIT);
    reference.block = bounded_copy(block, SK_VALUE_LIMIT);
    reference.label = bounded_copy(label, SK_VALUE_LIMIT);
    if (!reference.target || !reference.heading || !reference.block || !reference.label) {
        free(reference.target); free(reference.heading); free(reference.block);
        free(reference.label);
        set_error(error, error_size, "cannot allocate link reference");
        return -1;
    }
    vault->references[vault->reference_count++] = reference;
    return 0;
}

int sk_note_load_contract(sk_vault *vault, size_t note_index, const char *data,
                          size_t size, char *error, size_t error_size) {
    json_object *root = parse_json_exact(data, size);
    if (!root) {
        set_error(error, error_size, "Synapse Doc returned invalid JSON");
        return -1;
    }
    const char *schema = json_string_required(root, "schema", 128);
    const char *format = json_string_required(root, "format", 32);
    const char *hash = json_string_required(root, "sourceSha256", 64);
    size_t source_bytes = 0;
    json_object *frontmatter = NULL, *links = NULL, *present = NULL;
    int valid = json_object_object_length(root) == 7
                && schema && strcmp(schema, "synapse.doc.links/v1") == 0
                && format && strcmp(format, "markdown") == 0
                && valid_sha256(hash)
                && strcmp(hash, vault->notes[note_index].source_sha256) == 0
                && json_size_required(root, "sourceBytes", SK_TOTAL_SOURCE_LIMIT,
                                      &source_bytes) == 0
                && source_bytes == vault->notes[note_index].source_bytes
                && json_object_object_get_ex(root, "frontmatter", &frontmatter)
                && json_object_is_type(frontmatter, json_type_object)
                && json_object_object_length(frontmatter) == 3
                && json_object_object_get_ex(frontmatter, "present", &present)
                && json_object_is_type(present, json_type_boolean)
                && json_object_object_get_ex(root, "links", &links)
                && json_object_is_type(links, json_type_array)
                && json_object_array_length(links) <= SK_MAX_REFERENCES;
    if (!valid) {
        json_object_put(root);
        set_error(error, error_size,
                  "Synapse Doc contract, source hash or source size changed while indexing");
        return -1;
    }
    memcpy(vault->notes[note_index].source_sha256, hash, 65U);
    if (parse_aliases(&vault->notes[note_index], frontmatter, source_bytes,
                      error, error_size) != 0
        || parse_tags(&vault->notes[note_index], root, source_bytes,
                      error, error_size) != 0) {
        json_object_put(root);
        if (!error[0]) set_error(error, error_size, "Synapse Doc metadata contract is invalid");
        return -1;
    }
    size_t metadata_count = vault->notes[note_index].alias_count
                            + vault->notes[note_index].tag_count;
    if (metadata_count > SK_MAX_VALUES
        || vault->metadata_value_count > SK_MAX_VALUES - metadata_count) {
        json_object_put(root);
        set_error(error, error_size, "vault exceeds 262144 alias and tag values");
        return -1;
    }
    vault->metadata_value_count += metadata_count;
    size_t link_count = json_object_array_length(links);
    for (size_t i = 0; i < link_count; i++) {
        json_object *item = json_object_array_get_idx(links, i);
        if (!item || !json_object_is_type(item, json_type_object)
            || add_reference(vault, note_index, item, error, error_size) != 0) {
            json_object_put(root);
            return -1;
        }
    }
    vault->notes[note_index].parsed = 1;
    json_object_put(root);
    return 0;
}

static const char *doc_binary(char *error, size_t error_size) {
    const char *value = getenv("SYNAPSE_KNOWLEDGE_DOC");
    if (!value || !value[0]) return "synapse-doc";
    if (value[0] != '/' || strlen(value) > SK_PATH_LIMIT) {
        set_error(error, error_size,
                  "SYNAPSE_KNOWLEDGE_DOC must be a bounded absolute path");
        return NULL;
    }
    struct stat status;
    if (lstat(value, &status) != 0 || !S_ISREG(status.st_mode)
        || access(value, X_OK) != 0) {
        set_error(error, error_size,
                  "SYNAPSE_KNOWLEDGE_DOC must name an executable regular file");
        return NULL;
    }
    return value;
}

int sk_doc_binary_validate(char *error, size_t error_size) {
    return doc_binary(error, error_size) ? 0 : -1;
}

int sk_doc_identity(char output[SK_DOC_IDENTITY_LIMIT + 1U],
                    char *error, size_t error_size) {
    const char *binary = doc_binary(error, error_size);
    if (!binary) return -1;
    char *arguments[] = {(char *)binary, "--version", NULL};
    char *captured = NULL;
    size_t size = 0;
    char detail[256] = {0};
    if (sk_run_capture(arguments, &captured, &size, SK_CHILD_TIMEOUT_MS,
                       detail, sizeof(detail)) != 0) {
        set_error(error, error_size, "cannot identify Synapse Doc: %s",
                  detail[0] ? detail : "version command failed");
        return -1;
    }
    size_t prefix_size = strlen("synapse-doc ");
    int valid = size > prefix_size + 1U && size <= SK_DOC_IDENTITY_LIMIT + 1U
                && captured[size - 1U] == '\n'
                && memchr(captured, '\0', size) == NULL
                && memcmp(captured, "synapse-doc ", prefix_size) == 0;
    for (size_t i = 0; valid && i + 1U < size; i++) {
        unsigned char ch = (unsigned char)captured[i];
        if (ch < 0x20U || ch > 0x7eU) valid = 0;
    }
    if (!valid) {
        free(captured);
        set_error(error, error_size, "Synapse Doc returned an invalid version identity");
        return -1;
    }
    memcpy(output, captured, size - 1U);
    output[size - 1U] = '\0';
    free(captured);
    return 0;
}

static int source_sha256(const char *data, size_t size,
                         char output[SK_HASH_HEX_SIZE]) {
    EVP_MD_CTX *context = EVP_MD_CTX_new();
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_size = 0;
    int valid = context && EVP_DigestInit_ex(context, EVP_sha256(), NULL) == 1
                && EVP_DigestUpdate(context, data, size) == 1
                && EVP_DigestFinal_ex(context, digest, &digest_size) == 1;
    if (context) EVP_MD_CTX_free(context);
    if (!valid || digest_size != 32U) return -1;
    for (unsigned i = 0; i < digest_size; i++)
        (void)snprintf(output + i * 2U, 3U, "%02x", digest[i]);
    output[64] = '\0';
    return 0;
}

int sk_note_read_source(const sk_vault *vault, size_t note_index,
                        char **data_out, size_t *size_out,
                        char *error, size_t error_size) {
    if (!vault || !vault->root || note_index >= vault->note_count
        || !data_out || !size_out) {
        set_error(error, error_size, "invalid authoritative source request");
        return -1;
    }
    *data_out = NULL;
    *size_out = 0;
    const sk_note *note = &vault->notes[note_index];
    char *relative = bounded_copy(note->id, SK_PATH_LIMIT);
    int descriptor = open(vault->root,
                          O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (!relative || descriptor < 0) {
        free(relative);
        if (descriptor >= 0) close(descriptor);
        set_error(error, error_size, "cannot open authoritative vault source");
        return -1;
    }
    char *save = NULL;
    char *component = strtok_r(relative, "/", &save);
    if (!component) {
        free(relative); close(descriptor);
        set_error(error, error_size, "authoritative note identity is invalid");
        return -1;
    }
    for (;;) {
        char *next = strtok_r(NULL, "/", &save);
        int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW;
        if (next) flags |= O_DIRECTORY;
        int child = openat(descriptor, component, flags);
        close(descriptor);
        descriptor = child;
        if (descriptor < 0) {
            free(relative);
            set_error(error, error_size, "cannot reopen authoritative note source");
            return -1;
        }
        if (!next) break;
        component = next;
    }
    free(relative);

    struct stat before;
    if (fstat(descriptor, &before) != 0 || !S_ISREG(before.st_mode)
        || before.st_size < 0 || (uint64_t)before.st_size != note->source_bytes) {
        close(descriptor);
        set_error(error, error_size, "authoritative note changed before reading");
        return -1;
    }
    if (note->source_bytes > SIZE_MAX - 1U) {
        close(descriptor); errno = EOVERFLOW;
        set_error(error, error_size, "authoritative note exceeds memory bound");
        return -1;
    }
    char *data = malloc(note->source_bytes + 1U);
    if (!data) {
        close(descriptor);
        set_error(error, error_size, "cannot allocate authoritative note source");
        return -1;
    }
    size_t offset = 0;
    while (offset < note->source_bytes) {
        ssize_t count = read(descriptor, data + offset, note->source_bytes - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        offset += (size_t)count;
    }
    char extra = 0;
    ssize_t trailing;
    do trailing = read(descriptor, &extra, 1U); while (trailing < 0 && errno == EINTR);
    struct stat after;
    int stable = offset == note->source_bytes && trailing == 0
                 && fstat(descriptor, &after) == 0 && S_ISREG(after.st_mode)
                 && before.st_dev == after.st_dev && before.st_ino == after.st_ino
                 && before.st_size == after.st_size;
    close(descriptor);
    if (!stable) {
        free(data);
        set_error(error, error_size, "authoritative note changed while reading");
        return -1;
    }
    data[note->source_bytes] = '\0';
    char hash[SK_HASH_HEX_SIZE];
    if (source_sha256(data, note->source_bytes, hash) != 0
        || strcmp(hash, note->source_sha256) != 0) {
        free(data);
        set_error(error, error_size, "authoritative note hash changed while reading");
        return -1;
    }
    *data_out = data;
    *size_out = note->source_bytes;
    return 0;
}

static int hash_note_source(sk_note *note, char *error, size_t error_size) {
    size_t size = 0;
    char *data = synapse_read_file(note->absolute_path, SK_TOTAL_SOURCE_LIMIT, &size);
    if (!data || size != note->source_bytes) {
        free(data);
        set_error(error, error_size, "invalid note changed while indexing");
        return -1;
    }
    int valid = source_sha256(data, size, note->source_sha256) == 0;
    free(data);
    if (!valid) {
        set_error(error, error_size, "cannot hash invalid note");
        return -1;
    }
    return 0;
}

static void discard_references(sk_vault *vault, size_t first) {
    for (size_t i = first; i < vault->reference_count; i++) {
        sk_reference *reference = &vault->references[i];
        free(reference->target); free(reference->heading); free(reference->block);
        free(reference->label); free(reference->candidates);
        memset(reference, 0, sizeof(*reference));
    }
    vault->reference_count = first;
}

static int mark_note_invalid(sk_vault *vault, size_t note_index, size_t reference_start,
                             size_t metadata_before, char *error, size_t error_size) {
    sk_note *note = &vault->notes[note_index];
    discard_references(vault, reference_start);
    for (size_t i = 0; i < note->alias_count; i++) free(note->aliases[i]);
    for (size_t i = 0; i < note->tag_count; i++) free(note->tags[i]);
    free(note->aliases); free(note->tags); free(note->title);
    note->aliases = NULL; note->alias_count = note->alias_capacity = 0;
    note->tags = NULL; note->tag_count = note->tag_capacity = 0;
    note->title = fallback_title(note->id);
    note->parsed = 0;
    vault->metadata_value_count = metadata_before;
    if (!note->title) {
        set_error(error, error_size, "cannot allocate invalid note fallback title");
        return -1;
    }
    vault->invalid_note_count++;
    return 0;
}

int sk_note_load_cached_invalid(sk_vault *vault, size_t note_index,
                                char *error, size_t error_size) {
    if (!vault || note_index >= vault->note_count) {
        set_error(error, error_size, "cached invalid note is outside the inventory");
        return -1;
    }
    return mark_note_invalid(vault, note_index, vault->reference_count,
                             vault->metadata_value_count, error, error_size);
}

int sk_note_parse_fresh(sk_vault *vault, size_t note_index, int allow_invalid,
                        char **contract_out, size_t *contract_size_out,
                        char *error, size_t error_size) {
    if (!vault || note_index >= vault->note_count || !contract_out
        || !contract_size_out) {
        set_error(error, error_size, "invalid note parse request");
        return -1;
    }
    *contract_out = NULL;
    *contract_size_out = 0;
    const char *binary = doc_binary(error, error_size);
    if (!binary) return -1;
    char *arguments[] = {
        (char *)binary, "links", vault->notes[note_index].absolute_path,
        "--format", "json", NULL
    };
    char *output = NULL;
    size_t size = 0;
    char detail[256] = {0};
    size_t reference_start = vault->reference_count;
    size_t metadata_before = vault->metadata_value_count;
    if (sk_run_capture(arguments, &output, &size, SK_CHILD_TIMEOUT_MS,
                       detail, sizeof(detail)) != 0) {
        if (allow_invalid
            && mark_note_invalid(vault, note_index, reference_start, metadata_before,
                                 detail, sizeof(detail)) == 0) return 0;
        set_error(error, error_size, "cannot parse %s: %s", vault->notes[note_index].id,
                  detail[0] ? detail : "Synapse Doc failed");
        return -1;
    }
    int result = sk_note_load_contract(vault, note_index, output, size,
                                       detail, sizeof(detail));
    if (result != 0) {
        free(output);
        if (allow_invalid
            && mark_note_invalid(vault, note_index, reference_start, metadata_before,
                                 detail, sizeof(detail)) == 0) return 0;
        set_error(error, error_size, "cannot parse %s: %s", vault->notes[note_index].id,
                  detail[0] ? detail : "invalid Synapse Doc contract");
        return -1;
    }
    size_t normalized_size = 0;
    char *normalized = normalized_contract(output, size, &normalized_size);
    free(output);
    if (!normalized) {
        set_error(error, error_size, "cannot normalize validated Synapse Doc contract");
        return -1;
    }
    *contract_out = normalized;
    *contract_size_out = normalized_size;
    return 0;
}

static int hash_vault(sk_vault *vault, char *error, size_t error_size) {
    EVP_MD_CTX *context = EVP_MD_CTX_new();
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_size = 0;
    if (!context || EVP_DigestInit_ex(context, EVP_sha256(), NULL) != 1) {
        if (context) EVP_MD_CTX_free(context);
        set_error(error, error_size, "cannot initialize vault hash");
        return -1;
    }
    int valid = 1;
    for (size_t i = 0; i < vault->note_count && valid; i++) {
        const sk_note *note = &vault->notes[i];
        const unsigned char separator = 0;
        valid = EVP_DigestUpdate(context, note->id, strlen(note->id)) == 1
                && EVP_DigestUpdate(context, &separator, 1) == 1
                && EVP_DigestUpdate(context, note->source_sha256, 64) == 1
                && EVP_DigestUpdate(context, "\n", 1) == 1;
    }
    valid = valid && EVP_DigestFinal_ex(context, digest, &digest_size) == 1;
    EVP_MD_CTX_free(context);
    if (!valid || digest_size != 32U) {
        set_error(error, error_size, "cannot calculate vault hash");
        return -1;
    }
    for (unsigned i = 0; i < digest_size; i++)
        (void)snprintf(vault->vault_sha256 + i * 2U, 3U, "%02x", digest[i]);
    vault->vault_sha256[64] = '\0';
    return 0;
}

int sk_vault_load(const char *root, int allow_invalid, sk_index_mode index_mode,
                  sk_index_stats *index_stats, sk_vault *vault,
                  char *error, size_t error_size) {
    if (!root || !vault || strlen(root) > SK_PATH_LIMIT) {
        set_error(error, error_size, "vault path is missing or exceeds bound");
        return -1;
    }
    struct stat status;
    if (lstat(root, &status) != 0 || !S_ISDIR(status.st_mode)) {
        set_error(error, error_size, "vault must be a real non-symlink directory");
        return -1;
    }
    char resolved[SK_PATH_LIMIT + 1U];
    if (!realpath(root, resolved) || strlen(resolved) > SK_PATH_LIMIT
        || !utf8_valid((const unsigned char *)resolved, strlen(resolved))) {
        set_error(error, error_size, "cannot resolve vault directory");
        return -1;
    }
    vault->root = bounded_copy(resolved, SK_PATH_LIMIT);
    if (!vault->root) return -1;
    int descriptor = open(resolved, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (descriptor < 0 || scan_directory(vault, descriptor, "", 0,
                                         error, error_size) != 0) {
        if (descriptor < 0) set_error(error, error_size, "cannot open vault directory");
        sk_vault_free(vault);
        return -1;
    }
    if (vault->note_count == 0) {
        set_error(error, error_size, "vault contains no Markdown notes");
        sk_vault_free(vault);
        return -1;
    }
    qsort(vault->notes, vault->note_count, sizeof(*vault->notes), note_compare);
    for (size_t i = 0; i < vault->note_count; i++) {
        if (hash_note_source(&vault->notes[i], error, error_size) != 0) {
            sk_vault_free(vault);
            return -1;
        }
    }
    if (sk_index_load_contracts(vault, allow_invalid, index_mode, index_stats,
                                error, error_size) != 0
        || sk_resolve_all(vault, error, error_size) != 0
        || hash_vault(vault, error, error_size) != 0) {
        sk_vault_free(vault);
        return -1;
    }
    return 0;
}
