# Architecture

```text
Markdown vault
      │ physical bounded traversal, no links/control directories
      ▼
relative note inventory
      │ direct argv, bounded output and timeout
      ▼
Synapse Doc: synapse.doc.links/v1
      │ exact-major validation
      ▼
typed notes + source-ranged references
      │ deterministic path/alias resolution
      ├──────────────► inspect/backlinks
      ▼
synapse.knowledge.graph/v1 ─────► Synapse Chart (future adapter)
```

Markdown and attachments remain authoritative. Every index and graph is derived
and disposable. The scanner keeps absolute paths only in process memory for the
bounded parser invocation; contracts expose relative note IDs and source hashes.

Directory traversal uses descriptor-relative inspection with
`AT_SYMLINK_NOFOLLOW` and `O_NOFOLLOW`. Control directories are not entered.
Synapse Doc runs as an unprivileged child through a direct argument vector;
stdout is nonblocking, capped and timeout-bound, while stderr is discarded.
Unknown schema majors or malformed values fail the entire scan by default.
With explicit `--allow-invalid`, a rejected file remains a hashed typed
`status=invalid` note with no inferred metadata or links; the summary exposes the
invalid count. This recovery mode never presents the resulting graph as fully
parsed.

Graph projection is independently bounded from vault inventory. A global graph
may contain at most 4,096 notes. Larger vaults remain inspectable and expose
local graphs selected by a unique note query and an undirected neighbor depth of
0 through 8. Scope expansion scans typed resolved references level by level and
fails rather than truncating when the renderer bound would be exceeded.

Resolution is deliberately deterministic and narrower than Obsidian. Exact
case-sensitive paths win. Markdown links resolve relative to their source note.
Wikilinks then use a unique basename or frontmatter alias. Ambiguous and missing
references remain first-class output. The application never rewrites links.

The first integration boundary is a versioned process contract, not a public C
ABI. A future live editor may justify an in-process parser library after the
behavior is stable. Chart layout and rendering remain outside this project.
