#!/usr/bin/env bash
set -euo pipefail

binary=${1:?synapse-knowledge binary required}
doc_binary=${2:?synapse-doc binary required}
project=$(cd "$(dirname "$0")/.." && pwd)
fixtures=$(cd "$(dirname "$0")/fixtures" && pwd)
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
export SYNAPSE_KNOWLEDGE_DOC=$doc_binary

[[ $($binary --version) == 'synapse-knowledge 0.1.0-alpha.1' ]]
$binary --help | grep -Fq 'Read-only bounded Markdown vault inventory'

$binary inspect "$fixtures/vault" --format json >"$root/inspect.json"
$binary graph "$fixtures/vault" --format json >"$root/graph-a.json"
$binary graph "$fixtures/vault" --format json >"$root/graph-b.json"
cmp "$root/graph-a.json" "$root/graph-b.json"
$binary backlinks "$fixtures/vault" Home --format json >"$root/backlinks-home.json"
$binary backlinks "$fixtures/vault" System --format json >"$root/backlinks-system.json"
$binary inspect "$fixtures/vault" >"$root/inspect.txt"
$binary graph "$fixtures/vault" >"$root/graph.txt"
$binary backlinks "$fixtures/vault" Home >"$root/backlinks.txt"
grep -Fxq 'Knowledge vault: 5 notes, 9 references, 1 missing, 1 ambiguous' "$root/inspect.txt"
grep -Fxq 'Knowledge graph: 5 nodes, 5 resolved edge occurrences' "$root/graph.txt"
grep -Fxq 'Backlinks for Home.md: 2' "$root/backlinks.txt"

python - "$fixtures/vault" "$root/inspect.json" "$root/graph-a.json" \
         "$root/backlinks-home.json" "$root/backlinks-system.json" <<'PY'
import json,os,sys
vault,inspect_path,graph_path,home_path,system_path=sys.argv[1:]
inspect=json.load(open(inspect_path))
assert set(inspect)=={'schema','vaultSha256','summary'}
assert inspect['schema']=='synapse.knowledge.inspect/v1'
assert len(inspect['vaultSha256'])==64
assert inspect['summary']=={
 'notes':5,'sourceBytes':644,'references':9,'resolved':5,'self':0,
 'missing':1,'ambiguous':1,'external':1,'attachments':1,
 'metadataValues':5,'skippedSymlinks':0,'skippedControlDirectories':1}
graph=json.load(open(graph_path))
assert set(graph)=={'schema','vaultSha256','summary','nodes','edges','unresolved'}
assert graph['schema']=='synapse.knowledge.graph/v1'
assert graph['vaultSha256']==inspect['vaultSha256']
assert graph['summary']=={'nodes':5,'edges':4,'edgeOccurrences':5,'unresolved':2}
assert [n['id'] for n in graph['nodes']]==[
 'Architecture.md','Home.md','docs/Guide.md','folder/Shared.md','other/Shared.md']
assert all(set(n)=={'id','title','sourceSha256','sourceBytes','aliases','tags'} for n in graph['nodes'])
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

# Incomplete relevant Markdown syntax blocks an apparently complete index.
cp -a "$fixtures/vault" "$root/bad-vault"
printf '%s\n' '[[unclosed' >"$root/bad-vault/Bad.md"
if $binary inspect "$root/bad-vault" >/dev/null 2>&1; then
  echo 'accepted incomplete Markdown knowledge syntax' >&2; exit 1
fi

# Empty and non-directory vaults fail explicitly.
mkdir "$root/empty"
printf x >"$root/file"
for bad in "$root/empty" "$root/file" "$root/missing"; do
  if $binary inspect "$bad" >/dev/null 2>&1; then
    echo "accepted invalid vault: $bad" >&2; exit 1
  fi
done

echo 'synapse-knowledge tests: PASS'
