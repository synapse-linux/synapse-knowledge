// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "knowledge_internal.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { OUTPUT_TEXT, OUTPUT_JSON } output_format;

static void usage(FILE *output) {
    fputs("Usage:\n"
          "  synapse-knowledge index VAULT [--allow-invalid] [--rebuild-index]\n"
          "                              [--format text|json]\n"
          "  synapse-knowledge search-index VAULT [--allow-invalid] [--no-index]\n"
          "                              [--rebuild-index] [--rebuild-search-index]\n"
          "                              [--format text|json]\n"
          "  synapse-knowledge search VAULT QUERY [--limit 1..100]\n"
          "                              [--allow-invalid] [--no-index]\n"
          "                              [--rebuild-index] [--no-search-index]\n"
          "                              [--rebuild-search-index] [--format text|json]\n"
          "  synapse-knowledge inspect VAULT [--allow-invalid] [--no-index]\n"
          "                                [--rebuild-index] [--format text|json]\n"
          "  synapse-knowledge notes VAULT [--allow-invalid] [--no-index]\n"
          "                              [--rebuild-index] [--format text|json]\n"
          "  synapse-knowledge graph VAULT [--scope NOTE] [--depth 0..8]\n"
          "                                [--allow-invalid] [--no-index]\n"
          "                                [--rebuild-index] [--format text|json]\n"
          "  synapse-knowledge backlinks VAULT NOTE [--allow-invalid]\n"
          "                                [--no-index] [--rebuild-index]\n"
          "                                [--format text|json]\n"
          "\n"
          "Read-only bounded Markdown vault inventory with disposable metadata\n"
          "and contentless full-text indexes. Parsing is delegated through\n"
          "synapse.doc.links/v1.\n",
          output);
}

static int parse_format(const char *value, output_format *format) {
    if (strcmp(value, "text") == 0) *format = OUTPUT_TEXT;
    else if (strcmp(value, "json") == 0) *format = OUTPUT_JSON;
    else return -1;
    return 0;
}

static int parse_index_option(const char *value, sk_index_mode *mode) {
    if (strcmp(value, "--no-index") == 0) {
        if (*mode == SK_INDEX_REBUILD || *mode == SK_INDEX_REQUIRED) return -1;
        *mode = SK_INDEX_DISABLED;
    } else if (strcmp(value, "--rebuild-index") == 0) {
        if (*mode == SK_INDEX_DISABLED) return -1;
        *mode = SK_INDEX_REBUILD;
    } else return -1;
    return 0;
}

static int parse_search_index_option(const char *value,
                                     sk_search_index_mode *mode) {
    if (strcmp(value, "--no-search-index") == 0) {
        if (*mode == SK_SEARCH_INDEX_REBUILD
            || *mode == SK_SEARCH_INDEX_REQUIRED) return -1;
        *mode = SK_SEARCH_INDEX_DISABLED;
    } else if (strcmp(value, "--rebuild-search-index") == 0) {
        if (*mode == SK_SEARCH_INDEX_DISABLED) return -1;
        *mode = SK_SEARCH_INDEX_REBUILD;
    } else return -1;
    return 0;
}

static int command_options(int argc, char **argv, int start, output_format *format,
                           int *allow_invalid, sk_index_mode *index_mode) {
    *format = OUTPUT_TEXT;
    *allow_invalid = 0;
    for (int i = start; i < argc; i++) {
        if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], format) != 0) return -1;
        } else if (strcmp(argv[i], "--allow-invalid") == 0) *allow_invalid = 1;
        else if (parse_index_option(argv[i], index_mode) != 0) return -1;
    }
    return 0;
}

static int load_vault(const char *path, int allow_invalid, sk_index_mode index_mode,
                      sk_index_stats *stats, sk_vault *vault) {
    char error[512] = {0};
    if (sk_vault_load(path, allow_invalid, index_mode, stats, vault,
                      error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-knowledge: %s\n",
                error[0] ? error : "cannot index Markdown vault");
        return -1;
    }
    return 0;
}

static void write_json(char *json, size_t size) {
    fwrite(json, 1, size, stdout);
    fputc('\n', stdout);
    free(json);
}

static int command_index(int argc, char **argv) {
    if (argc < 3) return 2;
    output_format format;
    int allow_invalid = 0;
    sk_index_mode index_mode = SK_INDEX_REQUIRED;
    if (command_options(argc, argv, 3, &format, &allow_invalid, &index_mode) != 0
        || index_mode == SK_INDEX_DISABLED) return 2;
    sk_vault vault; sk_vault_init(&vault);
    sk_index_stats stats = {0};
    if (load_vault(argv[2], allow_invalid, index_mode, &stats, &vault) != 0) return 1;
    if (format == OUTPUT_JSON) {
        size_t size = 0;
        char *json = sk_index_json(&vault, &stats, &size);
        if (!json) { sk_vault_free(&vault); return 1; }
        write_json(json, size);
    } else {
        printf("Knowledge index: %zu notes, %zu refreshed, %zu reused, %zu removed, %zu invalid\n",
               vault.note_count, stats.refreshed_notes, stats.reused_notes,
               stats.removed_notes, vault.invalid_note_count);
    }
    sk_vault_free(&vault);
    return 0;
}

static int command_search_index(int argc, char **argv) {
    if (argc < 3) return 2;
    output_format format = OUTPUT_TEXT;
    int allow_invalid = 0;
    sk_index_mode index_mode = SK_INDEX_AUTO;
    sk_search_index_mode search_mode = SK_SEARCH_INDEX_REQUIRED;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], &format) != 0) return 2;
        } else if (strcmp(argv[i], "--allow-invalid") == 0) {
            allow_invalid = 1;
        } else if (parse_index_option(argv[i], &index_mode) == 0) {
            continue;
        } else if (parse_search_index_option(argv[i], &search_mode) != 0) {
            return 2;
        }
    }
    if (search_mode == SK_SEARCH_INDEX_DISABLED) return 2;
    sk_vault vault; sk_vault_init(&vault);
    sk_index_stats index_stats = {0};
    if (load_vault(argv[2], allow_invalid, index_mode,
                   &index_stats, &vault) != 0) return 1;
    sk_search_index_stats search_stats = {0};
    char error[512] = {0};
    if (sk_search_refresh(&vault, search_mode, &search_stats,
                          error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-knowledge: %s\n",
                error[0] ? error : "cannot refresh full-text search index");
        sk_vault_free(&vault);
        return 1;
    }
    if (format == OUTPUT_JSON) {
        size_t size = 0;
        char *json = sk_search_index_json(&vault, &search_stats, &size);
        if (!json) { sk_vault_free(&vault); return 1; }
        write_json(json, size);
    } else {
        printf("Knowledge search index: %zu notes, %zu searchable, %zu refreshed, "
               "%zu reused, %zu removed\n",
               vault.note_count, search_stats.searchable_notes,
               search_stats.refreshed_notes, search_stats.reused_notes,
               search_stats.removed_notes);
    }
    sk_vault_free(&vault);
    return 0;
}

static int command_search(int argc, char **argv) {
    if (argc < 4) return 2;
    output_format format = OUTPUT_TEXT;
    int allow_invalid = 0;
    size_t limit = 20U;
    sk_index_mode index_mode = SK_INDEX_AUTO;
    sk_search_index_mode search_mode = SK_SEARCH_INDEX_AUTO;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], &format) != 0) return 2;
        } else if (strcmp(argv[i], "--limit") == 0 && i + 1 < argc) {
            char *end = NULL;
            unsigned long value = strtoul(argv[++i], &end, 10);
            if (!end || *end || value == 0 || value > SK_SEARCH_RESULT_LIMIT)
                return 2;
            limit = (size_t)value;
        } else if (strcmp(argv[i], "--allow-invalid") == 0) {
            allow_invalid = 1;
        } else if (parse_index_option(argv[i], &index_mode) == 0) {
            continue;
        } else if (parse_search_index_option(argv[i], &search_mode) != 0) {
            return 2;
        }
    }
    sk_vault vault; sk_vault_init(&vault);
    sk_index_stats index_stats = {0};
    if (load_vault(argv[2], allow_invalid, index_mode,
                   &index_stats, &vault) != 0) return 1;
    sk_search_response response = {0};
    char error[512] = {0};
    if (sk_search_execute(&vault, argv[3], limit, search_mode,
                          &response, error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-knowledge: %s\n",
                error[0] ? error : "cannot search Markdown vault");
        sk_vault_free(&vault);
        return 1;
    }
    if (format == OUTPUT_JSON) {
        size_t size = 0;
        char *json = sk_search_json(&vault, &response, &size);
        if (!json) {
            sk_search_response_free(&response);
            sk_vault_free(&vault);
            return 1;
        }
        write_json(json, size);
    } else {
        printf("Knowledge search: %zu matches, %zu returned, %zu searchable, "
               "%zu unsearchable\n",
               response.total_matches, response.result_count,
               response.stats.searchable_notes,
               response.stats.unsearchable_notes);
        for (size_t index = 0; index < response.result_count; index++)
            printf("%zu\t%s\n", response.results[index].rank,
                   vault.notes[response.results[index].note_index].id);
    }
    sk_search_response_free(&response);
    sk_vault_free(&vault);
    return 0;
}

static int command_inspect(int argc, char **argv) {
    if (argc < 3) return 2;
    output_format format;
    int allow_invalid = 0;
    sk_index_mode index_mode = SK_INDEX_AUTO;
    if (command_options(argc, argv, 3, &format, &allow_invalid, &index_mode) != 0)
        return 2;
    sk_vault vault; sk_vault_init(&vault);
    sk_index_stats stats = {0};
    if (load_vault(argv[2], allow_invalid, index_mode, &stats, &vault) != 0) return 1;
    if (format == OUTPUT_JSON) {
        size_t size = 0;
        char *json = sk_inspect_json(&vault, &size);
        if (!json) { sk_vault_free(&vault); return 1; }
        write_json(json, size);
    } else {
        size_t missing = 0, ambiguous = 0;
        for (size_t i = 0; i < vault.reference_count; i++) {
            if (vault.references[i].status == SK_REF_MISSING) missing++;
            else if (vault.references[i].status == SK_REF_AMBIGUOUS) ambiguous++;
        }
        printf("Knowledge vault: %zu notes, %zu references, %zu missing, %zu ambiguous, %zu invalid\n",
               vault.note_count, vault.reference_count, missing, ambiguous,
               vault.invalid_note_count);
    }
    sk_vault_free(&vault);
    return 0;
}

static int command_notes(int argc, char **argv) {
    if (argc < 3) return 2;
    output_format format;
    int allow_invalid = 0;
    sk_index_mode index_mode = SK_INDEX_AUTO;
    if (command_options(argc, argv, 3, &format, &allow_invalid, &index_mode) != 0)
        return 2;
    sk_vault vault; sk_vault_init(&vault);
    sk_index_stats stats = {0};
    if (load_vault(argv[2], allow_invalid, index_mode, &stats, &vault) != 0) return 1;
    if (format == OUTPUT_JSON) {
        size_t size = 0;
        char *json = sk_notes_json(&vault, &size);
        if (!json) { sk_vault_free(&vault); return 1; }
        write_json(json, size);
    } else {
        printf("Knowledge notes: %zu notes, %zu bytes, %zu invalid\n",
               vault.note_count, vault.total_source_bytes, vault.invalid_note_count);
    }
    sk_vault_free(&vault);
    return 0;
}

static int command_graph(int argc, char **argv) {
    if (argc < 3) return 2;
    output_format format = OUTPUT_TEXT;
    const char *scope = NULL;
    unsigned depth = 1;
    int allow_invalid = 0;
    sk_index_mode index_mode = SK_INDEX_AUTO;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], &format) != 0) return 2;
        } else if (strcmp(argv[i], "--scope") == 0 && i + 1 < argc) {
            scope = argv[++i];
        } else if (strcmp(argv[i], "--allow-invalid") == 0) {
            allow_invalid = 1;
        } else if (strcmp(argv[i], "--depth") == 0 && i + 1 < argc) {
            char *end = NULL;
            unsigned long value = strtoul(argv[++i], &end, 10);
            if (!end || *end || value > SK_GRAPH_MAX_DEPTH) return 2;
            depth = (unsigned)value;
        } else if (parse_index_option(argv[i], &index_mode) != 0) return 2;
    }
    if (!scope && depth != 1U) return 2;
    sk_vault vault; sk_vault_init(&vault);
    sk_index_stats stats = {0};
    if (load_vault(argv[2], allow_invalid, index_mode, &stats, &vault) != 0) return 1;
    size_t scope_index = SIZE_MAX;
    char error[256] = {0};
    if (scope && sk_find_note_query(&vault, scope, &scope_index,
                                    error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-knowledge: %s\n", error);
        sk_vault_free(&vault);
        return 1;
    }
    size_t size = 0;
    char *json = sk_graph_json(&vault, scope_index, scope ? depth : 0U,
                               &size, error, sizeof(error));
    if (!json) {
        fprintf(stderr, "synapse-knowledge: %s\n",
                error[0] ? error : "cannot build bounded knowledge graph");
        sk_vault_free(&vault);
        return 1;
    }
    if (format == OUTPUT_JSON) write_json(json, size);
    else {
        printf("Knowledge graph: %zu bytes, scope %s, depth %u\n", size,
               scope ? vault.notes[scope_index].id : "global", scope ? depth : 0U);
        free(json);
    }
    sk_vault_free(&vault);
    return 0;
}

static int command_backlinks(int argc, char **argv) {
    if (argc < 4) return 2;
    output_format format;
    int allow_invalid = 0;
    sk_index_mode index_mode = SK_INDEX_AUTO;
    if (command_options(argc, argv, 4, &format, &allow_invalid, &index_mode) != 0)
        return 2;
    sk_vault vault; sk_vault_init(&vault);
    sk_index_stats stats = {0};
    if (load_vault(argv[2], allow_invalid, index_mode, &stats, &vault) != 0) return 1;
    char error[256] = {0};
    size_t note_index = 0;
    if (sk_find_note_query(&vault, argv[3], &note_index, error, sizeof(error)) != 0) {
        fprintf(stderr, "synapse-knowledge: %s\n", error);
        sk_vault_free(&vault);
        return 1;
    }
    size_t size = 0;
    char *json = sk_backlinks_json(&vault, note_index, &size);
    if (!json) { sk_vault_free(&vault); return 1; }
    if (format == OUTPUT_JSON) write_json(json, size);
    else {
        size_t count = 0;
        for (size_t i = 0; i < vault.reference_count; i++)
            if ((vault.references[i].status == SK_REF_RESOLVED
                 || vault.references[i].status == SK_REF_SELF)
                && vault.references[i].destination_index == note_index) count++;
        printf("Backlinks for %s: %zu\n", vault.notes[note_index].id, count);
        free(json);
    }
    sk_vault_free(&vault);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        puts("synapse-knowledge " SK_VERSION);
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--help") == 0
                      || strcmp(argv[1], "-h") == 0)) {
        usage(stdout);
        return 0;
    }
    int result = 2;
    if (argc >= 2 && strcmp(argv[1], "index") == 0)
        result = command_index(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "search-index") == 0)
        result = command_search_index(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "search") == 0)
        result = command_search(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "inspect") == 0)
        result = command_inspect(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "notes") == 0)
        result = command_notes(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "graph") == 0)
        result = command_graph(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "backlinks") == 0)
        result = command_backlinks(argc, argv);
    if (result == 2) usage(stderr);
    return result;
}
