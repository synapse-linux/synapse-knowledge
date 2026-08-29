# JSON contracts

All schema majors are exact. Absolute vault and derived-index paths are absent
from every output.

## `synapse.knowledge.index/v1`

Contains `schema`, `vaultSha256` and a summary with `notes`, `sourceBytes`,
`refreshedNotes`, `reusedNotes`, `removedNotes` and `invalidNotes`. Transition
counts describe the current atomic refresh.

## `synapse.knowledge.search-index/v1`

Contains `schema`, `vaultSha256` and a summary with `notes`, `sourceBytes`,
`searchableNotes`, `unsearchableNotes`, `refreshedNotes`, `reusedNotes` and
`removedNotes`. It describes one atomic generation of the separate contentless
FTS cache.

## `synapse.knowledge.search/v1`

Contains only `schema`, `vaultSha256`, the exact bounded literal `query`, a
summary and ordered `results`. Summary fields are `matches`, `returned`, `limit`,
`searchableNotes` and `unsearchableNotes`.

Each unique result contains sequential `rank`, relative `id`, title, source
SHA-256/size, parse status and `snippet`. The snippet contains `startByte`,
`endByte`, nested non-empty `matchStartByte`/`matchEndByte`, and `text` equal
byte-for-byte to that source range. Sources are reopened and hash-validated after
the FTS query; snippet text is never retrieved from SQLite.

## `synapse.knowledge.inspect/v1`

Read-only summary of note/source/reference/metadata counts, reference resolution
states, explicitly invalid notes and skipped filesystem entries. Its bytes are
independent of persistent versus memory-only parser-contract loading.

## `synapse.knowledge.notes/v1`

Deterministically ordered note inventory with relative `id`, title, source hash
and size, parse status, aliases and tags plus bounded aggregate counts.

## `synapse.knowledge.graph/v1`

Deterministic global or local note graph. `scope` is empty globally or the exact
selected relative note ID. Local `depth` is zero through eight. Nodes retain
source identity and metadata. Edges aggregate resolved occurrences. Missing and
ambiguous references retain source ranges and bounded candidates. External links,
attachments and self-references do not become graph edges.

## `synapse.knowledge.backlinks/v1`

Backlink occurrences for one uniquely resolved note query. Each item contains a
relative source ID, typed link kind, optional heading/block/label and exact
half-open byte range in the source Markdown.

## Consumed `synapse.doc.links/v1`

Synapse Knowledge accepts only the exact major and validates source size/hash,
metadata, typed link fields and byte ranges. Cached packets are additionally
bound to a validated `synapse-doc --version` identity and reparsed whenever the
source digest changes. No best-effort or partially understood packet is used.

Desktop-only Doc presentation, Editor mutation/watch and Chart view contracts
belong to the separate `synapse-knowledge-gui` repository.
