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
