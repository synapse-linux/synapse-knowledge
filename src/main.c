// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "knowledge_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { OUTPUT_TEXT, OUTPUT_JSON } output_format;

static void usage(FILE *output) {
    fputs("Usage:\n"
          "  synapse-knowledge inspect VAULT [--format text|json]\n"
          "  synapse-knowledge graph VAULT [--format text|json]\n"
          "  synapse-knowledge backlinks VAULT NOTE [--format text|json]\n"
          "\n"
          "Read-only bounded Markdown vault inventory. Parsing is delegated to\n"
          "Synapse Doc through its exact synapse.doc.links/v1 contract.\n",
          output);
}

static int parse_format(const char *value, output_format *format) {
    if (strcmp(value, "text") == 0) *format = OUTPUT_TEXT;
    else if (strcmp(value, "json") == 0) *format = OUTPUT_JSON;
    else return -1;
    return 0;
}

static int command_options(int argc, char **argv, int start, output_format *format) {
    *format = OUTPUT_TEXT;
    for (int i = start; i < argc; i++) {
        if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            if (parse_format(argv[++i], format) != 0) return -1;
        } else return -1;
    }
    return 0;
}

static int load_vault(const char *path, sk_vault *vault) {
    char error[512] = {0};
    if (sk_vault_load(path, vault, error, sizeof(error)) != 0) {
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

static int command_inspect(int argc, char **argv) {
    if (argc < 3) return 2;
    output_format format;
    if (command_options(argc, argv, 3, &format) != 0) return 2;
    sk_vault vault; sk_vault_init(&vault);
    if (load_vault(argv[2], &vault) != 0) return 1;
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
        printf("Knowledge vault: %zu notes, %zu references, %zu missing, %zu ambiguous\n",
               vault.note_count, vault.reference_count, missing, ambiguous);
    }
    sk_vault_free(&vault);
    return 0;
}

static int command_graph(int argc, char **argv) {
    if (argc < 3) return 2;
    output_format format;
    if (command_options(argc, argv, 3, &format) != 0) return 2;
    sk_vault vault; sk_vault_init(&vault);
    if (load_vault(argv[2], &vault) != 0) return 1;
    size_t size = 0;
    char *json = sk_graph_json(&vault, &size);
    if (!json) { sk_vault_free(&vault); return 1; }
    if (format == OUTPUT_JSON) write_json(json, size);
    else {
        size_t edges = 0;
        for (size_t i = 0; i < vault.reference_count; i++)
            if (vault.references[i].status == SK_REF_RESOLVED
                && vault.references[i].source_index
                   != vault.references[i].destination_index) edges++;
        printf("Knowledge graph: %zu nodes, %zu resolved edge occurrences\n",
               vault.note_count, edges);
        free(json);
    }
    sk_vault_free(&vault);
    return 0;
}

static int command_backlinks(int argc, char **argv) {
    if (argc < 4) return 2;
    output_format format;
    if (command_options(argc, argv, 4, &format) != 0) return 2;
    sk_vault vault; sk_vault_init(&vault);
    if (load_vault(argv[2], &vault) != 0) return 1;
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
    if (argc >= 2 && strcmp(argv[1], "inspect") == 0)
        result = command_inspect(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "graph") == 0)
        result = command_graph(argc, argv);
    else if (argc >= 2 && strcmp(argv[1], "backlinks") == 0)
        result = command_backlinks(argc, argv);
    if (result == 2) usage(stderr);
    return result;
}
