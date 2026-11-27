#!/usr/bin/env bash
set -euo pipefail
project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build_type=Release
jobs=3
package=OFF
run_tests=OFF
cmake_options=()
while (($#)); do
    case "$1" in
        --type) build_type=${2:?Missing build type}; shift 2 ;;
        --j) jobs=${2:?Missing job count}; shift 2 ;;
        --test) run_tests=ON; shift ;;
        --package) package=ON; shift ;;
        --headless) cmake_options+=(-DMYHEXEDITOR_BUILD_GUI=OFF); shift ;;
        --cli-only) cmake_options+=(-DMYHEXEDITOR_BUILD_GUI=OFF -DMYHEXEDITOR_BUILD_TUI=OFF); shift ;;
        --tests) cmake_options+=("-DBUILD_TESTING=${2:?Missing ON/OFF}"); shift 2 ;;
        -D*) cmake_options+=("$1"); shift ;;
        --help) printf '%s\n' 'Usage: ./build.sh [--type Release|Debug|RelWithDebInfo] [--j N] [--test] [--package] [--headless|--cli-only] [--tests ON|OFF] [-DNAME=value]'; exit 0 ;;
        *) printf 'Unknown argument: %s\n' "$1" >&2; exit 2 ;;
    esac
done
case "$build_type" in Release|Debug|RelWithDebInfo) ;; *) printf 'Invalid build type\n' >&2; exit 2 ;; esac
if [[ ! "$jobs" =~ ^[1-9][0-9]*$ ]]; then printf 'Job count must be positive\n' >&2; exit 2; fi
if [[ "$package" = ON && "$build_type" != Release ]]; then printf 'DEB requires Release\n' >&2; exit 2; fi
build_dir="$project_dir/build/$build_type"
cmake -S "$project_dir" -B "$build_dir" -DCMAKE_BUILD_TYPE="$build_type" -DMYHEXEDITOR_ENABLE_PACKAGING=ON "${cmake_options[@]}"
cmake --build "$build_dir" --parallel "$jobs"
if [[ "$run_tests" = ON ]]; then ctest --test-dir "$build_dir" --output-on-failure; fi
if [[ "$package" = ON ]]; then cpack --config "$build_dir/CPackConfig.cmake" -B "$project_dir/deb"; fi
