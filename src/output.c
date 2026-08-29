// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "knowledge_internal.h"

#include <json-c/json.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    size_t source;
    size_t destination;
} graph_edge;

static char *serialize(json_object *root, size_t *size_out) {
    if (!root) return NULL;
    const char *text = json_object_to_json_string_ext(
        root, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    size_t size = strlen(text);
    if (size > SK_OUTPUT_LIMIT) { json_object_put(root); return NULL; }
    char *copy = malloc(size + 1U);
    if (copy) {
        memcpy(copy, text, size + 1U);
        if (size_out) *size_out = size;
    }
    json_object_put(root);
    return copy;
}

static json_object *string_array(char *const *values, size_t count) {
    json_object *array = json_object_new_array();
    if (!array) return NULL;
    for (size_t i = 0; i < count; i++)
        json_object_array_add(array, json_object_new_string(values[i]));
    return array;
}

static void reference_counts(const sk_vault *vault, size_t counts[6]) {
    memset(counts, 0, 6U * sizeof(*counts));
    for (size_t i = 0; i < vault->reference_count; i++)
        if ((unsigned)vault->references[i].status < 6U)
            counts[vault->references[i].status]++;
}

char *sk_index_json(const sk_vault *vault, const sk_index_stats *stats,
                    size_t *size_out) {
    if (!vault || !stats || !stats->persistent) return NULL;
    json_object *root = json_object_new_object();
    json_object *summary = json_object_new_object();
    if (!root || !summary) {
        if (root) json_object_put(root);
        if (summary) json_object_put(summary);
        return NULL;
    }
    json_object_object_add(root, "schema",
                           json_object_new_string("synapse.knowledge.index/v1"));
    json_object_object_add(root, "vaultSha256",
                           json_object_new_string(vault->vault_sha256));
    json_object_object_add(summary, "notes",
                           json_object_new_int64((int64_t)vault->note_count));
    json_object_object_add(summary, "sourceBytes",
                           json_object_new_int64((int64_t)vault->total_source_bytes));
    json_object_object_add(summary, "refreshedNotes",
                           json_object_new_int64((int64_t)stats->refreshed_notes));
    json_object_object_add(summary, "reusedNotes",
                           json_object_new_int64((int64_t)stats->reused_notes));
    json_object_object_add(summary, "removedNotes",
                           json_object_new_int64((int64_t)stats->removed_notes));
    json_object_object_add(summary, "invalidNotes",
                           json_object_new_int64((int64_t)vault->invalid_note_count));
    json_object_object_add(root, "summary", summary);
    return serialize(root, size_out);
}

char *sk_search_index_json(const sk_vault *vault,
                           const sk_search_index_stats *stats,
                           size_t *size_out) {
    if (!vault || !stats || !stats->persistent) return NULL;
    json_object *root = json_object_new_object();
    json_object *summary = json_object_new_object();
    if (!root || !summary) {
        if (root) json_object_put(root);
        if (summary) json_object_put(summary);
        return NULL;
    }
    json_object_object_add(root, "schema",
                           json_object_new_string("synapse.knowledge.search-index/v1"));
    json_object_object_add(root, "vaultSha256",
                           json_object_new_string(vault->vault_sha256));
    json_object_object_add(summary, "notes",
                           json_object_new_int64((int64_t)vault->note_count));
    json_object_object_add(summary, "sourceBytes",
                           json_object_new_int64((int64_t)vault->total_source_bytes));
    json_object_object_add(summary, "searchableNotes",
                           json_object_new_int64((int64_t)stats->searchable_notes));
    json_object_object_add(summary, "unsearchableNotes",
                           json_object_new_int64((int64_t)stats->unsearchable_notes));
    json_object_object_add(summary, "refreshedNotes",
                           json_object_new_int64((int64_t)stats->refreshed_notes));
    json_object_object_add(summary, "reusedNotes",
                           json_object_new_int64((int64_t)stats->reused_notes));
    json_object_object_add(summary, "removedNotes",
                           json_object_new_int64((int64_t)stats->removed_notes));
    json_object_object_add(root, "summary", summary);
    return serialize(root, size_out);
}

char *sk_search_json(const sk_vault *vault, const sk_search_response *response,
                     size_t *size_out) {
    if (!vault || !response || !response->query
        || response->result_count > response->limit
        || response->result_count > response->total_matches) return NULL;
    json_object *root = json_object_new_object();
    json_object *summary = json_object_new_object();
    json_object *results = json_object_new_array();
    if (!root || !summary || !results) {
        if (root) json_object_put(root);
        if (summary) json_object_put(summary);
        if (results) json_object_put(results);
        return NULL;
    }
    json_object_object_add(root, "schema",
                           json_object_new_string("synapse.knowledge.search/v1"));
    json_object_object_add(root, "vaultSha256",
                           json_object_new_string(vault->vault_sha256));
    json_object_object_add(root, "query", json_object_new_string(response->query));
    json_object_object_add(summary, "matches",
                           json_object_new_int64((int64_t)response->total_matches));
    json_object_object_add(summary, "returned",
                           json_object_new_int64((int64_t)response->result_count));
    json_object_object_add(summary, "limit",
                           json_object_new_int64((int64_t)response->limit));
    json_object_object_add(summary, "searchableNotes",
                           json_object_new_int64(
                               (int64_t)response->stats.searchable_notes));
    json_object_object_add(summary, "unsearchableNotes",
                           json_object_new_int64(
                               (int64_t)response->stats.unsearchable_notes));
    json_object_object_add(root, "summary", summary);
    for (size_t index = 0; index < response->result_count; index++) {
        const sk_search_result *result = &response->results[index];
        if (result->note_index >= vault->note_count || !result->snippet
            || result->snippet_end_byte < result->snippet_start_byte
            || strlen(result->snippet)
               != result->snippet_end_byte - result->snippet_start_byte) {
            json_object_put(root);
            json_object_put(results);
            return NULL;
        }
        const sk_note *note = &vault->notes[result->note_index];
        json_object *item = json_object_new_object();
        json_object *snippet = json_object_new_object();
        if (!item || !snippet) {
            if (item) json_object_put(item);
            if (snippet) json_object_put(snippet);
            json_object_put(root);
            json_object_put(results);
            return NULL;
        }
        json_object_object_add(item, "rank",
                               json_object_new_int64((int64_t)result->rank));
        json_object_object_add(item, "id", json_object_new_string(note->id));
        json_object_object_add(item, "title", json_object_new_string(note->title));
        json_object_object_add(item, "sourceSha256",
                               json_object_new_string(note->source_sha256));
        json_object_object_add(item, "sourceBytes",
                               json_object_new_int64((int64_t)note->source_bytes));
        json_object_object_add(item, "status",
                               json_object_new_string(note->parsed ? "parsed" : "invalid"));
        json_object_object_add(snippet, "startByte",
                               json_object_new_int64(
                                   (int64_t)result->snippet_start_byte));
        json_object_object_add(snippet, "endByte",
                               json_object_new_int64(
                                   (int64_t)result->snippet_end_byte));
        json_object_object_add(snippet, "matchStartByte",
                               json_object_new_int64(
                                   (int64_t)result->match_start_byte));
        json_object_object_add(snippet, "matchEndByte",
                               json_object_new_int64(
                                   (int64_t)result->match_end_byte));
        json_object_object_add(snippet, "text",
                               json_object_new_string_len(
                                   result->snippet,
                                   (int)(result->snippet_end_byte
                                         - result->snippet_start_byte)));
        json_object_object_add(item, "snippet", snippet);
        json_object_array_add(results, item);
    }
    json_object_object_add(root, "results", results);
    return serialize(root, size_out);
}

char *sk_inspect_json(const sk_vault *vault, size_t *size_out) {
    size_t counts[6]; reference_counts(vault, counts);
    json_object *root = json_object_new_object();
    json_object *summary = json_object_new_object();
    if (!root || !summary) {
        if (root) json_object_put(root);
        if (summary) json_object_put(summary);
        return NULL;
    }
    json_object_object_add(root, "schema",
                           json_object_new_string("synapse.knowledge.inspect/v1"));
    json_object_object_add(root, "vaultSha256",
                           json_object_new_string(vault->vault_sha256));
    json_object_object_add(summary, "notes", json_object_new_int64((int64_t)vault->note_count));
    json_object_object_add(summary, "sourceBytes",
                           json_object_new_int64((int64_t)vault->total_source_bytes));
    json_object_object_add(summary, "references",
                           json_object_new_int64((int64_t)vault->reference_count));
    json_object_object_add(summary, "resolved",
                           json_object_new_int64((int64_t)counts[SK_REF_RESOLVED]));
    json_object_object_add(summary, "self",
                           json_object_new_int64((int64_t)counts[SK_REF_SELF]));
    json_object_object_add(summary, "missing",
                           json_object_new_int64((int64_t)counts[SK_REF_MISSING]));
    json_object_object_add(summary, "ambiguous",
                           json_object_new_int64((int64_t)counts[SK_REF_AMBIGUOUS]));
    json_object_object_add(summary, "external",
                           json_object_new_int64((int64_t)counts[SK_REF_EXTERNAL]));
    json_object_object_add(summary, "attachments",
                           json_object_new_int64((int64_t)counts[SK_REF_ATTACHMENT]));
    json_object_object_add(summary, "metadataValues",
                           json_object_new_int64((int64_t)vault->metadata_value_count));
    json_object_object_add(summary, "invalidNotes",
                           json_object_new_int64((int64_t)vault->invalid_note_count));
    json_object_object_add(summary, "skippedSymlinks",
                           json_object_new_int64((int64_t)vault->skipped_symlinks));
    json_object_object_add(summary, "skippedControlDirectories",
                           json_object_new_int64((int64_t)vault->skipped_control_directories));
    json_object_object_add(root, "summary", summary);
    return serialize(root, size_out);
}

static int edge_compare(const void *left, const void *right) {
    const graph_edge *a = left, *b = right;
    if (a->source < b->source) return -1;
    if (a->source > b->source) return 1;
    if (a->destination < b->destination) return -1;
    if (a->destination > b->destination) return 1;
    return 0;
}

static json_object *note_json(const sk_note *note) {
    json_object *item = json_object_new_object();
    json_object *aliases = string_array(note->aliases, note->alias_count);
    json_object *tags = string_array(note->tags, note->tag_count);
    if (!item || !aliases || !tags) {
        if (item) json_object_put(item);
        if (aliases) json_object_put(aliases);
        if (tags) json_object_put(tags);
        return NULL;
    }
    json_object_object_add(item, "id", json_object_new_string(note->id));
    json_object_object_add(item, "title", json_object_new_string(note->title));
    json_object_object_add(item, "sourceSha256",
                           json_object_new_string(note->source_sha256));
    json_object_object_add(item, "sourceBytes",
                           json_object_new_int64((int64_t)note->source_bytes));
    json_object_object_add(item, "status",
                           json_object_new_string(note->parsed ? "parsed" : "invalid"));
    json_object_object_add(item, "aliases", aliases);
    json_object_object_add(item, "tags", tags);
    return item;
}

char *sk_notes_json(const sk_vault *vault, size_t *size_out) {
    if (!vault) return NULL;
    json_object *root = json_object_new_object();
    json_object *summary = json_object_new_object();
    json_object *notes = json_object_new_array();
    if (!root || !summary || !notes) {
        if (root) json_object_put(root);
        if (summary) json_object_put(summary);
        if (notes) json_object_put(notes);
        return NULL;
    }
    json_object_object_add(root, "schema",
                           json_object_new_string("synapse.knowledge.notes/v1"));
    json_object_object_add(root, "vaultSha256",
                           json_object_new_string(vault->vault_sha256));
    json_object_object_add(summary, "notes",
                           json_object_new_int64((int64_t)vault->note_count));
    json_object_object_add(summary, "sourceBytes",
                           json_object_new_int64((int64_t)vault->total_source_bytes));
    json_object_object_add(summary, "invalidNotes",
                           json_object_new_int64((int64_t)vault->invalid_note_count));
    for (size_t i = 0; i < vault->note_count; i++) {
        json_object *item = note_json(&vault->notes[i]);
        if (!item) {
            json_object_put(root);
            json_object_put(summary);
            json_object_put(notes);
            return NULL;
        }
        json_object_array_add(notes, item);
    }
    json_object_object_add(root, "summary", summary);
    json_object_object_add(root, "notes", notes);
    return serialize(root, size_out);
}

static json_object *unresolved_json(const sk_vault *vault, const sk_reference *reference) {
    json_object *item = json_object_new_object();
    json_object *candidates = json_object_new_array();
    if (!item || !candidates) {
        if (item) json_object_put(item);
        if (candidates) json_object_put(candidates);
        return NULL;
    }
    json_object_object_add(item, "source",
                           json_object_new_string(vault->notes[reference->source_index].id));
    json_object_object_add(item, "target", json_object_new_string(reference->target));
    json_object_object_add(item, "kind",
                           json_object_new_string(sk_link_kind_name(reference->kind)));
    json_object_object_add(item, "status",
                           json_object_new_string(sk_reference_status_name(reference->status)));
    json_object_object_add(item, "startByte",
                           json_object_new_int64((int64_t)reference->start_byte));
    json_object_object_add(item, "endByte",
                           json_object_new_int64((int64_t)reference->end_byte));
    for (size_t i = 0; i < reference->candidate_count; i++) {
        size_t index = reference->candidates[i];
        if (index < vault->note_count)
            json_object_array_add(candidates,
                                  json_object_new_string(vault->notes[index].id));
    }
    json_object_object_add(item, "candidates", candidates);
    return item;
}

static unsigned char *select_graph_nodes(const sk_vault *vault, size_t scope_index,
                                         unsigned depth, size_t *selected_count,
                                         char *error, size_t error_size) {
    unsigned char *selected = calloc(vault->note_count, 1U);
    size_t *distance = malloc(vault->note_count * sizeof(*distance));
    if (!selected || !distance) { free(selected); free(distance); return NULL; }
    for (size_t i = 0; i < vault->note_count; i++) distance[i] = SIZE_MAX;
    if (scope_index == SIZE_MAX) {
        if (vault->note_count > SK_GRAPH_MAX_NODES) {
            snprintf(error, error_size,
                     "global graph exceeds 4096 notes; select --scope and --depth");
            free(selected); free(distance);
            return NULL;
        }
        memset(selected, 1, vault->note_count);
        *selected_count = vault->note_count;
        free(distance);
        return selected;
    }
    if (scope_index >= vault->note_count || depth > SK_GRAPH_MAX_DEPTH) {
        snprintf(error, error_size, "graph scope or depth is invalid");
        free(selected); free(distance);
        return NULL;
    }
    selected[scope_index] = 1;
    distance[scope_index] = 0;
    size_t count = 1;
    for (unsigned level = 0; level < depth; level++) {
        for (size_t i = 0; i < vault->reference_count; i++) {
            const sk_reference *reference = &vault->references[i];
            if (reference->status != SK_REF_RESOLVED
                || reference->source_index >= vault->note_count
                || reference->destination_index >= vault->note_count) continue;
            size_t candidate = SIZE_MAX;
            if (distance[reference->source_index] == level
                && distance[reference->destination_index] == SIZE_MAX)
                candidate = reference->destination_index;
            else if (distance[reference->destination_index] == level
                     && distance[reference->source_index] == SIZE_MAX)
                candidate = reference->source_index;
            if (candidate != SIZE_MAX) {
                if (count >= SK_GRAPH_MAX_NODES) {
                    snprintf(error, error_size,
                             "scoped graph exceeds 4096 notes; reduce --depth");
                    free(selected); free(distance);
                    return NULL;
                }
                selected[candidate] = 1;
                distance[candidate] = level + 1U;
                count++;
            }
        }
    }
    *selected_count = count;
    free(distance);
    return selected;
}

char *sk_graph_json(const sk_vault *vault, size_t scope_index, unsigned depth,
                    size_t *size_out, char *error, size_t error_size) {
    size_t selected_count = 0;
    unsigned char *selected = select_graph_nodes(vault, scope_index, depth,
                                                  &selected_count, error, error_size);
    if (!selected) return NULL;
    graph_edge *edges = calloc(vault->reference_count ? vault->reference_count : 1U,
                               sizeof(*edges));
    if (!edges) { free(selected); return NULL; }
    size_t edge_occurrences = 0;
    for (size_t i = 0; i < vault->reference_count; i++) {
        const sk_reference *reference = &vault->references[i];
        if (reference->status != SK_REF_RESOLVED
            || reference->source_index >= vault->note_count
            || reference->destination_index >= vault->note_count
            || reference->source_index == reference->destination_index
            || !selected[reference->source_index]
            || !selected[reference->destination_index]) continue;
        edges[edge_occurrences++] = (graph_edge){
            .source = reference->source_index,
            .destination = reference->destination_index
        };
    }
    qsort(edges, edge_occurrences, sizeof(*edges), edge_compare);

    json_object *root = json_object_new_object();
    json_object *summary = json_object_new_object();
    json_object *nodes = json_object_new_array();
    json_object *edge_array = json_object_new_array();
    json_object *unresolved = json_object_new_array();
    if (!root || !summary || !nodes || !edge_array || !unresolved) goto fail;
    json_object_object_add(root, "schema",
                           json_object_new_string("synapse.knowledge.graph/v1"));
    json_object_object_add(root, "vaultSha256",
                           json_object_new_string(vault->vault_sha256));
    json_object_object_add(root, "scope", json_object_new_string(
        scope_index == SIZE_MAX ? "" : vault->notes[scope_index].id));
    json_object_object_add(root, "depth", json_object_new_int((int)depth));
    for (size_t i = 0; i < vault->note_count; i++) {
        if (!selected[i]) continue;
        json_object *item = note_json(&vault->notes[i]);
        if (!item) goto fail;
        json_object_array_add(nodes, item);
    }
    size_t unique_edges = 0;
    for (size_t i = 0; i < edge_occurrences;) {
        size_t end = i + 1U;
        while (end < edge_occurrences && edges[end].source == edges[i].source
               && edges[end].destination == edges[i].destination) end++;
        json_object *item = json_object_new_object();
        if (!item) goto fail;
        json_object_object_add(item, "source",
                               json_object_new_string(vault->notes[edges[i].source].id));
        json_object_object_add(item, "destination",
                               json_object_new_string(vault->notes[edges[i].destination].id));
        json_object_object_add(item, "count", json_object_new_int64((int64_t)(end - i)));
        json_object_array_add(edge_array, item);
        unique_edges++;
        i = end;
    }
    size_t unresolved_count = 0;
    for (size_t i = 0; i < vault->reference_count; i++) {
        const sk_reference *reference = &vault->references[i];
        if ((reference->status != SK_REF_MISSING
             && reference->status != SK_REF_AMBIGUOUS)
            || reference->source_index >= vault->note_count
            || !selected[reference->source_index]) continue;
        json_object *item = unresolved_json(vault, reference);
        if (!item) goto fail;
        json_object_array_add(unresolved, item);
        unresolved_count++;
    }
    json_object_object_add(summary, "nodes", json_object_new_int64((int64_t)selected_count));
    json_object_object_add(summary, "edges", json_object_new_int64((int64_t)unique_edges));
    json_object_object_add(summary, "edgeOccurrences",
                           json_object_new_int64((int64_t)edge_occurrences));
    json_object_object_add(summary, "unresolved",
                           json_object_new_int64((int64_t)unresolved_count));
    json_object_object_add(root, "summary", summary); summary = NULL;
    json_object_object_add(root, "nodes", nodes); nodes = NULL;
    json_object_object_add(root, "edges", edge_array); edge_array = NULL;
    json_object_object_add(root, "unresolved", unresolved); unresolved = NULL;
    free(edges); free(selected);
    return serialize(root, size_out);
fail:
    free(edges); free(selected);
    if (unresolved) json_object_put(unresolved);
    if (edge_array) json_object_put(edge_array);
    if (nodes) json_object_put(nodes);
    if (summary) json_object_put(summary);
    if (root) json_object_put(root);
    return NULL;
}

char *sk_backlinks_json(const sk_vault *vault, size_t note_index, size_t *size_out) {
    if (note_index >= vault->note_count) return NULL;
    json_object *root = json_object_new_object();
    json_object *items = json_object_new_array();
    if (!root || !items) {
        if (root) json_object_put(root);
        if (items) json_object_put(items);
        return NULL;
    }
    size_t count = 0;
    json_object_object_add(root, "schema",
                           json_object_new_string("synapse.knowledge.backlinks/v1"));
    json_object_object_add(root, "vaultSha256",
                           json_object_new_string(vault->vault_sha256));
    json_object_object_add(root, "note", json_object_new_string(vault->notes[note_index].id));
    json_object_object_add(root, "title",
                           json_object_new_string(vault->notes[note_index].title));
    for (size_t i = 0; i < vault->reference_count; i++) {
        const sk_reference *reference = &vault->references[i];
        if ((reference->status != SK_REF_RESOLVED && reference->status != SK_REF_SELF)
            || reference->destination_index != note_index) continue;
        json_object *item = json_object_new_object();
        if (!item) { json_object_put(root); json_object_put(items); return NULL; }
        json_object_object_add(item, "source",
                               json_object_new_string(vault->notes[reference->source_index].id));
        json_object_object_add(item, "kind",
                               json_object_new_string(sk_link_kind_name(reference->kind)));
        json_object_object_add(item, "heading", json_object_new_string(reference->heading));
        json_object_object_add(item, "block", json_object_new_string(reference->block));
        json_object_object_add(item, "label", json_object_new_string(reference->label));
        json_object_object_add(item, "startByte",
                               json_object_new_int64((int64_t)reference->start_byte));
        json_object_object_add(item, "endByte",
                               json_object_new_int64((int64_t)reference->end_byte));
        json_object_array_add(items, item);
        count++;
    }
    json_object_object_add(root, "count", json_object_new_int64((int64_t)count));
    json_object_object_add(root, "backlinks", items);
    return serialize(root, size_out);
}
