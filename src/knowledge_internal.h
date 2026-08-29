// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef SYNAPSE_KNOWLEDGE_INTERNAL_H
#define SYNAPSE_KNOWLEDGE_INTERNAL_H

#include <stddef.h>

#define SK_VERSION "0.1.0-alpha.1"
#define SK_PATH_LIMIT 4096U
#define SK_TITLE_LIMIT 512U
#define SK_VALUE_LIMIT 4096U
#define SK_HASH_HEX_SIZE 65U
#define SK_MAX_NOTES 32768U
#define SK_MAX_REFERENCES 65536U
#define SK_MAX_VALUES 262144U
#define SK_MAX_DEPTH 64U
#define SK_GRAPH_MAX_NODES 4096U
#define SK_GRAPH_MAX_DEPTH 8U
#define SK_TOTAL_SOURCE_LIMIT (512U * 1024U * 1024U)
#define SK_CHILD_OUTPUT_LIMIT (32U * 1024U * 1024U)
#define SK_OUTPUT_LIMIT (64U * 1024U * 1024U)
#define SK_CHILD_TIMEOUT_MS 5000

typedef enum {
    SK_LINK_WIKILINK,
    SK_LINK_EMBED,
    SK_LINK_MARKDOWN,
    SK_LINK_IMAGE
} sk_link_kind;

typedef enum {
    SK_REF_RESOLVED,
    SK_REF_SELF,
    SK_REF_MISSING,
    SK_REF_AMBIGUOUS,
    SK_REF_EXTERNAL,
    SK_REF_ATTACHMENT
} sk_reference_status;

typedef struct {
    char *id;
    char *absolute_path;
    char *title;
    char source_sha256[SK_HASH_HEX_SIZE];
    size_t source_bytes;
    int parsed;
    char **aliases;
    size_t alias_count;
    size_t alias_capacity;
    char **tags;
    size_t tag_count;
    size_t tag_capacity;
} sk_note;

typedef struct {
    size_t source_index;
    sk_link_kind kind;
    char *target;
    char *heading;
    char *block;
    char *label;
    size_t start_byte;
    size_t end_byte;
    int external;
    sk_reference_status status;
    size_t destination_index;
    size_t *candidates;
    size_t candidate_count;
    size_t candidate_capacity;
} sk_reference;

typedef struct {
    char *root;
    char vault_sha256[SK_HASH_HEX_SIZE];
    sk_note *notes;
    size_t note_count;
    size_t note_capacity;
    sk_reference *references;
    size_t reference_count;
    size_t reference_capacity;
    size_t total_source_bytes;
    size_t metadata_value_count;
    size_t invalid_note_count;
    size_t skipped_symlinks;
    size_t skipped_control_directories;
} sk_vault;

void sk_vault_init(sk_vault *vault);
void sk_vault_free(sk_vault *vault);
int sk_vault_load(const char *root, int allow_invalid, sk_vault *vault,
                  char *error, size_t error_size);
int sk_find_note_query(const sk_vault *vault, const char *query, size_t *index_out,
                       char *error, size_t error_size);
int sk_resolve_all(sk_vault *vault, char *error, size_t error_size);

const char *sk_link_kind_name(sk_link_kind kind);
const char *sk_reference_status_name(sk_reference_status status);

int sk_run_capture(char *const arguments[], char **output, size_t *size_out,
                   int timeout_ms, char *error, size_t error_size);

char *sk_inspect_json(const sk_vault *vault, size_t *size_out);
char *sk_graph_json(const sk_vault *vault, size_t scope_index, unsigned depth,
                    size_t *size_out, char *error, size_t error_size);
char *sk_backlinks_json(const sk_vault *vault, size_t note_index, size_t *size_out);

#endif
