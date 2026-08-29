# Synapse Knowledge

Read-only, local-first Markdown vault indexer for Synapse. The C17 authority
inventories notes, aliases, tags and source-ranged links; resolves deterministic
backlinks; and emits a typed knowledge graph without changing the vault.

```bash
synapse-knowledge index ~/Notes --format json
synapse-knowledge inspect ~/Notes --format json
synapse-knowledge graph ~/Notes --scope Home --depth 2 --format json
synapse-knowledge backlinks ~/Notes Home --format json
```

Markdown parsing is delegated to the installed `synapse-doc links` command
through bounded direct argv and exact `synapse.doc.links/v1` JSON. Synapse
Knowledge does not copy the parser, execute a shell, load Obsidian plugins or
interpret `.obsidian` content. `.obsidian`, `.git` and `.trash` subtrees are
skipped; symlinks are never followed.

## Disposable incremental index

Every command inventories and hashes the Markdown sources, then reuses parser
contracts only when the relative note ID, source size, SHA-256 and validated
Synapse Doc version identity all match. New and changed notes are reparsed;
deleted IDs are removed in the same SQLite transaction. Resolution uses bounded
sorted path, basename and alias indexes rather than scanning every note for every
link.

The private database defaults to:

```text
${XDG_CACHE_HOME:-$HOME/.cache}/synapse-knowledge/indexes/<vault-identity>.sqlite3
```

`SYNAPSE_KNOWLEDGE_CACHE_HOME` selects a different bounded absolute cache root.
The root and generated directories must be private, owned, real directories.
The database is mode `0600`, non-symlinked, schema-versioned and bound to a
one-way identity of the canonical vault root; it stores no absolute vault path.
It contains relative IDs, source hashes/sizes and validated parser contracts,
never the authoritative Markdown body.

- `index` requires persistent storage and reports refreshed/reused/removed notes.
- `--rebuild-index` atomically discards the generated database and reparses all
  notes. It is the recovery path for an unsupported or damaged index.
- `--no-index` performs a memory-only scan and writes no persistent data.
- Other commands use the index automatically and fall back to memory-only mode
  only when no cache environment is available.

Removing the database loses no user data. On the qualification vault, the first
26.8k-note build took about 38 seconds; an unchanged full refresh and a scoped
graph both completed in about 0.4 seconds.

## Bounded safe profile

- Up to 32,768 Markdown notes, 65,536 link references and 262,144 alias/tag values.
- Global graph output is capped at 4,096 notes. Larger vaults use a bounded local
  `--scope NOTE --depth 0..8` graph instead of creating an unusable artifact.
- Up to 512 MiB of aggregate Markdown source, 64 directory levels, 32 MiB per
  parser contract and a 2 GiB derived database ceiling.
- Stable note identity is the case-sensitive normalized vault-relative path.
- Exact path resolution has priority. Basename and frontmatter alias resolution
  must be unique; otherwise the target is reported as ambiguous.
- Standard Markdown paths resolve relative to their source note. A path that
  would escape the vault remains missing.
- External URLs and attachments are typed but excluded from note graph edges.
- Derived output never contains the absolute vault path.
- Human CLI output is deterministic `en_US`; JSON is locale-neutral.
- Default indexing fails closed on invalid Markdown sources. Explicit
  `--allow-invalid` retains those files as `status=invalid` nodes with no
  inferred links, so incompleteness remains visible rather than silent.

The graph is a data contract, not a renderer. Synapse Chart owns layout and
interactive presentation. Editing, GUI, full-text/semantic search, sync, plugins
and Obsidian-complete link resolution remain later phases.

For tests against uninstalled components:

```bash
make CORE_ROOT=/tmp/staged-core \
     DOC_BINARY=/absolute/path/to/synapse-doc clean all test
```
