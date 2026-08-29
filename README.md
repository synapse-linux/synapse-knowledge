# Synapse Knowledge

Local-first C17 Markdown vault authority for Synapse. It inventories notes,
aliases, tags and source-ranged links; maintains a disposable incremental index;
resolves deterministic backlinks; and emits typed knowledge graphs without
changing the vault.

```bash
synapse-knowledge index ~/Notes --format json
synapse-knowledge inspect ~/Notes --format json
synapse-knowledge notes ~/Notes --format json
synapse-knowledge graph ~/Notes --scope Home --depth 2 --format json
synapse-knowledge backlinks ~/Notes Home --format json
```

Markdown parsing is delegated to `synapse-doc links` through bounded direct argv
and exact `synapse.doc.links/v1` JSON. Graph presentation remains delegated to
Synapse Chart. This provider does not copy either implementation, execute a
shell, load Obsidian plugins or interpret `.obsidian` content. `.obsidian`,
`.git` and `.trash` subtrees are skipped; symlinks are never followed.

Desktop editing and presentation belong to the independent
`synapse-knowledge-gui` project. Removing that client does not affect this CLI,
its SSH workflows or the vault. The repositories communicate only through
bounded exact-major process contracts and have no private shared ABI.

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
- `--rebuild-index` discards only the generated database and reparses all notes.
- `--no-index` performs a memory-only scan and writes no persistent data.
- Other commands fall back to memory-only operation only when no cache
  environment exists.

Removing the database loses no user data.

## Bounded safe profile

- Up to 32,768 Markdown notes, 65,536 references and 262,144 metadata values.
- Global graph output is capped at 4,096 notes; larger vaults use local
  `--scope NOTE --depth 0..8` projections.
- Up to 512 MiB aggregate Markdown, 64 directory levels, 32 MiB per parser
  contract and a 2 GiB derived database ceiling.
- Stable note identity is the case-sensitive normalized vault-relative path.
- Exact path resolution wins; basename and aliases must resolve uniquely.
- External URLs and attachments remain typed but are not note graph edges.
- Machine output contains no absolute vault path.
- Default indexing fails on invalid knowledge syntax. Explicit `--allow-invalid`
  retains a visible `status=invalid` node without inferred links.

## Building

The project has no Qt or Wayland dependency.

```bash
make CORE_ROOT=/tmp/staged-core clean all test \
  DOC_BINARY=/absolute/path/to/synapse-doc
```

Packaging, installation and Synapse OS composition remain separate acceptance
gates.
