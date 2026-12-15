#!/usr/bin/env bash
# The checks of the repository: the one script that CI runs, stage by stage, and that the pre-push hook runs whole, so that what
# passes here passes there.
#
#   tools/check.sh                 all stages
#   tools/check.sh format test     the stages that are named
#
# Stages:
#   commits   the rules of a commit message (tools/check_commit_msg.sh) for the commits that are not pushed yet
#   format    clang-format and cmake-format (tools/code_format.sh --check)
#   test      build with -Werror and run the tests
#   release   the same, optimised (-O3 -DNDEBUG): some warnings only show once the optimiser has run
#   sanitize  the same, under AddressSanitizer and UndefinedBehaviorSanitizer
#   minimal   the same, without zlib and sqlite3 (what a target without them builds)
#   embedded  the libraries and the tools, built as for a small device: without exceptions and RTTI, no log code (MAPTILE_LOG_LEVEL=0), size
#             optimised; the tests need exceptions (doctest), so there are none
#   coverage  the tests built with gcc's counters, and the lines that they run counted by gcovr: tools/check_coverage.py says how many
#             there must be, in all of the code and in each file; the report is in build/coverage/report/index.html
#   tools     the Python tools (tests/tools)
#
# Every stage runs even if one before it failed, and the summary at the end says which did. There are no switches to leave a check
# out; a tool that is missing is an error with the command that installs it, not a check that is skipped.
#
# Environment: CHECK_RANGE=A..B (commits; default is what is not on the upstream branch), BUILD_DIR (default build, one directory
# for each stage below it), JOBS (parallel builds, default all cores).
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# where pip --user puts its tools
export PATH="$PATH:$HOME/.local/bin"

BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
JOBS="${JOBS:-$(nproc)}"
ALL_STAGES=(commits format test release sanitize minimal embedded coverage tools)
STAGES=("$@")
[[ ${#STAGES[@]} -eq 0 ]] && STAGES=("${ALL_STAGES[@]}")

for stage in "${STAGES[@]}"; do
    case " ${ALL_STAGES[*]} " in
    *" $stage "*) ;;
    *)
        echo "unknown stage '$stage' (stages: ${ALL_STAGES[*]})" >&2
        exit 2
        ;;
    esac
done

# need STAGE TOOL HINT: the tool of a stage must be there
missing=0
need() {
    if ! command -v "$2" >/dev/null 2>&1; then
        echo "check.sh: $2 is needed for '$1': $3" >&2
        missing=1
    fi
}

wants() {
    local stage
    for stage in "${STAGES[@]}"; do
        [[ "$stage" == "$1" ]] && return 0
    done
    return 1
}

if wants commits; then
    need commits git "sudo apt-get install git"
fi
if wants format; then
    if ! command -v clang-format-14 >/dev/null 2>&1 && ! command -v clang-format >/dev/null 2>&1; then
        echo "check.sh: clang-format is needed for 'format': sudo apt-get install clang-format-14 (or pip install clang-format==14.0.6)" >&2
        missing=1
    fi
    need format cmake-format "pip install cmake-format==0.6.13"
fi
for stage in test release sanitize minimal embedded coverage; do
    if wants "$stage"; then
        need "$stage" cmake "sudo apt-get install cmake"
        need "$stage" ninja "sudo apt-get install ninja-build"
        need "$stage" c++ "sudo apt-get install build-essential"
    fi
done
for stage in test release sanitize embedded coverage; do
    # the tests of the tiles read MBTiles and gzip: without them they only skip
    if wants "$stage" && ! printf '#include <sqlite3.h>\n#include <zlib.h>\n' | c++ -E -x c++ - >/dev/null 2>&1; then
        echo "check.sh: the headers of sqlite3 and zlib are needed for '$stage': sudo apt-get install zlib1g-dev libsqlite3-dev" >&2
        missing=1
    fi
done
if wants coverage; then
    need coverage gcovr "pip install gcovr (or sudo apt-get install gcovr)"
    need coverage python3 "sudo apt-get install python3"
fi
if wants tools; then
    need tools python3 "sudo apt-get install python3"
    if command -v python3 >/dev/null 2>&1 && ! python3 -c "import pypinyin, osmium, numpy, scipy" >/dev/null 2>&1; then
        echo "check.sh: the Python tools need their libraries for 'tools': pip install pypinyin osmium numpy scipy" >&2
        missing=1
    fi
fi
if [[ $missing -ne 0 ]]; then
    exit 2
fi

# build_and_test NAME CMAKE_OPTION...: configure in $BUILD_DIR/NAME, build, run the tests
build_and_test() {
    local dir="$BUILD_DIR/$1"
    shift
    cmake -S "$ROOT" -B "$dir" -G Ninja "$@" || return 1
    cmake --build "$dir" --parallel "$JOBS" || return 1
    ctest --test-dir "$dir" --output-on-failure -j"$JOBS"
}

stage_commits() {
    local range="${CHECK_RANGE:-}"
    if [[ -z "$range" ]]; then
        if git rev-parse --verify --quiet '@{upstream}' >/dev/null; then
            range='@{upstream}..HEAD'
        elif git rev-parse --verify --quiet origin/main >/dev/null; then
            range='origin/main..HEAD'
        else
            range='HEAD~1..HEAD'
        fi
    fi
    echo "range: $range"
    bash "$ROOT/tools/check_commit_msg.sh" --range "$range"
}

stage_format() {
    bash "$ROOT/tools/code_format.sh" --check
}

stage_test() {
    build_and_test test -DMAPTILE_WERROR=ON
}

stage_release() {
    build_and_test release -DCMAKE_BUILD_TYPE=Release -DMAPTILE_WERROR=ON
}

stage_sanitize() {
    build_and_test sanitize -DMAPTILE_WERROR=ON -DMAPTILE_SANITIZE=ON
}

stage_minimal() {
    build_and_test minimal -DMAPTILE_WERROR=ON -DMAPTILE_WITH_ZLIB=OFF -DMAPTILE_WITH_SQLITE=OFF
}

stage_embedded() {
    local dir="$BUILD_DIR/embedded"
    cmake -S "$ROOT" -B "$dir" -G Ninja -DMAPTILE_WERROR=ON -DMAPTILE_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=MinSizeRel \
        -DCMAKE_CXX_FLAGS="-fno-exceptions -fno-rtti -DMAPTILE_LOG_LEVEL=0" || return 1
    cmake --build "$dir" --parallel "$JOBS"
}
stage_coverage() {
    local dir="$BUILD_DIR/coverage"
    # the counters of an earlier run are not this run's
    find "$dir" -name '*.gcda' -delete 2>/dev/null
    cmake -S "$ROOT" -B "$dir" -G Ninja -DMAPTILE_WERROR=ON -DMAPTILE_COVERAGE=ON || return 1
    cmake --build "$dir" --parallel "$JOBS" || return 1
    ctest --test-dir "$dir" --output-on-failure -j"$JOBS" || return 1
    mkdir -p "$dir/report"
    # the code of the library and of the backends that are built here, and the tools; not the tests, and not the LVGL backend, which
    # needs LVGL and is built by the application
    # relative to the root, which is the working directory: the compiler writes the real path of a source file into the counters, and
    # ROOT is the path that the script was called by, which is another one when a directory above it is a link
    gcovr --root . --object-directory "$dir" \
        --filter "src/" --filter "include/" --filter "backends/soft/" --filter "backends/svg/" \
        --filter "tools/.*\\.cpp" \
        --exclude-throw-branches --exclude-unreachable-branches \
        --txt "$dir/coverage.txt" --html-details "$dir/report/index.html" --json-summary "$dir/summary.json" --json-summary-pretty \
        > "$dir/gcovr.log" 2>&1 || {
        cat "$dir/gcovr.log"
        return 1
    }
    python3 "$ROOT/tools/check_coverage.py" "$dir/summary.json"
}

stage_tools() {
    python3 -m unittest discover -s tests/tools -v
}

declare -A RESULT
failed=0
for stage in "${STAGES[@]}"; do
    echo
    echo "==== check.sh: $stage ===="
    start=$SECONDS
    if "stage_$stage"; then
        RESULT[$stage]="ok ($((SECONDS - start)) s)"
    else
        RESULT[$stage]="FAILED ($((SECONDS - start)) s)"
        failed=1
    fi
done

echo
echo "==== check.sh: summary ===="
for stage in "${STAGES[@]}"; do
    printf '%-9s %s\n' "$stage" "${RESULT[$stage]}"
done
if [[ $failed -ne 0 ]]; then
    echo "some checks failed"
    exit 1
fi
echo "all checks passed"
