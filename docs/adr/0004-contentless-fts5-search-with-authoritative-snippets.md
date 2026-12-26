<!-- SPDX-License-Identifier: MIT -->
# ADR 0004: Contentless SQLite FTS5 Search with Hash-Validated Source Snippets

- **Status:** Accepted
- **Date:** 2026-08-29
- **Context Commit:** `2fa3702` (reaffirmed at `6bd8580`, `0.1.0-alpha.5`)

## Context

Users need fast full-text search across vaults up to 32,768 notes and 512 MiB of
Markdown, including Unicode diacritic folding, without duplicating cleartext
Markdown note bodies inside a cache database or exposing raw SQLite FTS5 query
syntax to injection and denial-of-service patterns.

## Decision

Implement full-text search using a **physically separate**, disposable,
contentless SQLite FTS5 database at
`${XDG_CACHE_HOME:-$HOME/.cache}/synapse-knowledge/search/<vault-sha256>.sqlite3`:

1. **Physical and lifecycle separation:** The search cache has its own directory
   (`search/`), distinct `PRAGMA application_id=0x534b5331`, `user_version=1`,
   and independent 2 GiB ceiling. Removing or rebuilding it
   (`--rebuild-search-index`) does not disturb the metadata parser-contract
   index.
2. **Contentless FTS5 with secure deletion:** The virtual table is created with
   `USING fts5(body,content='',contentless_delete=1,tokenize='unicode61
   remove_diacritics 2')`, `PRAGMA secure_delete=ON`, and FTS5
   `secure-delete=1`. Selecting `body` from `search` returns `NULL`; only token
   structures and document identity rows (`id`, `source_sha256`, `source_bytes`,
   `searchable`) are stored. Each refresh validates the exact 7 schema objects
   and runs `INSERT INTO search(search) VALUES('integrity-check')` before
   `COMMIT`.
3. **Bounded literal prefix query grammar:** User queries (at most 256 UTF-8
   bytes, no ASCII control bytes) are tokenized with the same `unicode61`
   tokenizer into at most 16 unique tokens (each <= 128 bytes) and rewritten as
   quoted literal prefix terms joined by `AND` (`"term"*`). Raw FTS operators
   (`OR`, `NEAR`, column filters) are treated as literal tokens, never executed.
4. **Authoritative source-ranged snippets:** Ranked matches (`ORDER BY
   bm25(search), d.id COLLATE BINARY LIMIT 1..100`) never read snippet text from
   SQLite. Each matched note is reopened descriptor-relatively with
   `O_NOFOLLOW`, revalidated against `st_dev`/`st_ino`/`st_size` and its
   inventory SHA-256, and sliced into a UTF-8-aligned snippet of at most 320
   bytes with exact `startByte`, `endByte`, `matchStartByte`, and
   `matchEndByte` offsets. Non-UTF-8 or NUL-bearing notes stay inventoried as
   explicitly `unsearchable`.

## Consequences

- **Positive:** No retrievable Markdown bodies are stored in the search cache;
  queries are injection-free and bounded; snippets are guaranteed byte-for-byte
  authentic against the current vault files; `--no-search-index` executes the
  exact same logic in `:memory:` with identical output.
- **Negative / Trade-offs:** Boolean `OR`, phrase proximity (`NEAR`), negation,
  and wildcard infix queries are intentionally unavailable in `v1`; snippet
  generation performs one bounded descriptor-relative file read per returned
  result (capped at 100 results).
