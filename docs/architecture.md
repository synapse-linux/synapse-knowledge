# Architecture

```text
Markdown vault
      │ bounded descriptor-relative traversal, no links/control directories
      ▼
relative note inventory + source SHA-256
      │                          │ unchanged validated identity
      │ changed/new              ◄──────── disposable SQLite index
      ▼                          │ relative IDs + parser contracts only
Synapse Doc: synapse.doc.links/v1│
      │ exact-major validation   │
      └──────────────────────────┘
                   │
                   ▼
typed notes + source-ranged references
      │ bounded sorted path/basename/alias resolution
      ├──────────────► inspect/notes/backlinks ──► Qt 6 presentation
      ▼                                              │ Editor-approved raw bytes
synapse.knowledge.graph/v1 ─────► Synapse Chart      ├──► Synapse Doc presentation
      ▲                         interactive view      ▼
      └──── bounded local scope               Synapse Editor contracts
                                               preview/history/watch/write
```

Markdown and attachments remain authoritative. Every index and graph is derived
and disposable. The scanner keeps absolute paths only in process memory for
bounded child invocations; contracts and the database expose or store relative
note IDs rather than the absolute vault root.

## Filesystem and parser boundary

Directory traversal uses descriptor-relative inspection with
`AT_SYMLINK_NOFOLLOW` and `O_NOFOLLOW`. Control directories are not entered.
Every Markdown source is hashed on every refresh, so reuse never depends only on
mtime. Synapse Doc runs as an unprivileged child through a direct argument
vector; stdout is nonblocking, capped and timeout-bound. Its bounded `--version`
identity and every cached contract are validated before reuse.

Unknown schema majors or malformed values fail the scan by default. With
explicit `--allow-invalid`, a rejected file remains a hashed typed
`status=invalid` note with no inferred metadata or links. A cached invalid note
is rejected unless the same explicit option is present.

## Persistent index boundary

The index is a private SQLite database below a private cache directory. Its file
name is derived from a SHA-256 identity of the canonical root, while the root
itself is never stored. Rows contain only relative note ID, source SHA-256/size,
Synapse Doc identity, parse status and the validated `synapse.doc.links/v1`
packet. The authoritative Markdown body is not copied into the database.

A refresh uses `BEGIN IMMEDIATE` and a temporary current-ID set. Matching rows
are validated and hydrated; changed/new rows are reparsed and upserted; missing
rows are deleted; then one commit publishes the complete generation. Failure
rolls back the generation. The mode-`0600` database disables extension loading,
enables defensive/trusted-schema restrictions and rejects symlink or foreign
index objects. `--rebuild-index` removes only the generated identity database
and SQLite sidecars before recreating schema v1.

When the cache environment is absent, ordinary read commands retain a
memory-only path. The explicit `index` command requires persistence. A configured
but unsafe cache path fails rather than silently weakening privacy.

## Resolution and graph boundary

Resolution is deterministic and narrower than Obsidian. Exact case-sensitive
paths win. Markdown links resolve relative to their source note. Wikilinks then
use a unique basename or frontmatter alias. Ambiguous and missing references
remain first-class output. Sorted path-stem, basename-stem and alias tables make
resolution `O((notes + aliases) log n + references log n)`.

Graph projection is independently bounded from inventory. A global graph may
contain at most 4,096 notes. Larger vaults expose local graphs selected by a
unique note query and an undirected-neighbor depth of 0 through 8. Synapse Chart
owns scene geometry, layout and rendering; Knowledge does not duplicate it.

## GUI process boundary

`synapse-knowledge-gui` is a Qt 6 Widgets presentation client. It does not link a
private parser or editor ABI. Provider invocations use direct `QProcess` argument
arrays in a dedicated process session under deterministic `C.UTF-8`, with bounded
stdout/stderr, explicit timeouts, whole-group teardown and exact JSON object
validation. Widgets receive relative note IDs and
typed records; executable paths and mutation argv remain in the host session.

The additive `synapse.knowledge.notes/v1` contract supplies a bounded note list.
The GUI joins a validated relative ID to the selected vault only in host code;
Synapse Editor independently repeats descriptor-relative source safety checks.
Unknown fields, schema majors, absolute IDs, traversal components, duplicate
identities, mismatched source hashes or inconsistent aggregate counts fail
closed.

## Derived preview and graph boundary

A preview request snapshots only the raw bytes already accepted by Synapse
Editor, writes them mode `0600` below an owned mode-`0700` temporary directory and
invokes Synapse Doc with fixed direct argv. The GUI accepts only exact
`synapse.doc.presentation/v1`, requires `format=markdown`, verifies the packet's
source size and SHA-256 against that snapshot, and validates exact frontmatter,
block and inline-run shapes. Every range must be ordered, UTF-8-boundary aligned
and contained by its parent; every run's displayed text must equal its reported
source payload bytes. Ordered non-generated blocks must cover every
non-whitespace body byte, so a hash-matching provider cannot omit visible source.
Frontmatter is excluded from visual body blocks.

A small Qt adapter maps only the validated roles to native block and character
formats. It does not parse Markdown, consume raw HTML, activate source links,
turn targets into rich-text tooltips, execute scripts or load document resources.
The temporary source is removed after the provider completes; a newer edit
supersedes any stale preview result.

The graph action is available only for a saved, non-conflicted note. Knowledge
produces a depth-2 local `synapse.knowledge.graph/v1`; the host validates its
schema, vault identity, scope, depth and aggregate bounds before writing a
mode-`0600` temporary packet. Synapse Chart validates the complete graph, owns
layout and creates its private interactive artifact. The GUI reports success
only after an exact `synapse.chart.view/v1` receipt with `opened=true`. The input
packet is removed after success, rejection or timeout, and neither derived path
is disclosed in an application contract.

## Lossless edit projection

Qt owns shaping, IME, cursor behavior and accessibility through
`QPlainTextEdit`. The host retains the exact UTF-8 bytes returned by
`synapse.editor.document/v1`. A display projection hides an initial UTF-8 BOM and
maps CRLF or CR to one visible newline while retaining a raw byte boundary for
every valid UTF-16 cursor boundary. Internal surrogate boundaries are
non-addressable.

For each debounced text change, the host finds a bounded common prefix and
suffix, maps the changed display range back to raw byte offsets, and appends one
`replace` operation. Inserted newlines use the source's dominant LF/CRLF form.
The complete journal is sent to Synapse Editor for preview from the original
SHA-256. The GUI accepts only a self-consistent `synapse.editor.result/v1`
receipt whose bytes and SHA-256 it independently verifies. Undo and redo append
Editor `undo`/`redo` operations, so there is one history authority.

Save replays the same journal with Editor's explicit `--write` gate. A malformed
post-write receipt is treated as a source conflict because publication may have
succeeded. After a verified write, the GUI establishes the result as a new base,
clears pre-save history, refreshes the disposable index and reloads contracts.
A repeating bounded `synapse.editor.watch/v1` request blocks saving on external
identity/content changes until explicit reload.

## Localization boundary

All GUI strings use stable `qtTrId` identifiers. The resource bundle contains
the exact 64-locale pinned manifest and a loadable catalog per locale. `en_US` is
installed first as the per-message fallback; the selected locale catalog is
installed above it. Unknown or malformed requests select `en_US`. RTL locale
selection changes widget layout direction but never provider argv, JSON keys,
note IDs or paths.

This Alpha 4 branch has complete source text only for `en_US`; the other 63
catalogs are generated as explicitly unfinished fallback catalogs. Human
translation and visual review remain required before production completeness can
be claimed.

The integration boundary remains versioned process contracts, not a public C or
C++ ABI. Packaging and OS composition stay outside this repository.
