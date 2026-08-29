# JSON contracts

All schema majors are exact. Absolute vault and derived-index paths are absent
from every output.

## `synapse.knowledge.index/v1`

Result of one persistent incremental refresh. The root contains only:

- `schema`: exact value `synapse.knowledge.index/v1`;
- `vaultSha256`: deterministic digest of ordered relative note IDs and source
  digests;
- `summary`: bounded counts for `notes`, `sourceBytes`, `refreshedNotes`,
  `reusedNotes`, `removedNotes` and `invalidNotes`.

`refreshedNotes` counts new or content-changed sources submitted to Synapse Doc
in this generation, including explicitly accepted invalid notes. `reusedNotes`
counts source-identical cached contracts that were revalidated. `removedNotes`
counts stale relative identities deleted in the same transaction. The three
transition counts describe this refresh, not user-authored state.

## `synapse.knowledge.inspect/v1`

Read-only summary containing `vaultSha256` and bounded counts for notes, source
bytes, references, resolution states, metadata, explicitly invalid notes,
skipped symlinks and skipped control directories. Its shape and bytes are
independent of whether parser packets came from the persistent index or a
memory-only scan.

## `synapse.knowledge.notes/v1`

Bounded, deterministically ordered note inventory for presentation clients. The
root contains only `schema`, `vaultSha256`, `summary` and `notes`. `summary`
contains `notes`, `sourceBytes` and `invalidNotes`. Each note contains the
normalized relative `id`, title, source SHA-256 and byte count, parse `status`,
aliases and tags. Absolute vault paths are never emitted.

## `synapse.knowledge.graph/v1`

Deterministic global or bounded local note graph. `scope` is empty for a global
graph or contains the exact selected note ID; `depth` is zero globally and 0–8
for a local undirected-neighbor projection. Nodes use normalized vault-relative
path IDs and contain title, source hash/bytes, parse `status`, aliases and tags.
Edges contain resolved source and destination IDs plus the number of source
occurrences. Missing and ambiguous references remain in `unresolved` with
source ranges and bounded candidates. External links, attachments and
self-references do not become graph edges.

## `synapse.knowledge.backlinks/v1`

Backlink occurrences for one uniquely resolved note query. Each item contains
the relative source ID, typed link kind, optional heading/block/label, and the
half-open byte range in the source Markdown file.

## Consumed `synapse.doc.links/v1`

Synapse Knowledge accepts only the exact major and validates source size, hash,
metadata, typed link fields and byte ranges. Cached packets are additionally
bound to the validated `synapse-doc --version` identity and reparsed from
Markdown whenever the source digest changes. It never accepts a best-effort or
partially understood parser response.

## Consumed `synapse.doc.presentation/v1`

The optional Qt preview accepts only a Markdown presentation whose source byte
count and SHA-256 exactly match the current raw bytes already approved by Synapse
Editor. Root, frontmatter, blocks and inline runs use exact key sets. Every
half-open byte range must be ordered, bounded, aligned to a UTF-8 boundary and
contained by its parent. Every run's text must decode byte-for-byte from its
reported source payload range; block display text must equal the ordered run
text. Non-whitespace source outside frontmatter must be covered by an ordered
non-generated block range, preventing a source-matching packet from silently
omitting body content. Generated warnings are the sole zero-range blocks.

Unknown kinds, invalid levels, overlapping ranges, excessive strings/counts,
incorrect external flags, inconsistent warning counts and stale packets are
rejected. Frontmatter is validated but excluded from visual body blocks. Qt maps
only the typed roles to native character formats. Source targets never become
anchors, rich-text tooltips, HTML or executable content.

## Consumed `synapse.chart.view/v1`

After producing and bounding a local graph, the GUI delegates it to Synapse Chart
and accepts only a knowledge-graph `global` view receipt with a valid derived
artifact size/SHA-256 and `opened=true`. The receipt contains no artifact path.
Unknown majors, C4 receipts, false `opened` values and extra fields fail closed.
