<!-- SPDX-License-Identifier: MIT -->
# ADR 0003: Disposable Mode-`0600` SQLite Incremental Parser-Contract Cache

- **Status:** Accepted
- **Date:** 2026-08-29
- **Context Commit:** `b58dd3a` (reaffirmed at `6bd8580`, `0.1.0-alpha.5`)

## Context

Parsing every Markdown note by spawning `synapse-doc` on every `inspect`,
`notes`, `graph`, or `backlinks` invocation scales poorly on vaults approaching
the 32,768-note bound. However, caching derived parse results introduces risks
of stale metadata (if keyed only by `mtime`), private path or content leakage,
partial writes on crash, and silent acceptance of corrupted or tampered cache
files.

## Decision

Introduce a private, disposable, schema-versioned SQLite parser-contract cache
at `${XDG_CACHE_HOME:-$HOME/.cache}/synapse-knowledge/indexes/<vault-sha256>.sqlite3`
(overridable via `SYNAPSE_KNOWLEDGE_CACHE_HOME`):

1. **Content-hash & parser-identity reuse:** Every invocation still inventories
   and SHA-256 hashes all Markdown files. A cached row is reused only when the
   relative note `id`, `source_bytes`, `source_sha256`, and validated
   `synapse-doc --version` identity (`doc_identity`) all match.
2. **No note bodies or absolute roots:** The database filename and
   `metadata.vaultIdentity` store only the SHA-256 digest of the canonical vault
   root. The `notes` table stores normalized `synapse.doc.links/v1` JSON
   contracts (or `NULL` for explicitly persisted `status=0` invalid notes) and
   never stores Markdown body text.
3. **Private hardened storage & atomic generations:** Cache directories must be
   owned, real, mode-`0700` directories; the database file must be owned,
   non-symlinked (`SQLITE_OPEN_NOFOLLOW`), single-link (`st_nlink == 1`), mode
   `0600`, and bounded to 2 GiB (`PRAGMA max_page_count`). Refreshes run in a
   single `BEGIN IMMEDIATE` WAL transaction with `PRAGMA trusted_schema=OFF`,
   `SQLITE_DBCONFIG_DEFENSIVE=1`, `PRAGMA application_id=0x534b4e31`,
   `PRAGMA user_version=1`, and an exact 2-table schema check (`metadata`,
   `notes`).
4. **Explicit disposability & fail-closed recovery:** Deleting the database
   loses zero user data. Corrupt, foreign, or undeclared schemas fail closed and
   require explicit `--rebuild-index`. `--no-index` bypasses persistence
   completely and produces byte-identical `inspect`, `notes`, and `graph`
   output.

## Consequences

- **Positive:** Warm invocations reuse unchanged parser contracts with zero
  `synapse-doc` link subprocess calls while preserving deterministic,
  content-addressed correctness and crash atomicity.
- **Negative / Trade-offs:** Every command still hashes source Markdown bytes
  (trading modest sequential read I/O for immunity against `mtime` skew), and
  schema/tamper errors require an explicit `--rebuild-index` rather than silent
  self-healing.
