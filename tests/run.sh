#!/usr/bin/env bash
set -euo pipefail

binary=${1:?synapse-knowledge binary required}
doc_binary=${2:?synapse-doc binary required}
project=$(cd "$(dirname "$0")/.." && pwd)
fixtures=$(cd "$(dirname "$0")/fixtures" && pwd)
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export SYNAPSE_KNOWLEDGE_DOC=$doc_binary
export SYNAPSE_KNOWLEDGE_CACHE_HOME=$root/cache
mkdir -m 0700 "$SYNAPSE_KNOWLEDGE_CACHE_HOME"

[[ $($binary --version) == 'synapse-knowledge 0.1.0-alpha.5' ]]
$binary --help | grep -Fq 'Read-only bounded Markdown vault inventory'

$binary inspect "$fixtures/vault" --format json >"$root/inspect.json"
$binary notes "$fixtures/vault" --format json >"$root/notes.json"
$binary graph "$fixtures/vault" --format json >"$root/graph-a.json"
$binary graph "$fixtures/vault" --format json >"$root/graph-b.json"
$binary graph "$fixtures/vault" --scope Home --depth 1 --format json >"$root/graph-home.json"
$binary graph "$fixtures/vault" --scope Home --depth 0 --format json >"$root/graph-home-zero.json"
cmp "$root/graph-a.json" "$root/graph-b.json"
$binary backlinks "$fixtures/vault" Home --format json >"$root/backlinks-home.json"
$binary backlinks "$fixtures/vault" System --format json >"$root/backlinks-system.json"
$binary inspect "$fixtures/vault" >"$root/inspect.txt"
$binary notes "$fixtures/vault" >"$root/notes.txt"
$binary graph "$fixtures/vault" >"$root/graph.txt"
$binary backlinks "$fixtures/vault" Home >"$root/backlinks.txt"
grep -Fxq 'Knowledge vault: 5 notes, 9 references, 1 missing, 1 ambiguous, 0 invalid' "$root/inspect.txt"
grep -Fxq 'Knowledge notes: 5 notes, 644 bytes, 0 invalid' "$root/notes.txt"
grep -Eq '^Knowledge graph: [0-9]+ bytes, scope global, depth 0$' "$root/graph.txt"
grep -Fxq 'Backlinks for Home.md: 2' "$root/backlinks.txt"

python - "$fixtures/vault" "$root/inspect.json" "$root/notes.json" "$root/graph-a.json" \
         "$root/graph-home.json" "$root/graph-home-zero.json" \
         "$root/backlinks-home.json" "$root/backlinks-system.json" <<'PY'
import json,os,sys
vault,inspect_path,notes_path,graph_path,scoped_path,zero_path,home_path,system_path=sys.argv[1:]
inspect=json.load(open(inspect_path))
assert set(inspect)=={'schema','vaultSha256','summary'}
assert inspect['schema']=='synapse.knowledge.inspect/v1'
assert len(inspect['vaultSha256'])==64
assert inspect['summary']=={
 'notes':5,'sourceBytes':644,'references':9,'resolved':5,'self':0,
 'missing':1,'ambiguous':1,'external':1,'attachments':1,
 'metadataValues':5,'invalidNotes':0,'skippedSymlinks':0,'skippedControlDirectories':1}
notes=json.load(open(notes_path))
assert set(notes)=={'schema','vaultSha256','summary','notes'}
assert notes['schema']=='synapse.knowledge.notes/v1'
assert notes['vaultSha256']==inspect['vaultSha256']
assert notes['summary']=={'notes':5,'sourceBytes':644,'invalidNotes':0}
assert [n['id'] for n in notes['notes']]==[
 'Architecture.md','Home.md','docs/Guide.md','folder/Shared.md','other/Shared.md']
assert all(set(n)=={'id','title','sourceSha256','sourceBytes','status','aliases','tags'}
           for n in notes['notes'])
graph=json.load(open(graph_path))
assert set(graph)=={'schema','vaultSha256','scope','depth','summary','nodes','edges','unresolved'}
assert graph['schema']=='synapse.knowledge.graph/v1'
assert graph['vaultSha256']==inspect['vaultSha256']
assert graph['scope']=='' and graph['depth']==0
assert graph['summary']=={'nodes':5,'edges':4,'edgeOccurrences':5,'unresolved':2}
assert [n['id'] for n in graph['nodes']]==[
 'Architecture.md','Home.md','docs/Guide.md','folder/Shared.md','other/Shared.md']
assert all(set(n)=={'id','title','sourceSha256','sourceBytes','status','aliases','tags'} for n in graph['nodes'])
assert all(n['status']=='parsed' for n in graph['nodes'])
architecture=graph['nodes'][0]; home=graph['nodes'][1]
assert architecture['aliases']==['System'] and architecture['tags']==['architecture']
assert home['title']=='Knowledge Home' and home['aliases']==['Start']
assert home['tags']==['home','synapse']
assert graph['edges']==[
 {'source':'Architecture.md','destination':'Home.md','count':1},
 {'source':'Home.md','destination':'Architecture.md','count':2},
 {'source':'Home.md','destination':'docs/Guide.md','count':1},
 {'source':'docs/Guide.md','destination':'Home.md','count':1}]
assert [(x['target'],x['status']) for x in graph['unresolved']]==[
 ('Shared','ambiguous'),('Missing','missing')]
assert graph['unresolved'][0]['candidates']==['folder/Shared.md','other/Shared.md']
serialized=open(graph_path,encoding='utf-8').read()
assert os.path.realpath(vault) not in serialized
assert '.obsidian' not in serialized and 'Hidden.md' not in serialized
scoped=json.load(open(scoped_path)); zero=json.load(open(zero_path))
assert scoped['scope']=='Home.md' and scoped['depth']==1
assert scoped['summary']=={'nodes':3,'edges':4,'edgeOccurrences':5,'unresolved':2}
assert [x['id'] for x in scoped['nodes']]==['Architecture.md','Home.md','docs/Guide.md']
assert zero['scope']=='Home.md' and zero['depth']==0
assert zero['summary']=={'nodes':1,'edges':0,'edgeOccurrences':0,'unresolved':2}
home_links=json.load(open(home_path))
assert home_links['schema']=='synapse.knowledge.backlinks/v1'
assert home_links['note']=='Home.md' and home_links['count']==2
assert [x['source'] for x in home_links['backlinks']]==['Architecture.md','docs/Guide.md']
system_links=json.load(open(system_path))
assert system_links['note']=='Architecture.md' and system_links['count']==2
assert all(x['source']=='Home.md' for x in system_links['backlinks'])
PY

LC_ALL=C.UTF-8 $binary inspect "$fixtures/vault" --format json >"$root/locale-c.json"
LC_ALL=it_IT.UTF-8 $binary inspect "$fixtures/vault" --format json >"$root/locale-it.json"
cmp "$root/locale-c.json" "$root/locale-it.json"
LC_ALL=C.UTF-8 $binary notes "$fixtures/vault" --format json >"$root/notes-locale-c.json"
LC_ALL=ar_EG.UTF-8 $binary notes "$fixtures/vault" --format json >"$root/notes-locale-ar.json"
cmp "$root/notes-locale-c.json" "$root/notes-locale-ar.json"

# A root symlink is rejected; symlinked notes are skipped and never followed.
cp -a "$fixtures/vault" "$root/vault"
ln -s /etc/passwd "$root/vault/leak.md"
$binary inspect "$root/vault" --format json | python -c '
import json,sys
j=json.load(sys.stdin)
assert j["summary"]["notes"]==5 and j["summary"]["skippedSymlinks"]==1
'
ln -s "$root/vault" "$root/vault-link"
if $binary inspect "$root/vault-link" >/dev/null 2>&1; then
  echo 'accepted symlink vault root' >&2; exit 1
fi

# Shell-looking names remain plain direct-argv operands.
printf '# Hostile name\n' >"$root/vault/note;touch PWNED.md"
$binary inspect "$root/vault" --format json | python -c '
import json,sys
j=json.load(sys.stdin); assert j["summary"]["notes"]==6
'
[[ ! -e PWNED && ! -e "$root/PWNED" && ! -e "$root/vault/PWNED" ]]

# Ambiguous and absent interactive queries fail closed.
if $binary graph "$fixtures/vault" --scope Shared --depth 1 >/dev/null 2>&1; then
  echo 'accepted ambiguous graph scope' >&2; exit 1
fi
if $binary graph "$fixtures/vault" --scope Home --depth 9 >/dev/null 2>&1; then
  echo 'accepted graph depth beyond bound' >&2; exit 1
fi
if $binary backlinks "$fixtures/vault" Shared >/dev/null 2>&1; then
  echo 'accepted ambiguous note query' >&2; exit 1
fi
if $binary backlinks "$fixtures/vault" Absent >/dev/null 2>&1; then
  echo 'accepted absent note query' >&2; exit 1
fi
if $binary inspect "$fixtures/vault" --format yaml >/dev/null 2>&1; then
  echo 'accepted unsupported output format' >&2; exit 1
fi

# Invalid parser configuration and invalid exact-major child output fail closed.
if SYNAPSE_KNOWLEDGE_DOC=relative $binary inspect "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted relative parser path' >&2; exit 1
fi
cat >"$root/fake-doc" <<'SH'
#!/usr/bin/env sh
printf '%s\n' '{"schema":"wrong/v1"}'
SH
chmod 0755 "$root/fake-doc"
if SYNAPSE_KNOWLEDGE_DOC="$root/fake-doc" $binary inspect "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted invalid parser contract' >&2; exit 1
fi
cat >"$root/extra-field-doc" <<'SH'
#!/usr/bin/env bash
set -euo pipefail
if [[ ${1-} == links ]]; then
  "$SK_TEST_REAL_DOC" "$@" | python -c '
import json,sys
value=json.load(sys.stdin); value["unexpectedPath"]="/private/vault"
json.dump(value,sys.stdout,separators=(",",":"))
'
else
  exec "$SK_TEST_REAL_DOC" "$@"
fi
SH
chmod 0755 "$root/extra-field-doc"
SK_TEST_REAL_DOC=$doc_binary SYNAPSE_KNOWLEDGE_DOC="$root/extra-field-doc" \
  $binary inspect "$fixtures/vault" --no-index >/dev/null 2>&1 && {
    echo 'accepted undeclared parser contract field' >&2; exit 1;
  }

# Incomplete relevant Markdown syntax blocks an apparently complete index.
cp -a "$fixtures/vault" "$root/bad-vault"
printf '%s\n' '[[unclosed' >"$root/bad-vault/Bad.md"
if $binary inspect "$root/bad-vault" >/dev/null 2>&1; then
  echo 'accepted incomplete Markdown knowledge syntax' >&2; exit 1
fi
$binary inspect "$root/bad-vault" --allow-invalid --format json | python -c '
import json,sys
j=json.load(sys.stdin)
assert j["summary"]["notes"]==6 and j["summary"]["invalidNotes"]==1
'
$binary graph "$root/bad-vault" --allow-invalid --format json | python -c '
import json,sys
j=json.load(sys.stdin)
invalid=[n for n in j["nodes"] if n["status"]=="invalid"]
assert len(invalid)==1 and invalid[0]["id"]=="Bad.md"
'

# The disposable SQLite index reuses unchanged contracts, refreshes exactly one
# changed note, removes deleted identities and preserves byte-identical outputs.
cp -a "$fixtures/vault" "$root/incremental-vault"
cat >"$root/counting-doc" <<'SH'
#!/usr/bin/env sh
printf '%s\n' "${1-}" >>"$SK_TEST_DOC_COUNTER"
exec "$SK_TEST_REAL_DOC" "$@"
SH
chmod 0755 "$root/counting-doc"
export SK_TEST_DOC_COUNTER=$root/doc-invocations
export SK_TEST_REAL_DOC=$doc_binary
export SYNAPSE_KNOWLEDGE_DOC=$root/counting-doc
$binary index "$root/incremental-vault" --rebuild-index --format json >"$root/index-first.json"
$binary index "$root/incremental-vault" --format json >"$root/index-second.json"
python - "$root/index-first.json" "$root/index-second.json" <<'PY'
import json,sys
first,second=map(lambda p:json.load(open(p)),sys.argv[1:])
assert set(first)=={'schema','vaultSha256','summary'}
assert first['schema']=='synapse.knowledge.index/v1'
assert first['summary']=={
 'notes':5,'sourceBytes':644,'refreshedNotes':5,'reusedNotes':0,
 'removedNotes':0,'invalidNotes':0}
assert second['vaultSha256']==first['vaultSha256']
assert second['summary']=={
 'notes':5,'sourceBytes':644,'refreshedNotes':0,'reusedNotes':5,
 'removedNotes':0,'invalidNotes':0}
PY
[[ $(grep -c '^links$' "$SK_TEST_DOC_COUNTER") == 5 ]]
pids=()
for sequence in 1 2 3 4; do
  $binary index "$root/incremental-vault" --format json \
    >"$root/index-concurrent-$sequence.json" &
  pids+=("$!")
done
for pid in "${pids[@]}"; do wait "$pid"; done
for sequence in 2 3 4; do
  cmp "$root/index-concurrent-1.json" "$root/index-concurrent-$sequence.json"
done
$binary inspect "$root/incremental-vault" --format json >"$root/cached-inspect.json"
$binary inspect "$root/incremental-vault" --no-index --format json >"$root/direct-inspect.json"
cmp "$root/cached-inspect.json" "$root/direct-inspect.json"
$binary notes "$root/incremental-vault" --format json >"$root/cached-notes.json"
$binary notes "$root/incremental-vault" --no-index --format json >"$root/direct-notes.json"
cmp "$root/cached-notes.json" "$root/direct-notes.json"

printf '%s\n' 'Changed text.' >>"$root/incremental-vault/Home.md"
$binary index "$root/incremental-vault" --format json >"$root/index-changed.json"
python - "$root/index-changed.json" <<'PY'
import json,sys
j=json.load(open(sys.argv[1]))
assert j['summary']['notes']==5
assert j['summary']['refreshedNotes']==1
assert j['summary']['reusedNotes']==4
assert j['summary']['removedNotes']==0
PY
rm "$root/incremental-vault/other/Shared.md"
$binary index "$root/incremental-vault" --format json >"$root/index-deleted.json"
python - "$root/index-deleted.json" <<'PY'
import json,sys
j=json.load(open(sys.argv[1]))
assert j['summary']['notes']==4
assert j['summary']['refreshedNotes']==0
assert j['summary']['reusedNotes']==4
assert j['summary']['removedNotes']==1
PY
$binary graph "$root/incremental-vault" --format json >"$root/cached-graph.json"
$binary graph "$root/incremental-vault" --no-index --format json >"$root/direct-graph.json"
cmp "$root/cached-graph.json" "$root/direct-graph.json"

# The cache stores no absolute vault root, has private mode and uses the exact
# application/schema identity. A malformed cached contract fails until rebuilt.
python - "$SYNAPSE_KNOWLEDGE_CACHE_HOME" "$root/incremental-vault" <<'PY'
import os,pathlib,sqlite3,stat,sys
cache=pathlib.Path(sys.argv[1]); vault=os.path.realpath(sys.argv[2])
databases=list(cache.glob('synapse-knowledge/indexes/*.sqlite3'))
assert databases
matching=[]
for db in databases:
    con=sqlite3.connect(db)
    ids={row[0] for row in con.execute('select id from notes')}
    if 'Home.md' in ids and len(ids)==4: matching.append(db)
    con.close()
assert len(matching)==1
db=matching[0]
assert stat.S_IMODE(db.stat().st_mode)==0o600
assert vault.encode() not in db.read_bytes()
con=sqlite3.connect(db)
assert con.execute('pragma application_id').fetchone()[0]==0x534b4e31
assert con.execute('pragma user_version').fetchone()[0]==1
assert con.execute('pragma integrity_check').fetchone()[0]=='ok'
assert con.execute("select value from metadata where key='vaultIdentity'").fetchone()[0]
con.execute("update notes set contract=x'7b7d' where id='Home.md'")
con.commit(); con.close()
open(os.path.join(os.path.dirname(db),'selected-db'), 'w').write(str(db))
PY
if $binary index "$root/incremental-vault" >/dev/null 2>&1; then
  echo 'accepted malformed cached note contract' >&2; exit 1
fi
$binary index "$root/incremental-vault" --rebuild-index --format json | python -c '
import json,sys
j=json.load(sys.stdin)
assert j["summary"]["refreshedNotes"]==4 and j["summary"]["reusedNotes"]==0
'
database=$(cat "$SYNAPSE_KNOWLEDGE_CACHE_HOME/synapse-knowledge/indexes/selected-db")
python - "$database" <<'PY'
import sqlite3,sys
con=sqlite3.connect(sys.argv[1])
con.execute('create trigger undeclared after insert on notes begin select 1; end')
con.commit(); con.close()
PY
if $binary index "$root/incremental-vault" >/dev/null 2>&1; then
  echo 'accepted undeclared index schema object' >&2; exit 1
fi
$binary index "$root/incremental-vault" --rebuild-index >/dev/null
chmod 0644 "$database"
if $binary index "$root/incremental-vault" >/dev/null 2>&1; then
  echo 'accepted non-private index file' >&2; exit 1
fi
chmod 0600 "$database"
rm "$database"
ln -s /etc/passwd "$database"
if $binary index "$root/incremental-vault" >/dev/null 2>&1; then
  echo 'followed symlink index file' >&2; exit 1
fi
$binary index "$root/incremental-vault" --rebuild-index >/dev/null
printf '%s' 'not a sqlite database' >"$database"
chmod 0600 "$database"
if $binary index "$root/incremental-vault" >/dev/null 2>&1; then
  echo 'accepted corrupt index database' >&2; exit 1
fi
$binary index "$root/incremental-vault" --rebuild-index >/dev/null

# Invalid notes can be persisted only through the explicit recovery mode.
cp -a "$fixtures/vault" "$root/index-invalid-vault"
printf '%s\n' '[[unclosed' >"$root/index-invalid-vault/Bad.md"
$binary index "$root/index-invalid-vault" --allow-invalid --rebuild-index \
  --format json >"$root/index-invalid-first.json"
$binary index "$root/index-invalid-vault" --allow-invalid \
  --format json >"$root/index-invalid-second.json"
python - "$root/index-invalid-first.json" "$root/index-invalid-second.json" <<'PY'
import json,sys
first,second=map(lambda p:json.load(open(p)),sys.argv[1:])
assert first['summary']['refreshedNotes']==6 and first['summary']['invalidNotes']==1
assert second['summary']['reusedNotes']==6 and second['summary']['invalidNotes']==1
PY
if $binary inspect "$root/index-invalid-vault" >/dev/null 2>&1; then
  echo 'accepted cached invalid note without explicit recovery' >&2; exit 1
fi

# The full-text cache is physically separate, contentless and incrementally
# bound to authoritative source identities. Search snippets are exact slices
# reread from current Markdown rather than values retrieved from SQLite.
export SYNAPSE_KNOWLEDGE_DOC=$doc_binary
$binary search-index "$fixtures/vault" --rebuild-search-index --format json \
  >"$root/search-index-first.json"
$binary search-index "$fixtures/vault" --format json \
  >"$root/search-index-second.json"
$binary search "$fixtures/vault" Architecture --format json \
  >"$root/search-architecture.json"
$binary search "$fixtures/vault" Architecture --no-search-index --format json \
  >"$root/search-architecture-memory.json"
cmp "$root/search-architecture.json" "$root/search-architecture-memory.json"
$binary search "$fixtures/vault" Architecture --limit 1 --format json \
  >"$root/search-limit.json"
$binary search "$fixtures/vault" 'Architecture OR Missing' --format json \
  >"$root/search-literal-operators.json"
$binary search "$fixtures/vault" Architecture >"$root/search.txt"
grep -Fxq 'Knowledge search: 2 matches, 2 returned, 5 searchable, 0 unsearchable' \
  "$root/search.txt"
python - "$fixtures/vault" "$root/search-index-first.json" \
  "$root/search-index-second.json" "$root/search-architecture.json" \
  "$root/search-limit.json" "$root/search-literal-operators.json" <<'PY'
import hashlib,json,pathlib,sys
vault=pathlib.Path(sys.argv[1])
first,second,search,limited,literal=[json.load(open(p)) for p in sys.argv[2:]]
assert set(first)=={'schema','vaultSha256','summary'}
assert first['schema']=='synapse.knowledge.search-index/v1'
assert first['summary']=={
 'notes':5,'sourceBytes':644,'searchableNotes':5,'unsearchableNotes':0,
 'refreshedNotes':5,'reusedNotes':0,'removedNotes':0}
assert second['vaultSha256']==first['vaultSha256']
assert second['summary']=={
 'notes':5,'sourceBytes':644,'searchableNotes':5,'unsearchableNotes':0,
 'refreshedNotes':0,'reusedNotes':5,'removedNotes':0}
assert set(search)=={'schema','vaultSha256','query','summary','results'}
assert search['schema']=='synapse.knowledge.search/v1'
assert search['query']=='Architecture'
assert search['summary']=={
 'matches':2,'returned':2,'limit':20,'searchableNotes':5,'unsearchableNotes':0}
assert [r['id'] for r in search['results']]==['Architecture.md','Home.md']
for position,result in enumerate(search['results'],1):
    assert set(result)=={'rank','id','title','sourceSha256','sourceBytes','status','snippet'}
    assert result['rank']==position and result['status']=='parsed'
    raw=(vault/result['id']).read_bytes()
    assert len(raw)==result['sourceBytes']
    assert hashlib.sha256(raw).hexdigest()==result['sourceSha256']
    snippet=result['snippet']
    assert set(snippet)=={'startByte','endByte','matchStartByte','matchEndByte','text'}
    start,end=snippet['startByte'],snippet['endByte']
    match_start,match_end=snippet['matchStartByte'],snippet['matchEndByte']
    assert raw[start:end]==snippet['text'].encode()
    assert start<=match_start<match_end<=end and end-start<=320
assert limited['summary']['matches']==2 and limited['summary']['returned']==1
assert limited['summary']['limit']==1 and len(limited['results'])==1
# SQL/FTS operators are tokenized as literal AND terms, not interpreted.
assert literal['query']=='Architecture OR Missing'
assert literal['summary']['matches']==0 and literal['results']==[]
PY

LC_ALL=C.UTF-8 $binary search "$fixtures/vault" Architecture --format json \
  >"$root/search-locale-c.json"
LC_ALL=ar_EG.UTF-8 $binary search "$fixtures/vault" Architecture --format json \
  >"$root/search-locale-ar.json"
cmp "$root/search-locale-c.json" "$root/search-locale-ar.json"

# Query grammar is intentionally bounded and injection-free.
query_17=$(printf 'term%02d ' {1..17})
query_129=$(python -c 'print("x"*129)')
query_257=$(python -c 'print("x"*257)')
for query in "$query_17" "$query_129" "$query_257" $'bad\nquery' '   '; do
  if $binary search "$fixtures/vault" "$query" >/dev/null 2>&1; then
    echo 'accepted invalid bounded search query' >&2; exit 1
  fi
done
for limit in 0 101; do
  if $binary search "$fixtures/vault" Architecture --limit "$limit" \
       >/dev/null 2>&1; then
    echo 'accepted invalid search result limit' >&2; exit 1
  fi
done
if $binary search "$fixtures/vault" Architecture --no-search-index \
     --rebuild-search-index >/dev/null 2>&1; then
  echo 'accepted conflicting search-index options' >&2; exit 1
fi

# Unicode61 normalization is deterministic and does not require storing bodies.
cp -a "$fixtures/vault" "$root/unicode-search-vault"
printf '%s\n' '# Café résumé' 'A naïve searchable document.' \
  >"$root/unicode-search-vault/Café.md"
$binary search "$root/unicode-search-vault" 'cafe resu' --format json \
  | python -c '
import json,sys
j=json.load(sys.stdin)
assert j["summary"]["matches"]==1
assert j["results"][0]["id"]=="Café.md"
assert "Café résumé" in j["results"][0]["snippet"]["text"]
'

# New/change/delete transitions are one search generation and concurrent warm
# writers produce the same complete receipt.
cp -a "$fixtures/vault" "$root/search-incremental-vault"
$binary search-index "$root/search-incremental-vault" --rebuild-search-index \
  --format json >"$root/search-inc-first.json"
$binary search-index "$root/search-incremental-vault" --format json \
  >"$root/search-inc-warm.json"
printf '%s\n' 'Unique incremental needle.' \
  >>"$root/search-incremental-vault/Home.md"
$binary search-index "$root/search-incremental-vault" --format json \
  >"$root/search-inc-changed.json"
$binary search "$root/search-incremental-vault" 'incremental need' --format json \
  >"$root/search-inc-result.json"
rm "$root/search-incremental-vault/other/Shared.md"
$binary search-index "$root/search-incremental-vault" --format json \
  >"$root/search-inc-deleted.json"
python - "$root/search-inc-first.json" "$root/search-inc-warm.json" \
  "$root/search-inc-changed.json" "$root/search-inc-result.json" \
  "$root/search-inc-deleted.json" <<'PY'
import json,sys
first,warm,changed,result,deleted=[json.load(open(p)) for p in sys.argv[1:]]
assert first['summary']['refreshedNotes']==5 and first['summary']['reusedNotes']==0
assert warm['summary']['refreshedNotes']==0 and warm['summary']['reusedNotes']==5
assert changed['summary']['refreshedNotes']==1 and changed['summary']['reusedNotes']==4
assert result['summary']['matches']==1 and result['results'][0]['id']=='Home.md'
assert deleted['summary']['notes']==4 and deleted['summary']['removedNotes']==1
assert deleted['summary']['refreshedNotes']==0 and deleted['summary']['reusedNotes']==4
PY
pids=()
for sequence in 1 2 3 4; do
  $binary search-index "$root/search-incremental-vault" --format json \
    >"$root/search-concurrent-$sequence.json" &
  pids+=("$!")
done
for pid in "${pids[@]}"; do wait "$pid"; done
for sequence in 2 3 4; do
  cmp "$root/search-concurrent-1.json" "$root/search-concurrent-$sequence.json"
done

# Valid UTF-8 remains searchable even when its knowledge-link contract is
# explicitly invalid. Non-UTF-8/NUL sources remain inventoried but unsearchable.
cp -a "$fixtures/vault" "$root/search-invalid-vault"
printf '%s\n' '[[unclosed searchabletoken' >"$root/search-invalid-vault/Bad.md"
printf 'binary\0searchabletoken' >"$root/search-invalid-vault/Binary.md"
$binary search-index "$root/search-invalid-vault" --allow-invalid \
  --rebuild-search-index --format json >"$root/search-invalid-index.json"
$binary search "$root/search-invalid-vault" searchabletoken --allow-invalid \
  --format json >"$root/search-invalid-result.json"
python - "$root/search-invalid-index.json" "$root/search-invalid-result.json" <<'PY'
import json,sys
index,result=map(lambda p:json.load(open(p)),sys.argv[1:])
assert index['summary']['notes']==7
assert index['summary']['searchableNotes']==6
assert index['summary']['unsearchableNotes']==1
assert result['summary']['matches']==1
assert result['results'][0]['id']=='Bad.md'
assert result['results'][0]['status']=='invalid'
PY

# Inspect the separate contentless database and then exercise explicit recovery
# from undeclared schema, public mode, hardlinks, symlinks, token loss and bytes
# that are not a SQLite database.
python - "$SYNAPSE_KNOWLEDGE_CACHE_HOME" "$fixtures/vault" <<'PY'
import os,pathlib,sqlite3,stat,sys
cache=pathlib.Path(sys.argv[1]); vault=os.path.realpath(sys.argv[2])
databases=list(cache.glob('synapse-knowledge/search/*.sqlite3'))
matching=[]
for db in databases:
    con=sqlite3.connect(db)
    try:
        ids={row[0] for row in con.execute('select id from documents')}
    except sqlite3.DatabaseError:
        ids=set()
    if ids=={'Architecture.md','Home.md','docs/Guide.md','folder/Shared.md','other/Shared.md'}:
        matching.append(db)
    con.close()
assert len(matching)==1
db=matching[0]
assert stat.S_IMODE(db.stat().st_mode)==0o600
payload=db.read_bytes()
assert vault.encode() not in payload
assert b'See [[Architecture]]' not in payload
con=sqlite3.connect(db)
assert con.execute('pragma application_id').fetchone()[0]==0x534b5331
assert con.execute('pragma user_version').fetchone()[0]==1
assert con.execute('pragma integrity_check').fetchone()[0]=='ok'
names={r[0] for r in con.execute("select name from sqlite_schema where name not like 'sqlite_%'")}
assert names=={'metadata','documents','search','search_config','search_data','search_docsize','search_idx'}
assert con.execute('select count(*) from documents').fetchone()[0]==5
assert con.execute('select count(*) from search').fetchone()[0]==5
assert con.execute('select count(*) from search where body is not null').fetchone()[0]==0
con.close()
(cache/'selected-search-db').write_text(str(db))
PY
search_database=$(cat "$SYNAPSE_KNOWLEDGE_CACHE_HOME/selected-search-db")
python - "$search_database" <<'PY'
import sqlite3,sys
con=sqlite3.connect(sys.argv[1])
con.execute('create trigger undeclared after insert on documents begin select 1; end')
con.commit(); con.close()
PY
if $binary search-index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted undeclared search schema object' >&2; exit 1
fi
$binary search-index "$fixtures/vault" --rebuild-search-index >/dev/null
chmod 0644 "$search_database"
if $binary search-index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted non-private search index' >&2; exit 1
fi
chmod 0600 "$search_database"
ln "$search_database" "$search_database.hardlink"
if $binary search-index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted hardlinked search index' >&2; exit 1
fi
rm "$search_database.hardlink"
rm "$search_database"
ln -s /etc/passwd "$search_database"
if $binary search-index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'followed symlink search index' >&2; exit 1
fi
$binary search-index "$fixtures/vault" --rebuild-search-index >/dev/null
python - "$search_database" <<'PY'
import sqlite3,sys
con=sqlite3.connect(sys.argv[1])
rowid=con.execute("select rowid from documents where id='Home.md'").fetchone()[0]
con.execute('delete from search where rowid=?',(rowid,))
con.commit(); con.close()
PY
if $binary search-index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted incomplete contentless search generation' >&2; exit 1
fi
$binary search-index "$fixtures/vault" --rebuild-search-index >/dev/null
python - "$search_database" <<'PY'
import sqlite3,sys
con=sqlite3.connect(sys.argv[1])
con.execute("insert or replace into search_config(k,v) values('secure-delete',0)")
con.commit(); con.close()
PY
if $binary search-index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted weakened FTS secure-delete configuration' >&2; exit 1
fi
$binary search-index "$fixtures/vault" --rebuild-search-index >/dev/null
printf '%s' 'not a sqlite database' >"$search_database"
chmod 0600 "$search_database"
if $binary search-index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted corrupt search database' >&2; exit 1
fi
$binary search-index "$fixtures/vault" --rebuild-search-index >/dev/null

python "$project/tests/test_search_random.py" "$binary"

# Explicit cache roots and files never follow symlinks. Auto mode remains usable
# without a cache environment, while the index command requires persistence.
ln -s "$SYNAPSE_KNOWLEDGE_CACHE_HOME" "$root/cache-link"
if SYNAPSE_KNOWLEDGE_CACHE_HOME="$root/cache-link" \
   $binary index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted symlink index directory' >&2; exit 1
fi
mkdir -m 0755 "$root/public-cache"
if SYNAPSE_KNOWLEDGE_CACHE_HOME="$root/public-cache" \
   $binary index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'accepted non-private index directory' >&2; exit 1
fi
env -u SYNAPSE_KNOWLEDGE_CACHE_HOME -u XDG_CACHE_HOME -u HOME \
  "$binary" inspect "$fixtures/vault" --format json >/dev/null
env -u SYNAPSE_KNOWLEDGE_CACHE_HOME -u XDG_CACHE_HOME -u HOME \
  "$binary" search "$fixtures/vault" Architecture --format json >/dev/null
if env -u SYNAPSE_KNOWLEDGE_CACHE_HOME -u XDG_CACHE_HOME -u HOME \
   "$binary" index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'created required index without a private cache home' >&2; exit 1
fi
if env -u SYNAPSE_KNOWLEDGE_CACHE_HOME -u XDG_CACHE_HOME -u HOME \
   "$binary" search-index "$fixtures/vault" >/dev/null 2>&1; then
  echo 'created required search index without a private cache home' >&2; exit 1
fi
if $binary inspect "$fixtures/vault" --no-index --rebuild-index >/dev/null 2>&1; then
  echo 'accepted conflicting index options' >&2; exit 1
fi
export SYNAPSE_KNOWLEDGE_DOC=$doc_binary

# Empty and non-directory vaults fail explicitly.
mkdir "$root/empty"
printf x >"$root/file"
for bad in "$root/empty" "$root/file" "$root/missing"; do
  if $binary inspect "$bad" >/dev/null 2>&1; then
    echo "accepted invalid vault: $bad" >&2; exit 1
  fi
done

echo 'synapse-knowledge tests: PASS'
