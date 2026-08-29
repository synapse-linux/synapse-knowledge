# Synapse Knowledge

Local-first Markdown vault tooling for Synapse. The C17 authority inventories
notes, aliases, tags and source-ranged links; maintains a disposable incremental
index; resolves deterministic backlinks; and emits typed knowledge graphs without
changing the vault. An optional Qt 6 Widgets client adds native source editing,
Synapse Doc previews and Synapse Chart graph launch without moving Markdown
parsing, filesystem, graph-layout or graph-rendering authority into the GUI.

```bash
synapse-knowledge index ~/Notes --format json
synapse-knowledge inspect ~/Notes --format json
synapse-knowledge notes ~/Notes --format json
synapse-knowledge graph ~/Notes --scope Home --depth 2 --format json
synapse-knowledge backlinks ~/Notes Home --format json

synapse-knowledge-gui --vault /absolute/path/to/Notes --note Home.md
```

Markdown parsing is delegated to `synapse-doc links` through bounded direct argv
and exact `synapse.doc.links/v1` JSON. Graph presentation remains delegated to
Synapse Chart. The application does not copy either implementation, execute a
shell, load Obsidian plugins or interpret `.obsidian` content. `.obsidian`,
`.git` and `.trash` subtrees are skipped; symlinks are never followed.

## Qt 6 lossless editor and derived views

The GUI consumes `synapse.knowledge.notes/v1` and backlink contracts from the C
CLI. It opens source through `synapse.editor.document/v1`, and every user edit is
converted into a half-open UTF-8 byte-range operation. The complete bounded
operation journal is previewed by Synapse Editor before the GUI accepts the new
text. Undo and redo are Editor operations rather than an independent GUI history.

Saving requires the original source SHA-256 and invokes the Editor's explicit
atomic write path. A one-second bounded Editor watcher detects source identity or
content changes and disables saving until the user reloads. The GUI never writes
a Markdown file itself. BOM and CRLF source form remains intact outside the exact
edited range; newly inserted line endings follow the document's dominant form.
After a successful save, Synapse Knowledge refreshes its disposable index and
reloads the authoritative note contract. The preview writes only the current
Editor-approved bytes to a private temporary file, consumes exact
`synapse.doc.presentation/v1`, verifies source hash, byte ranges and inline source
payloads, then renders typed blocks and runs with native Qt text primitives.
Leading frontmatter is metadata rather than visual body text. The GUI never
interprets Markdown, activates document links, creates rich-text tooltips from
source targets or executes raw HTML.

The graph action is disabled while edits are pending. It requests a depth-2 local
`synapse.knowledge.graph/v1` projection for the selected saved note, stores the
derived packet in a private temporary file and delegates interactive presentation
to `synapse-chart view`. Success requires an exact `synapse.chart.view/v1`
receipt. Knowledge does not duplicate Chart layout or renderer code.

The first graphical slice provides:

- bounded note inventory and local title/path/tag filtering;
- native Qt text shaping, IME, clipboard and accessibility behavior;
- source editing, Editor-backed undo/redo and conflict-safe save;
- typed invalid-note and external-conflict banners;
- backlinks with navigation to their relative source notes;
- a non-executing native preview over Synapse Doc's source-ranged Markdown
  presentation contract;
- bounded local interactive graphs launched only through Synapse Chart;
- direct-argv, timeout-bound provider processes with exact-major validation;
- 64 selectable pinned GUI locale IDs with deterministic `en_US` per-message
  fallback and RTL layout direction.

Only the `en_US` catalog is translated in this development branch. The other 63
catalogs are deliberately unfinished and fall back to English; translation
coverage must not be described as production-complete. Nested/extended Markdown
presentation, note creation/rename, attachment workflows and full-text search
remain later independently gated GUI capabilities.

## Disposable incremental index

Every command inventories and hashes Markdown sources, then reuses parser
contracts only when relative note ID, source size, SHA-256 and validated Synapse
Doc identity all match. New and changed notes are reparsed; deleted IDs are
removed in the same SQLite transaction. Resolution uses sorted path, basename
and alias indexes rather than scanning every note for every link.

The private database defaults to:

```text
${XDG_CACHE_HOME:-$HOME/.cache}/synapse-knowledge/indexes/<vault-identity>.sqlite3
```

`SYNAPSE_KNOWLEDGE_CACHE_HOME` selects another bounded absolute cache root. The
root and generated directories must be private, owned, real directories. The
database is mode `0600`, non-symlinked, schema-versioned and bound to a one-way
identity of the canonical vault root; it stores no absolute vault path or
Markdown body.

- `index` requires persistent storage and reports refreshed/reused/removed notes.
- `--rebuild-index` atomically discards the generated database and reparses all
  notes.
- `--no-index` performs a memory-only scan and writes no persistent data.
- Other commands fall back to memory-only operation only when no cache
  environment exists.

Removing the database loses no user data. Qualification on a 26.8k-note vault
measured about 38 seconds for the first build and about 0.4 seconds for an
unchanged refresh.

## Bounded safe profile

- Up to 32,768 Markdown notes, 65,536 references and 262,144 metadata values.
- Global graph output is capped at 4,096 notes; larger vaults use local
  `--scope NOTE --depth 0..8` projections.
- Up to 512 MiB aggregate Markdown, 64 directory levels, 32 MiB per parser
  contract and a 2 GiB derived database ceiling.
- Native preview inherits Synapse Doc's 8 MiB source, 32,768-block,
  262,144-inline-run and 32 MiB JSON bounds; larger Editor-readable notes remain
  editable with an explicit unavailable preview.
- Stable note identity is the case-sensitive normalized vault-relative path.
- Exact path resolution wins; basename and aliases must resolve uniquely.
- External URLs and attachments remain typed but are not note graph edges.
- Machine output contains no absolute vault path.
- Default indexing fails on invalid knowledge syntax. Explicit `--allow-invalid`
  retains a visible `status=invalid` node without inferred links.

## Building

The CLI remains buildable without Qt. A Qt 6 SDK enables the GUI automatically.

```bash
make CORE_ROOT=/tmp/staged-core BUILD_GUI=0 clean all test

make CORE_ROOT=/tmp/staged-core BUILD_GUI=1 \
     DOC_BINARY=/absolute/path/to/synapse-doc \
     EDITOR_BINARY=/absolute/path/to/synapse-editor \
     CHART_BINARY=/absolute/path/to/synapse-chart clean all test
```

Development/testing provider overrides are accepted only as direct executable
paths through `--knowledge-provider`, `--editor-provider`, `--doc-provider` and
`--chart-provider`. Production defaults are fixed sibling or `/usr/bin` providers.
Packaging, installation and Synapse OS composition remain separate acceptance
gates.
