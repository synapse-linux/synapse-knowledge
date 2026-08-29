# Changelog

## Unreleased — 0.1.0-alpha.1

- Add bounded recursive Markdown vault inventory without following symlinks.
- Consume `synapse.doc.links/v1` through timeout- and output-bounded direct argv.
- Add deterministic note, alias, tag, backlink and ambiguity resolution.
- Support 32,768-note inventories with global graphs capped at 4,096 notes and
  bounded local `--scope`/`--depth` projections for larger vaults.
- Add locale-neutral inspect, graph and backlinks JSON contracts.
- Keep absolute roots, control directories and executable Obsidian content out
  of derived artifacts.
- Add explicit `--allow-invalid` recovery that retains rejected files as hashed
  invalid nodes without inventing links or hiding incompleteness.
- Add a private, disposable SQLite parser-contract index with atomic incremental
  refresh, source-hash validation, stale-note removal and explicit rebuild.
- Add `synapse.knowledge.index/v1`, `index`, `--no-index` and `--rebuild-index`.
- Replace whole-vault candidate scans with deterministic sorted path, basename
  and alias resolver indexes.
