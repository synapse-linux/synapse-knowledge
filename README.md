<!-- SPDX-License-Identifier: MIT -->
# Synapse Knowledge

[![License: MIT](https://img.shields.io/badge/license-MIT-blue)](LICENSE)
[![Version](https://img.shields.io/badge/version-0.1.0--alpha.5-informational)](CHANGELOG.md)
[![Standard](https://img.shields.io/badge/C-C17-00599C)](Makefile)

Local-first, read-only C17 Markdown vault authority for Synapse. It inventories
notes, aliases, tags, and source-ranged links over local terminals or SSH;
maintains disposable mode-`0600` incremental SQLite metadata and contentless
full-text search caches; resolves deterministic backlinks; and emits bounded
knowledge graphs without modifying the vault.

## Features

- **Read-only local-first vault authority** — inspects `.md`, `.markdown`, and
  `.mdown` vaults over TTY or SSH with zero Qt or Wayland dependencies and no
  vault mutation.
- **Descriptor-relative safe traversal** — walks vaults using `openat` with
  `O_NOFOLLOW` and `AT_SYMLINK_NOFOLLOW`, rejects symlinked vault roots, skips
  symlinks and hidden control directories (`.git`, `.trash`, `.obsidian`), and
  never executes a shell.
- **Bounded provider delegation** — delegates Markdown parsing to `synapse-doc`
  (`synapse.doc.links/v1` via direct `argv` with a 5,000 ms timeout and 32 MiB
  output ceiling), graph layout/rendering to `synapse-chart`, and file writes to
  `synapse-editor`.
- **Disposable incremental metadata cache** — persists normalized parser
  contracts in mode-`0600` SQLite (`indexes/<vault-sha256>.sqlite3`) keyed by
  relative note ID, source size, SHA-256, and `synapse-doc --version` identity,
  storing no Markdown bodies or absolute vault paths.
- **Private contentless FTS5 full-text search** — maintains a physically
  separate mode-`0600` contentless SQLite FTS5 (`unicode61`) database
  (`search/<vault-sha256>.sqlite3`) supporting up to 16 literal prefix terms and
  rereading exact 320-byte snippets from hash-validated source files.
- **Bounded safe profile & explicit recovery** — caps inventories at 32,768
  notes / 512 MiB Markdown, caps graphs at 4,096 notes (with `--scope NOTE` and
  `--depth 0..8` for larger vaults), and fails closed on invalid syntax unless
  `--allow-invalid` is explicitly passed.
- **Independent desktop client boundary** — desktop editing and graphical
  presentation belong to the separate `synapse-knowledge-gui` repository, which
  communicates solely through exact-major `synapse.knowledge.*/v1` process
  contracts with no private shared ABI.

## Quick Start

### Prerequisites

- C17 compiler (`cc`), `make`, and `pkg-config`
- `synapse-core` (`libsynapse-core`), `json-c`, OpenSSL (`libcrypto`), and
  SQLite 3 with FTS5 `unicode61`
- `synapse-doc` on `PATH` (or configured via `SYNAPSE_KNOWLEDGE_DOC`)

### Build & Test

```bash
make clean all test DOC_BINARY="$(command -v synapse-doc)"
```

When building against a staged `synapse-core` prefix outside system `pkg-config`
paths, pass `CORE_ROOT=<staged-core-prefix>`.

### Basic Usage

```bash
synapse-knowledge inspect ~/Notes --format json
synapse-knowledge notes ~/Notes --format json
synapse-knowledge index ~/Notes --format json
synapse-knowledge search-index ~/Notes --format json
synapse-knowledge search ~/Notes 'architecture decision' --limit 20 --format json
synapse-knowledge graph ~/Notes --scope Home --depth 2 --format json
synapse-knowledge backlinks ~/Notes Home --format json
```

## Documentation

- **[User Manual](docs/usermanual/index.adoc)** — end-user guide covering vault
  inspection, notes, backlinks, global/scoped graphs, incremental indexing,
  private FTS5 search, cache privacy/cleanup, and troubleshooting.
- **[Architecture (arc42)](docs/arc42/arc42-template.adoc)** — system context,
  C4 diagrams, building blocks, runtime scenarios, deployment, ADRs, quality
  scenarios, risks, and Appendices (indexing `docs/architecture.md`,
  `docs/json-contracts.md`, `CHANGELOG.md`, and `AGENTS.md`).

## Contributing

Follow the repository engineering and safety contract in [AGENTS.md](AGENTS.md).
New work follows Git Flow (`feature/*` branches off `develop`). Packaging
remains separate in `synapse-pkgbuilds/synapse-knowledge`.

## License

First-party source code and documentation are licensed under the MIT License.
See [LICENSE](LICENSE).
