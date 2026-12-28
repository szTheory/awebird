#!/bin/sh
# Checks a pull request's title (argument 1) and body (standard input), which
# become the squash commit on main that release-please reads.
set -u
export LC_ALL=C
title=${1-}
body=$(cat) # all of it first, so the writer never meets a closed pipe
status=0
fail() {
  echo "check-title: $1" >&2
  status=1
}
case $title in *'
'*) fail "the title is more than one line" ;; esac
printf '%s\n' "$title" |
  grep -Eq '^(feat|fix|perf|docs|test|build|ci|chore|refactor|style|revert)(\([a-z][a-z0-9._-]*\))?!?: [a-z0-9]' ||
  fail "not a Conventional Commit title such as 'fix(libretro): keep the save on reset'"
printf '%s\n' "$title" | grep -Eq '^(feat|fix|perf)\((ci|release|build|test|docs)\)' &&
  fail "pipeline work cuts no release: use ci:, build:, test: or docs:"
skip='\[(skip ci|ci skip|no ci|skip actions|actions skip)\]|skip-checks: ?true'
printf '%s\n%s\n' "$title" "$body" | grep -Eiq "$skip" && fail "the title or body holds a CI skip token"
# GitHub re-wraps the body when it writes the squash commit, so any bare word
# below can end up at the start of a line, where release-please reads it.
release='(^|[[:space:]])((feat|feature|fix|perf|revert)(\([^)]*\))?!?:|[a-z]+(\([^)]*\))?!:|release-as:|begin_nested_commit)'
printf '%s\n' "$body" | grep -Eiq "$release" &&
  fail "the body holds a release marker such as feat: or Release-As: ; put it in backticks"
exit "$status"
