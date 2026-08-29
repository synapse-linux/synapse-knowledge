# Architecture

```text
Markdown vault
      │ descriptor-relative traversal, no symlinks/control directories
      ▼
relative inventory + source SHA-256
      │                          ├──► metadata SQLite index
      │                          │    parser contracts, no bodies
      │                          └──► contentless FTS5 search index
      │                               tokens + relative hash identity
      ▼
Synapse Doc: links/v1
      │ exact-major validation
      ▼
typed notes + source-ranged references
      │ bounded path/basename/alias resolution
      ├────────────► inspect / notes / backlinks
      ├────────────► search ──► authoritative source-ranged snippets
      ▼
synapse.knowledge.graph/v1 ─────► Synapse Chart
```

Markdown and attachments remain authoritative. Every index and graph is derived
and disposable. Absolute paths exist only in bounded process memory for source
access and child invocation; contracts and databases contain relative note IDs.

## Filesystem and parser boundary

Traversal uses descriptor-relative inspection with `AT_SYMLINK_NOFOLLOW` and
`O_NOFOLLOW`. Control directories are not entered. Every Markdown source is
hashed on every refresh, so reuse never depends on mtime. Synapse Doc runs as an
unprivileged child through a direct argument vector with bounded output and time.
Its version identity and every cached exact-major contract are validated.

Unknown schema majors or malformed values fail by default. Explicit
`--allow-invalid` retains a hashed `status=invalid` note with no invented
metadata or links. The same explicit recovery flag is required for cached invalid
notes.

## Persistent index boundary

The private mode-`0600` SQLite database lives below owned mode-private cache
directories. Its filename is a SHA-256 identity of the canonical root; the root
itself is never stored. Rows contain relative note ID, source SHA-256/size,
Synapse Doc identity, parse status and the normalized links contract. Markdown
bodies are not copied into the database.

A refresh uses one `BEGIN IMMEDIATE` generation: matching rows are revalidated,
changed/new rows are reparsed, missing rows are removed, and one commit publishes
the result. Failure rolls back. Damaged, foreign or unsupported schemas fail
closed and require explicit `--rebuild-index`.

## Full-text search boundary

Search has a separate application ID, schema and database path from the metadata
index. Its FTS5 table is contentless, so Markdown bodies cannot be selected from
the database. Rows retain only relative note identity, source size/hash and a
searchable flag; FTS shadow tables retain private token structures.

Refresh is one `BEGIN IMMEDIATE` generation over the current hashed inventory.
Unchanged matching rows are reused, changed/new UTF-8 sources are reread and
tokenized, non-UTF-8/NUL sources are marked unsearchable, and stale rows/tokens
are deleted before commit. The database enables SQLite and FTS secure deletion,
rejects foreign schema objects and remains independently rebuildable.

The query language is not raw FTS syntax. The same `unicode61` tokenizer
normalizes a bounded UTF-8 string into at most 16 unique literal prefix terms
combined with AND. Results are limited and deterministically tie-broken by
relative ID. Before output, each result source is reopened descriptor-relatively,
its size and SHA-256 are revalidated, and the tokenizer locates an exact bounded
snippet and match range in those current authoritative bytes. Cached source text
is never used as a snippet.

## Resolution and graph boundary

Exact case-sensitive paths win. Markdown links resolve relative to their source;
wikilinks may then use a unique basename or frontmatter alias. Missing and
ambiguous targets remain typed output. Sorted indexes keep resolution bounded.
Global graphs are capped at 4,096 notes; larger vaults use a unique local scope
and undirected-neighbor depth from zero through eight. Synapse Chart owns layout
and rendering.

## Desktop boundary

The optional Qt desktop client is an independent repository named
`synapse-knowledge-gui`. It consumes this provider and the Doc, Editor and Chart
providers through exact-major direct-argv contracts. This C17 repository contains
no GUI source, Qt build mode, desktop metadata or localization catalogs and must
remain independently useful through CLI and SSH.
