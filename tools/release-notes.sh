#!/usr/bin/env bash
# Prints the notes of a GitHub release: the version's section of
# CHANGELOG.md, then packaging/release-notes.md, then GitHub's generated
# notes without their pull request list.
#
#   tools/release-notes.sh v1.2.8 [github-notes.md]
#   tools/release-notes.sh --latest             the newest section, as a check
#   tools/release-notes.sh --previous v1.2.8    the version below it, if any
set -euo pipefail

cd "$(dirname "$0")/.."
repo=${GITHUB_REPOSITORY:-fthomys/ReSettlered4}
# an older release keeps the install text it was published with
install=${RELEASE_NOTES_INSTALL:-packaging/release-notes.md}

die() {
    # the prefix makes the line an annotation on the run's page
    echo "${GITHUB_ACTIONS:+::error::}release-notes: $*" >&2
    exit 1
}

# a Windows checkout may bring CRLF, which would end up in the notes
lf() { tr -d '\r' < "$1"; }

section() {
    lf CHANGELOG.md | awk -v v="$1" '
        $1 == "##" { on = ($2 == v); next }
        on'
}

latest() { lf CHANGELOG.md | awk '$1 == "##" && $2 ~ /^v/ { print $2; exit }'; }

previous() {
    lf CHANGELOG.md | awk -v v="$1" '
        $1 == "##" && found { print $2; exit }
        $1 == "##" && $2 == v { found = 1 }'
}

# GitHub turns every line break of a release's notes into <br>, so the
# wrapped lines of a paragraph or list item become one line here
unwrap() {
    awk '
        function flush() { if (have) print buf; have = 0 }
        /^```/ { flush(); print; fence = !fence; next }
        fence { print; next }
        /^[ \t]*$/ { flush(); print ""; next }
        !have && /^(    |\t)/ && !/^[ \t]*([-*+]|[0-9]+[.)]) / { print; next }
        {
            line = $0
            starts = line ~ /^[ \t]*(([-*+]|[0-9]+[.)]|#+) |\||>|<!--)/
            if (have && !starts && !alone) {
                sub(/^[ \t]+/, "", line)
                buf = buf " " line
            } else {
                flush()
                buf = line
                have = 1
                alone = line ~ /^[ \t]*(#+ |\||<!--)/
            }
        }
        END { flush() }'
}

# a relative link would point below the releases page
links() { sed -E "s%\]\(([A-Za-z0-9._-][^)#: ]*(#[^) ]*)?)\)%]($base/\1)%g"; }

without_pull_requests() {
    awk '
        /^## What.s Changed/ { skip = 1; next }
        skip && (/^## / || /^\*\*Full Changelog\*\*/) { skip = 0 }
        !skip'
}

squeeze() {
    awk '
        /^[ \t]*$/ { blank = seen; next }
        { if (blank) print ""; print; blank = 0; seen = 1 }'
}

case ${1:-} in
--latest)
    version=$(latest)
    [[ -n $version ]] || die "CHANGELOG.md has no '## v...' heading"
    github=
    ;;
--previous)
    previous "${2:?version}"
    exit
    ;;
v*)
    version=$1
    github=${2:-}
    ;;
*)
    die "usage: tools/release-notes.sh <version> [github-notes.md] | --latest | --previous <version>"
    ;;
esac

[[ $version =~ ^v[0-9A-Za-z._-]+$ ]] || die "'$version' is not a version"
[[ -f $install ]] || die "$install is missing"
base="https://github.com/$repo/blob/$version"
changes=$(section "$version" | unwrap | links | squeeze)
if [[ -z $changes && $version != *-* ]]; then
    die "CHANGELOG.md has no section '## $version'. Add it in the commit before the tag."
fi

{
    echo "## Changelog"
    echo
    if [[ -n $changes ]]; then
        echo "$changes"
        if [[ -n $(previous "$version") ]]; then
            echo
            echo "Earlier versions: [CHANGELOG.md]($base/CHANGELOG.md)."
        fi
    else
        # a pre-release is tagged before its version has a section
        echo "A pre-release, not in [CHANGELOG.md]($base/CHANGELOG.md) yet."
    fi
    echo
    lf "$install" | unwrap | links
    if [[ -n $github ]]; then
        echo
        lf "$github" | without_pull_requests
    fi
} | squeeze
