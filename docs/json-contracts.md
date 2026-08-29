# JSON contracts

All schema majors are exact. Absolute vault paths are absent from every output.

## `synapse.knowledge.inspect/v1`

Read-only summary containing `vaultSha256` and bounded counts for notes, source
bytes, references, resolution states, metadata, explicitly invalid notes,
skipped symlinks and skipped control directories.

## `synapse.knowledge.graph/v1`

Deterministic global or bounded local note graph. `scope` is empty for a global
graph or contains the exact selected note ID; `depth` is zero globally and 0–8
for a local undirected-neighbor projection. Nodes use normalized vault-relative path IDs and
contain title, source hash/bytes, parse `status`, aliases and tags. Edges contain resolved source
and destination IDs plus the number of source occurrences. Missing and ambiguous
references remain in `unresolved` with source ranges and bounded candidates.
External links, attachments and self-references do not become graph edges.

## `synapse.knowledge.backlinks/v1`

Backlink occurrences for one uniquely resolved note query. Each item contains
the relative source ID, typed link kind, optional heading/block/label, and the
half-open byte range in the source Markdown file.

## Consumed `synapse.doc.links/v1`

Synapse Knowledge accepts only the exact major and validates source size, hash,
metadata, typed link fields and byte ranges. It does not accept a best-effort or
partially understood parser response.
