# Architecture

```text
Markdown vault
      │ physical bounded traversal, no links/control directories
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
      ├──────────────► inspect/backlinks
      ▼
synapse.knowledge.graph/v1 ─────► Synapse Chart
```

Markdown and attachments remain authoritative. Every index and graph is derived
and disposable. The scanner keeps absolute paths only in process memory for the
bounded parser invocation; contracts and the database expose or store relative
note IDs rather than the absolute vault root.

## Filesystem and parser boundary

Directory traversal uses descriptor-relative inspection with
`AT_SYMLINK_NOFOLLOW` and `O_NOFOLLOW`. Control directories are not entered.
Every Markdown source is hashed on every refresh, so reuse never depends only on
mtime. Synapse Doc runs as an unprivileged child through a direct argument
vector; stdout is nonblocking, capped and timeout-bound, while stderr is
discarded. Its bounded `--version` identity and every cached contract are
validated before reuse.

Unknown schema majors or malformed values fail the entire scan by default. With
explicit `--allow-invalid`, a rejected file remains a hashed typed
`status=invalid` note with no inferred metadata or links; the summary exposes the
invalid count. The recovery mode never presents the resulting graph as fully
parsed. A cached invalid note is rejected unless the same explicit option is
present.

## Persistent index boundary

The index is a private SQLite database below a private cache directory. Its file
name is derived from a SHA-256 identity of the canonical root, while the root
itself is never stored. The schema has an application ID and exact user version.
Rows contain only relative note ID, source SHA-256/size, Synapse Doc version
identity, parse status and the already validated `synapse.doc.links/v1` packet.
The authoritative Markdown body is not copied into the database.

A refresh uses `BEGIN IMMEDIATE` and a temporary current-ID set. Matching rows
are validated and hydrated; changed/new rows are reparsed and upserted; missing
rows are deleted; then one commit publishes the complete generation. Failure
rolls back the generation. Database length, SQL length, lock wait, parser output
and source totals remain bounded. The generated database is mode `0600`, uses no
extension loading, enables defensive/trusted-schema restrictions and rejects
symlink or foreign index objects. `--rebuild-index` removes only the generated
identity path and its SQLite sidecars before creating schema v1 again.

When the cache environment is absent, ordinary read commands retain a
memory-only path. The explicit `index` command requires persistence. A configured
but unsafe cache path fails rather than silently weakening privacy.

## Resolution and graph boundary

Resolution is deterministic and narrower than Obsidian. Exact case-sensitive
paths win. Markdown links resolve relative to their source note. Wikilinks then
use a unique basename or frontmatter alias. Ambiguous and missing references
remain first-class output. Sorted path-stem, basename-stem and alias tables make
resolution `O((notes + aliases) log n + references log n)` instead of scanning
the entire vault for every unresolved target. The application never rewrites
links.

Graph projection is independently bounded from vault inventory. A global graph
may contain at most 4,096 notes. Larger vaults remain inspectable and expose
local graphs selected by a unique note query and an undirected neighbor depth of
0 through 8. Scope expansion scans typed resolved references level by level and
fails rather than truncating when the renderer bound would be exceeded.

The first integration boundary remains a versioned process contract, not a
public C ABI. A future live editor may justify an in-process parser library after
the behavior is stable. Chart layout and rendering remain outside this project.
