// SPDX-License-Identifier: MIT
workspace "Synapse Knowledge" "Local-first C17 read-only Markdown vault authority, incremental SQLite index, contentless FTS5 search, and bounded knowledge graph provider." {

    model {
        operator = person "Operator / Developer" "Runs synapse-knowledge over local TTY, SSH, or shell automation to inspect vaults, refresh caches, search notes, and emit graphs."
        gui = softwareSystem "synapse-knowledge-gui" "Independent unprivileged Qt 6 desktop client communicating strictly via exact-major direct-argv JSON contracts." "External"
        doc = softwareSystem "Synapse Doc" "Authoritative Markdown parser invoked via direct argv (synapse-doc links / --version), emitting synapse.doc.links/v1." "External"
        chart = softwareSystem "Synapse Chart" "External graph layout and rendering provider consuming synapse.knowledge.graph/v1." "External"
        editor = softwareSystem "Synapse Editor" "Authoritative file mutation provider responsible for all vault edits (Synapse Knowledge is strictly read-only)." "External"
        vaultStore = softwareSystem "Markdown Vault (Read-Only)" "Authoritative local directory of .md/.markdown/.mdown notes and attachments accessed descriptor-relatively with O_NOFOLLOW." "External"
        cacheStore = softwareSystem "Private SQLite Cache Storage" "Mode-0700 cache directories holding disposable mode-0600 metadata (indexes/*.sqlite3) and contentless FTS5 (search/*.sqlite3) databases." "External"

        knowledge = softwareSystem "Synapse Knowledge" "Single hardened C17 CLI executable (synapse-knowledge) providing bounded vault inventory, link resolution, backlinks, graphs, and private search." {
            cli = container "CLI Dispatcher (src/main.c)" "Parses 7 subcommands, enforces option/bound matrices, and formats deterministic en_US text or JSON output." "C17"
            vault = container "Vault Inventory & Validation (src/vault.c)" "Descriptor-relative traversal (O_NOFOLLOW/AT_SYMLINK_NOFOLLOW), SHA-256 hashing, and strict synapse.doc.links/v1 validation." "C17, libsynapse-core, OpenSSL, json-c"
            process = container "Subprocess Runner (src/process.c)" "Direct posix_spawn/posix_spawnp child invocation in isolated process groups with 5,000 ms timeout and 32 MiB output cap." "C17, POSIX spawn"
            index = container "Incremental Metadata Cache (src/index.c)" "Private mode-0600 SQLite WAL cache (App ID 0x534b4e31) storing normalized parser contracts with zero note bodies." "C17, SQLite 3, OpenSSL"
            search = container "Contentless FTS5 Search (src/search.c)" "Separate mode-0600 contentless FTS5 unicode61 database (App ID 0x534b5331), literal prefix query compiler, and hash-validated 320-byte snippet reader." "C17, SQLite 3 FTS5, OpenSSL"
            resolve = container "Deterministic Resolver (src/resolve.c)" "Sorted path, basename, and alias lookup indexes resolving wikilinks, embeds, Markdown links, attachments, and note queries." "C17"
            output = container "Contract Serializer (src/output.c)" "Emits bounded (<= 64 MiB) locale-neutral synapse.knowledge.*/v1 JSON payloads and global/BFS-scoped graphs without absolute paths." "C17, json-c"
        }

        operator -> cli "Invokes subcommands over TTY / SSH" "CLI argv (text | JSON)"
        gui -> cli "Spawns read-only vault/search/graph queries" "Direct argv + JSON (v1)"
        gui -> editor "Delegates authoritative vault writes" "Direct argv + JSON"
        cli -> vault "Loads hashed inventory and validated link contracts" "In-process C17"
        cli -> search "Executes search-index and search" "In-process C17"
        cli -> resolve "Resolves --scope and backlinks note queries" "In-process C17"
        cli -> output "Serializes JSON contracts" "In-process C17"
        vault -> index "Reuses or refreshes cached parser contracts" "In-process C17"
        vault -> process "Spawns synapse-doc links and --version" "In-process C17"
        vault -> resolve "Resolves all vault references" "In-process C17"
        vault -> vaultStore "Traverses directories and hashes Markdown sources" "POSIX openat(O_NOFOLLOW)"
        search -> vault "Reopens matched sources with hash/stat validation" "In-process C17"
        process -> doc "Invokes synapse-doc links / --version" "Direct argv + stdout pipe"
        index -> cacheStore "Reads/writes indexes/<vault-sha256>.sqlite3" "SQLite WAL (0600)"
        search -> cacheStore "Reads/writes search/<vault-sha256>.sqlite3" "SQLite FTS5 WAL (0600)"
        output -> chart "Emits synapse.knowledge.graph/v1 payloads" "JSON stdout / contract"
    }

    views {
        systemContext knowledge "SystemContext" "Business and technical context for Synapse Knowledge." {
            include *
            autoLayout
        }

        container knowledge "Containers" "Level 1 building blocks of Synapse Knowledge." {
            include *
            autoLayout
        }

        styles {
            element "Person" {
                shape Person
                background "#0f4c81"
                color "#ffffff"
            }
            element "Software System" {
                background "#1f6fb2"
                color "#ffffff"
            }
            element "External" {
                background "#64748b"
                color "#ffffff"
            }
            element "Container" {
                background "#2b7ec4"
                color "#ffffff"
            }
        }
    }
}
