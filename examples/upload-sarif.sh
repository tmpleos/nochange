#!/bin/sh
# Compare two revisions and show the result in GitHub code scanning.
# Usage: upload-sarif.sh <base-rev> [<head-rev>] [-- <compile flags>]
# The head commit must already be pushed. Needs an authenticated `gh` with
# permission to write code scanning results.
set -eu
[ $# -ge 1 ] || { echo "usage: $0 <base-rev> [<head-rev>] [-- <compile flags>]" >&2; exit 2; }
base=$1; shift
head=HEAD
if [ $# -ge 1 ] && [ "$1" != -- ]; then head=$1; shift; fi

sarif=$(mktemp)
payload=$(mktemp)
trap 'rm -f "$sarif" "$payload"' EXIT

status=0
nochange --before "$base" --after "$head" --sarif "$@" > "$sarif" || status=$?
[ "$status" -le 1 ] || exit "$status"

sha=$(git rev-parse "$head^{commit}")
ref=$(git rev-parse --symbolic-full-name "$head")
[ "$ref" != HEAD ] && [ -n "$ref" ] || ref=$(git symbolic-ref HEAD)

printf '{"commit_sha":"%s","ref":"%s","sarif":"%s"}' \
  "$sha" "$ref" "$(gzip -c "$sarif" | base64 | tr -d '\n')" > "$payload"
gh api --method POST 'repos/{owner}/{repo}/code-scanning/sarifs' --input "$payload"
exit "$status"
