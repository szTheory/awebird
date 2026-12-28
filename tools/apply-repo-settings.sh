#!/bin/sh
# Applies and checks the repository's merge settings and its main ruleset.
#
#   tools/apply-repo-settings.sh merge [owner/repo]    set the merge settings
#   tools/apply-repo-settings.sh ruleset [owner/repo]  create or replace the ruleset
#   tools/apply-repo-settings.sh --check [owner/repo]  read only; exit 1 on drift
#
# Needs gh (admin on the repository) and jq.
set -eu

usage() {
  echo "usage: $0 merge|ruleset|--check [owner/repo]" >&2
  exit 2
}
[ "$#" -ge 1 ] && [ "$#" -le 2 ] || usage
mode=$1
case $mode in merge | ruleset | --check) ;; *) usage ;; esac
cd "$(dirname "$0")/.."
repo=${2:-$(gh repo view --json nameWithOwner -q .nameWithOwner)}
file=.github/rulesets/main.json

# Squash only, so each pull request is one commit whose subject and message are
# its checked title and body. The release pull request is merged by hand, so
# auto-merge stays off.
merge='{
  "allow_squash_merge": true,
  "allow_merge_commit": false,
  "allow_rebase_merge": false,
  "allow_auto_merge": false,
  "squash_merge_commit_title": "PR_TITLE",
  "squash_merge_commit_message": "PR_BODY"
}'

if [ "$mode" = merge ]; then
  printf '%s' "$merge" | gh api -X PATCH "repos/$repo" --input - >/dev/null
  echo "merge settings applied to $repo"
  exit 0
fi

name=$(jq -er .name "$file")
list=$(gh api "repos/$repo/rulesets?includes_parents=false")
id=$(printf '%s' "$list" | jq -r --arg name "$name" '.[] | select(.name == $name) | .id')

if [ "$mode" = ruleset ]; then
  if [ -n "$id" ]; then
    gh api -X PUT "repos/$repo/rulesets/$id" --input "$file" >/dev/null
    echo "ruleset $name replaced on $repo"
  else
    gh api -X POST "repos/$repo/rulesets" --input "$file" >/dev/null
    echo "ruleset $name created on $repo"
  fi
  exit 0
fi

status=0
report() {
  [ -n "$1" ] || return 0
  printf '%s\n' "$1"
  status=1
}

live=$(gh api "repos/$repo")
differences=$(printf '%s' "$live" | jq -r --argjson want "$merge" '
  . as $live | $want | to_entries[] | select($live[.key] != .value)
  | "\(.key): live \($live[.key] | tojson), committed \(.value | tojson)"')
report "$differences"

if [ -z "$id" ]; then
  report "ruleset $name: missing"
else
  live=$(gh api "repos/$repo/rulesets/$id")
  # GitHub adds parameters of its own, so only the committed ones are compared.
  # Rules are matched by type, and a rule on either side alone is reported.
  differences=$(printf '%s' "$live" | jq -r --slurpfile want "$file" '
    def settings: {name, target, enforcement, bypass_actors, conditions,
      rules: (reduce .rules[] as $rule ({}; .[$rule.type] = ($rule.parameters // {})))};
    ($want[0] | settings) as $w | settings as $l
    | ( ("name", "target", "enforcement", "bypass_actors", "conditions") as $key
        | select($l[$key] != $w[$key])
        | "ruleset \($key): live \($l[$key] | tojson), committed \($w[$key] | tojson)" ),
      ( (($w.rules | keys) + ($l.rules | keys) | unique)[] as $type
        | if ($l.rules | has($type) | not) then "ruleset rule \($type): missing"
          elif ($w.rules | has($type) | not) then "ruleset rule \($type): live only"
          else ($w.rules[$type] | keys[]) as $key
            | select($l.rules[$type][$key] != $w.rules[$type][$key])
            | "ruleset \($type).\($key): live \($l.rules[$type][$key] | tojson), committed \($w.rules[$type][$key] | tojson)"
          end )')
  report "$differences"
fi

# The ruleset replaces legacy branch protection. Only "not protected" is clean;
# any other failure to read it counts as a difference.
if legacy=$(gh api "repos/$repo/branches/main/protection" 2>&1); then
  report "legacy branch protection: still present on main"
else
  case $legacy in
    *"Branch not protected"*) ;;
    *) report "legacy branch protection: could not be read: $legacy" ;;
  esac
fi

[ "$status" != 0 ] || echo "$repo matches the committed settings"
exit "$status"
