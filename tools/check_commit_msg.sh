#!/usr/bin/env bash
# check_commit_msg.sh: the rules for a commit message, for the commit-msg hook and for CI.
#
#   tools/check_commit_msg.sh FILE              a message file (what the commit-msg hook is given)
#   tools/check_commit_msg.sh --range A..B      every commit of a range, merges left out (CI, tools/check.sh commits)
#   tools/check_commit_msg.sh --text "feat(x): y"   a literal message
#
# The subject (first non-comment line) must look like
#   feat(scope): description     fix(a/b): ...     refactor(x)!: ...
#   docs: description            docs(scope): ...  (docs is the ONLY type whose scope is optional)
#   Revert "..."
# where type is one of feat|fix|docs|refactor|test|chore|style|perf, the scope uses [a-z0-9_./-], an optional ! marks a breaking
# change, and a non-empty description follows ": ".
# The whole message (subject and body) is ASCII, i.e. English only, and has no "Change-Id:" trailer (the hook of a code review tool
# adds them; they mean nothing on GitHub).
# Merge, fixup! squash! amend! subjects that git makes are let through.
#
# Exit code: 0 all fine, 1 a message is not.
set -euo pipefail

SCOPE='[a-z0-9_./-]+'
PATTERN="^(Revert \".*\"|docs(\\(${SCOPE}\\))?!?: .+|(feat|fix|refactor|test|chore|style|perf)\\(${SCOPE}\\)!?: .+)\$"

usage() {
    sed -n '2,/^set -/p' "$0" | sed -e '$d' -e 's/^# \{0,1\}//' >&2
    exit 2
}

# check_message TEXT LABEL: prints the problems of a message, returns 1 if there are any
check_message() {
    local text="$1" label="$2" body subject bad=0
    body="$(printf '%s\n' "$text" | grep -vE '^\s*#' || true)"
    subject="$(printf '%s\n' "$body" | grep -vE '^\s*$' | head -n1 || true)"
    if [[ "$subject" =~ ^(Merge\ |fixup!\ |squash!\ |amend!\ ) ]]; then
        return 0
    fi
    if [[ -z "$subject" ]]; then
        echo "$label: the message is empty" >&2
        return 1
    fi
    if [[ ! "$subject" =~ $PATTERN ]]; then
        {
            echo "$label: the subject does not match the required format."
            echo "  got:      $subject"
            echo "  expected: <type>(<scope>): <description>"
            echo "            type = feat|fix|docs|refactor|test|chore|style|perf"
            echo "            scope required (chars [a-z0-9_./-]) for every type except docs;"
            echo "            '!' allowed for breaking changes"
            echo "  examples: feat(router): add a cancel check"
            echo "            fix(mvt): initialise every field the reader fills"
            echo "            docs: describe the data pack"
            echo "            chore(ci): install clang-format from PyPI"
        } >&2
        bad=1
    fi
    if printf '%s\n' "$body" | LC_ALL=C grep -nP '[^\x00-\x7F]' >/dev/null; then
        {
            echo "$label: the message must be written in English (ASCII only). Offending lines:"
            printf '%s\n' "$body" | LC_ALL=C grep -nP '[^\x00-\x7F]' | sed 's/^/    /'
        } >&2
        bad=1
    fi
    if printf '%s\n' "$body" | grep -qE '^Change-Id:'; then
        echo "$label: the message has a Change-Id trailer (a review tool's hook added it): remove the line" >&2
        bad=1
    fi
    return $bad
}

main() {
    [[ $# -ge 1 ]] || usage
    case "$1" in
    -h | --help)
        usage
        ;;
    --text)
        [[ $# -ge 2 ]] || usage
        check_message "$2" "message"
        ;;
    --range)
        [[ $# -ge 2 ]] || usage
        local failed=0 total=0 commit commits
        # not in a process substitution: a range git cannot resolve must stop the check, not pass it
        if ! commits="$(git rev-list --reverse --no-merges "$2")"; then
            echo "cannot resolve the range: $2" >&2
            return 2
        fi
        while read -r commit; do
            [[ -n "$commit" ]] || continue
            total=$((total + 1))
            check_message "$(git log -1 --format=%B "$commit")" "$(git log -1 --format='%h %s' "$commit" | cut -c1-60)" || failed=$((failed + 1))
        done <<<"$commits"
        if [[ $failed -gt 0 ]]; then
            echo "$failed of $total commit message(s) in $2 break the rules (see tools/check_commit_msg.sh)" >&2
            return 1
        fi
        echo "commit messages: $total checked in $2, all fine"
        ;;
    *)
        [[ -f "$1" ]] || {
            echo "no such file: $1" >&2
            exit 2
        }
        check_message "$(cat "$1")" "commit blocked"
        ;;
    esac
}

main "$@"
