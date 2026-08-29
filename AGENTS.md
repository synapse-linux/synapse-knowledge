# Synapse Knowledge agent contract

- This repository is the authoritative C17 read-only vault, index, search and
  graph CLI. It must remain useful over SSH and build without Qt or Wayland.
  Desktop presentation belongs to the separate `synapse-knowledge-gui` project.
- Markdown parsing belongs to Synapse Doc. Invoke its exact-major JSON contract
  through bounded direct argv; never copy or silently fork its parser.
- Vault paths are user data. Never shell-evaluate them, expose absolute vault
  paths in machine contracts, follow symlinks, traverse outside the selected
  root, or execute `.obsidian` content.
- Note identity is the normalized vault-relative UTF-8 path. Keep resolution
  deterministic and report missing or ambiguous targets explicitly.
- Indexes, contentless search tokens and graph artifacts are derived and disposable.
  Markdown files and attachments remain authoritative; this CLI never mutates a
  vault. Persistent caches must be private, schema-versioned, transactionally
  refreshed, content-hash validated and free of absolute vault paths.
- Keep metadata and full-text caches physically and logically separate. The
  metadata database stores normalized parser contracts but no Markdown bodies.
  The search cache stores only contentless FTS tokens plus relative identity,
  size and hash; snippets are reread from the authoritative source.
- Keep notes, links, aliases, tags, resolution and search states typed. Chart
  presentation remains delegated through its versioned graph contract; do not
  duplicate Chart layout or rendering.
- Bound directory depth, note count, aggregate bytes, references, metadata,
  search terms/results/snippets, graph scope/depth, child output, subprocess
  duration, JSON depth, database size and output size.
- CLI human presentation is deterministic `en_US` under every locale. JSON keys,
  enums, relative paths and hashes are locale-neutral.
- Pass strict GCC/Clang C17, ASan/UBSan, analyzer, hostile path/cache/query tests,
  reproducibility, hardening and x86-64-baseline gates before packaging.
- Packaging belongs only in `synapse-pkgbuilds/synapse-knowledge`; do not add a
  PKGBUILD or compose this provider into Synapse OS before acceptance.
- Generated code, comments, documentation, reports and user-facing artifacts are
  written in English.
