<!-- SPDX-License-Identifier: MIT -->
# ADR 0002: Extraction of Qt 6 Desktop Client into `synapse-knowledge-gui`

- **Status:** Accepted
- **Date:** 2026-08-29
- **Context Commit:** `a26d553` (reaffirmed at `6bd8580`, `0.1.0-alpha.5`)

## Context

Early alpha releases (`0.1.0-alpha.2` through `0.1.0-alpha.4`) bundled an
optional Qt 6 Widgets desktop client, desktop metadata, and 64-locale GUI
catalogs inside the `synapse-knowledge` provider repository. Bundling the GUI
with the authoritative C17 CLI coupled build dependencies, release cadence,
localization obligations, and graphical plugin evolution to a headless
infrastructure tool intended to run cleanly over SSH.

## Decision

Remove the optional Qt build target, GUI source files, desktop metadata, and GUI
localization catalogs from `synapse-knowledge`, and establish
`synapse-knowledge-gui` as an independent unprivileged desktop repository:

1. **`synapse-knowledge` stays C17-only:** No Qt, Wayland, or graphical toolkit
   dependencies exist in this repository (`Makefile` builds only
   `build/synapse-knowledge`).
2. **Process-contract boundary only:** `synapse-knowledge-gui` consumes
   `synapse-knowledge` (alongside `synapse-doc`, `synapse-editor`, and
   `synapse-chart`) strictly through bounded direct-`argv` execution and
   exact-major JSON contracts (`synapse.knowledge.*/v1`). There is no private
   shared C/C++ ABI between the repositories.
3. **Deterministic CLI localization:** `synapse-knowledge` retains deterministic
   `en_US` human text output and locale-neutral JSON output regardless of host
   locale, while 64-locale GUI presentation stays confined to
   `synapse-knowledge-gui`.

## Consequences

- **Positive:** Headless/SSH installations and minimal server environments can
  build and deploy `synapse-knowledge` without pulling Qt or Wayland; removing
  the GUI does not affect CLI workflows or vault data; GUI presentation can
  adopt Synapse's graphical plugin standard independently.
- **Negative / Trade-offs:** Cross-repository contract changes must preserve
  exact-major JSON compatibility (`synapse.knowledge.*/v1`) and be coordinated
  explicitly across both repositories.
