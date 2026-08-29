#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Deterministic differential checks for bounded literal full-text search."""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import random
import subprocess
import sys
import tempfile


def run(binary: str, vault: Path, query: str, limit: int, memory: bool = False) -> bytes:
    command = [binary, "search", str(vault), query, "--limit", str(limit),
               "--format", "json"]
    if memory:
        command.append("--no-search-index")
    return subprocess.check_output(command, env=os.environ, timeout=30)


def main() -> int:
    if len(sys.argv) != 2:
        raise SystemExit("usage: test_search_random.py BINARY")
    binary = sys.argv[1]
    randomizer = random.Random(0x5EA2C4)
    vocabulary = [
        "alpha", "architecture", "bounded", "cache", "contract", "delta",
        "editor", "graph", "hash", "knowledge", "markdown", "private",
        "search", "source", "synapse", "token", "vault", "zeta",
    ]
    with tempfile.TemporaryDirectory(prefix="synapse-search-random-") as temporary:
        vault = Path(temporary) / "vault"
        vault.mkdir(mode=0o700)
        words_by_id: dict[str, list[str]] = {}
        raw_by_id: dict[str, bytes] = {}
        for number in range(120):
            selected = randomizer.sample(vocabulary, 6)
            identifier = f"notes/Note-{number:03d}.md"
            path = vault / identifier
            path.parent.mkdir(mode=0o700, exist_ok=True)
            raw = (f"# Note {number:03d}\n\n" + " ".join(selected)
                   + ".\n").encode("utf-8")
            path.write_bytes(raw)
            words_by_id[identifier] = ["note", f"{number:03d}", *selected]
            raw_by_id[identifier] = raw

        for sequence in range(80):
            chosen = randomizer.sample(vocabulary, 1 + sequence % 3)
            terms = [word[: 1 + randomizer.randrange(max(1, len(word) - 1))]
                     for word in chosen]
            query = " ".join(terms)
            limit = 1 + randomizer.randrange(20)
            payload = run(binary, vault, query, limit)
            packet = json.loads(payload)
            expected = {
                identifier for identifier, words in words_by_id.items()
                if all(any(word.startswith(term) for word in words) for term in set(terms))
            }
            assert packet["schema"] == "synapse.knowledge.search/v1"
            assert packet["query"] == query
            assert packet["summary"]["matches"] == len(expected)
            assert packet["summary"]["returned"] == min(limit, len(expected))
            assert packet["summary"]["limit"] == limit
            assert len(packet["results"]) == min(limit, len(expected))
            observed: set[str] = set()
            for rank, result in enumerate(packet["results"], 1):
                identifier = result["id"]
                assert identifier in expected and identifier not in observed
                observed.add(identifier)
                assert result["rank"] == rank
                raw = raw_by_id[identifier]
                assert result["sourceBytes"] == len(raw)
                assert result["sourceSha256"] == hashlib.sha256(raw).hexdigest()
                snippet = result["snippet"]
                start, end = snippet["startByte"], snippet["endByte"]
                match_start = snippet["matchStartByte"]
                match_end = snippet["matchEndByte"]
                assert 0 <= start <= match_start < match_end <= end <= len(raw)
                assert end - start <= 320
                assert raw[start:end] == snippet["text"].encode("utf-8")
            if sequence % 10 == 0:
                assert run(binary, vault, query, limit, memory=True) == payload

    print("synapse.knowledge.search/v1 randomized differential: PASS (80 queries)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
