# Changelog

## Unreleased — 0.1.0-alpha.5

- Re-license the first-party CLI, index and search implementation under the MIT License.
- Remove the optional Qt build, GUI sources, desktop metadata and localization
  catalogs from this provider repository.
- Establish `synapse-knowledge-gui` as the independent unprivileged desktop
  client while preserving exact process-contract interoperability.
- Keep this repository C17-only and usable through CLI/SSH without Qt or
  Wayland.
- Add the physically separate, private and disposable contentless FTS5 search
  index with atomic source-hash-based new/change/delete refresh.
- Add `search-index`, `search`, `--no-search-index`,
  `--rebuild-search-index`, `synapse.knowledge.search-index/v1` and
  `synapse.knowledge.search/v1`.
- Tokenize queries as bounded literal Unicode prefix terms rather than exposing
  FTS syntax, and reread every result snippet from hash-validated authoritative
  Markdown bytes.

## 0.1.0-alpha.4

- Replace normalized AST preview consumption with exact
  `synapse.doc.presentation/v1` for Editor-approved Markdown bytes.
- Hide leading frontmatter from visual body blocks and render source-ranged
  emphasis, strong text, inline code, links, wikilinks, embeds, images and tags
  through native Qt text formats.
- Validate every block/run key, UTF-8 boundary, source payload, ordering,
  non-whitespace body coverage, aggregate bound and external-target flag before
  presentation.
- Keep document-provided targets non-activating and out of rich-text tooltips;
  the GUI still consumes no HTML or remote resource.

## 0.1.0-alpha.3

- Add an embedded, non-HTML-executing Qt preview over exact-major
  `synapse.doc.ast/v1` generated from the current Editor-approved raw bytes.
- Add bounded local graph launch through `synapse.knowledge.graph/v1` and the
  exact `synapse.chart.view/v1` receipt without copying Chart layout or rendering.
- Keep preview and graph artifacts private, temporary and derived; neither path
  is exposed through a machine contract or written into the vault.
- Fail closed on stale source hashes, incompatible Doc/Chart contracts,
  oversized derived packets and unsuccessful external graph launch receipts.

## 0.1.0-alpha.2

- Add the deterministic `synapse.knowledge.notes/v1` inventory contract for
  bounded presentation clients.
- Add an optional Qt 6 Widgets application over exact Knowledge and Editor
  process contracts while retaining the CLI-only build.
- Add native note filtering, source editing, backlinks, Editor-owned undo/redo,
  external conflict watching and explicit conflict-safe atomic save.
- Preserve BOM, CRLF and unknown Markdown outside exact edited ranges through a
  UTF-16-display-to-UTF-8-source boundary map.
- Add the pinned 64-locale GUI manifest, stable translation IDs, `en_US`
  fallback, RTL layout and explicitly unfinished non-English catalogs.
- Fail closed on unknown schemas, malformed post-write receipts, traversal IDs,
  stale source identity and unsafe provider output.

## 0.1.0-alpha.1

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
