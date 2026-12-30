#!/bin/sh
# SPDX-License-Identifier: MIT
#
# Prints the version of a commit (HEAD by default), numbered like Card Game Simulator: tags are
# vMAJOR.MINOR, and the patch is the number of commits since. Without a tag it is 0.0.<all commits>.
# Uncommitted changes to HEAD add "-dev".
cd "$(dirname "$0")" || exit 1
count=$(git rev-list --count "${1:-HEAD}" 2>/dev/null) || { echo 0.0.0; exit; }
if description=$(git describe --long --tags --match 'v[0-9]*.[0-9]*' "${1:-HEAD}" 2>/dev/null); then
    version=$(echo "$description" | sed -E 's/^v([0-9]+\.[0-9]+).*-([0-9]+)-g[0-9a-f]+$/\1.\2/')
else
    version=0.0.$count
fi
[ -n "$1" ] || [ -z "$(git status --porcelain --untracked-files=no)" ] || version=$version-dev
echo "$version"
