# Synapse Knowledge agent contract

- The authoritative implementation is a C17 read-only CLI built against released
  `libsynapse-core`; it must remain useful over SSH and without Wayland.
- Markdown parsing belongs to Synapse Doc. Invoke its exact-major JSON contract
  through bounded direct argv; never copy or silently fork its parser.
- Vault paths are user data. Never shell-evaluate them, echo absolute vault paths
  in machine contracts, follow symlinks, traverse outside the selected root, or
  execute `.obsidian` plugins, themes, snippets or configuration.
- Note identity is the normalized vault-relative UTF-8 path. Keep resolution
  rules deterministic and report missing or ambiguous targets explicitly.
- Indexes and graph artifacts are derived and disposable. Markdown files and
  attachments remain authoritative; read-only commands never mutate the vault.
  Persistent indexes must be private, schema-versioned, transactionally rebuilt,
  content-hash validated and free of absolute vault paths.
- Keep knowledge-domain notes, links, aliases, tags and resolution states typed.
  Chart presentation is delegated through a versioned graph contract; do not
  duplicate chart layout or renderer code.
- Bound directory depth, note count, aggregate bytes, links, tags, aliases,
  child output, subprocess duration, JSON depth and output size.
- CLI/TUI human presentation is deterministic `en_US` under every locale.
  JSON keys, enums, paths and hashes are locale-neutral.
- Pass strict GCC/Clang, ASan/UBSan, analyzer, hostile path/vault tests,
  reproducibility, hardening and `x86-64-baseline` gates before packaging.
- Packaging belongs only in `synapse-pkgbuilds/synapse-knowledge`; do not add a
  PKGBUILD here or compose the application into Synapse OS before acceptance.
