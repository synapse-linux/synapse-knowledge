# Synapse Knowledge agent contract

- The authoritative vault/index implementation is a C17 read-only CLI built
  against released `libsynapse-core`; it must remain useful over SSH and without
  Wayland. The optional Qt 6 GUI is an unprivileged presentation client.
- Markdown parsing belongs to Synapse Doc. Invoke its exact-major JSON contract
  through bounded direct argv; never copy or silently fork its parser.
- Vault paths are user data. Never shell-evaluate them, echo absolute vault paths
  in machine contracts, follow symlinks, traverse outside the selected root, or
  execute `.obsidian` plugins, themes, snippets or configuration.
- Note identity is the normalized vault-relative UTF-8 path. Keep resolution
  rules deterministic and report missing or ambiguous targets explicitly.
- Indexes and graph artifacts are derived and disposable. Markdown files and
  attachments remain authoritative; CLI commands never mutate the vault. The GUI
  may request an explicit write only through an exact-major Synapse Editor plan.
  Persistent indexes must be private, schema-versioned, transactionally rebuilt,
  content-hash validated and free of absolute vault paths.
- Keep knowledge-domain notes, links, aliases, tags and resolution states typed.
  Chart presentation is delegated through a versioned graph contract; do not
  duplicate chart layout or renderer code. Native document preview consumes only
  exact Synapse Doc presentation blocks and source-ranged inline runs for
  Editor-approved bytes; never parse Markdown or
  execute raw HTML in the GUI.
- Bound directory depth, note count, aggregate bytes, links, tags, aliases,
  Doc preview blocks, graph scope/depth, child output, subprocess duration, JSON
  depth and output size. Temporary derived inputs must be private and removed.
- CLI/TUI human presentation is deterministic `en_US` under every locale.
  JSON keys, enums, paths and hashes are locale-neutral. GUI text uses stable
  translation IDs, all 64 pinned catalogs, `en_US` fallback and non-executable
  translated values; unfinished catalogs must be reported honestly.
- QML/widgets never construct paths, executable names or provider argv. Use
  bounded direct `QProcess` arrays, exact schema fields and opaque relative note
  identities; unknown contracts and malformed post-write receipts fail closed.
- Pass strict GCC/Clang, ASan/UBSan, analyzer, hostile path/vault tests,
  offscreen GUI, localization, reproducibility, hardening and
  `x86-64-baseline` gates before packaging.
- Packaging belongs only in `synapse-pkgbuilds/synapse-knowledge`; do not add a
  PKGBUILD here or compose the application into Synapse OS before acceptance.
