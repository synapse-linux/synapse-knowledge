# Synapse Knowledge

Read-only, local-first Markdown vault indexer for Synapse. The C17 authority
inventories notes, aliases, tags and source-ranged links; resolves deterministic
backlinks; and emits a typed knowledge graph without changing the vault.

```bash
synapse-knowledge inspect ~/Notes --format json
synapse-knowledge graph ~/Notes --format json
synapse-knowledge graph ~/Notes --scope Home --depth 2 --format json
synapse-knowledge backlinks ~/Notes Home --format json
```

Markdown parsing is delegated to the installed `synapse-doc links` command
through bounded direct argv and exact `synapse.doc.links/v1` JSON. Synapse
Knowledge does not copy the parser, execute a shell, load Obsidian plugins or
interpret `.obsidian` content. `.obsidian`, `.git` and `.trash` subtrees are
skipped; symlinks are never followed.

## Alpha 1 safe profile

- Up to 32,768 Markdown notes, 65,536 link references and 262,144 alias/tag values.
- Global graph output is capped at 4,096 notes. Larger vaults use a bounded local
  `--scope NOTE --depth 0..8` graph instead of creating an unusable artifact.
- Up to 512 MiB of aggregate Markdown source and 64 directory levels.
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
interactive presentation. This alpha intentionally reparses files for each
command; a 26.8k-note real vault took about 72 seconds on the qualification
host, so an incremental persistent index is the next performance boundary.
Editing, GUI, semantic search, sync, plugins and Obsidian-complete link
resolution remain later phases.

For tests against an uninstalled parser:

```bash
make CORE_ROOT=/tmp/staged-core \
     DOC_BINARY=/absolute/path/to/synapse-doc clean all test
```
