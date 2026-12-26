<!-- SPDX-License-Identifier: MIT -->
# ADR 0001: Read-Only CLI Vault Authority and Provider Delegation

- **Status:** Accepted
- **Date:** 2026-08-29
- **Context Commit:** `62b399d` (reaffirmed at `6bd8580`, `0.1.0-alpha.5`)

## Context

Synapse requires deterministic indexing, link resolution, backlinks, full-text
search, and graph extraction over local Markdown vaults. Combining Markdown
parsing, graph layout/rendering, and file mutation inside one monolithic binary
would duplicate logic already owned by sibling Synapse providers, enlarge the
attack surface over untrusted vault files, and weaken crash/conflict safety.

## Decision

`synapse-knowledge` is strictly a **read-only C17 CLI vault authority**:

1. **Zero vault writes:** `synapse-knowledge` never creates, modifies, or
   deletes files inside the vault. Authoritative Markdown mutations belong
   exclusively to `synapse-editor`.
2. **Delegated parsing (`synapse-doc`):** Markdown frontmatter, aliases, tags,
   and source-ranged link extraction are delegated to `synapse-doc links <path>
   --format json` via direct `posix_spawn`/`posix_spawnp` (no shell), isolated
   process groups (`POSIX_SPAWN_SETPGROUP`), a 5,000 ms timeout, and a 32 MiB
   stdout cap. Only exact-major `synapse.doc.links/v1` payloads whose
   `sourceSha256` and `sourceBytes` match the vault inventory are accepted.
3. **Delegated graph rendering (`synapse-chart`):** `synapse-knowledge` emits
   deterministic `synapse.knowledge.graph/v1` payloads and does not implement
   graph layout or graphical rendering; those belong to `synapse-chart`.
4. **Descriptor-relative traversal:** Vault traversal uses `openat` with
   `O_NOFOLLOW` and `AT_SYMLINK_NOFOLLOW`, rejecting symlinked roots and
   skipping symlinks and hidden control directories (`.git`, `.trash`,
   `.obsidian`).

## Consequences

- **Positive:** Single responsibility per provider; safe read-only execution
  over local TTY and SSH; no forked Markdown parser or chart renderer to keep in
  sync; strong isolation against hostile filenames and symlinks.
- **Negative / Trade-offs:** Cold full-vault indexing spawns `synapse-doc` once
  per uncached or modified note (mitigated by the incremental SQLite cache in
  [ADR 0003](0003-disposable-private-sqlite-parser-contract-cache.md)). Runtime
  operation requires a compatible `synapse-doc` binary emitting
  `synapse.doc.links/v1`.
