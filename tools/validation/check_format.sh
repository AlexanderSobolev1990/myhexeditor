#!/usr/bin/env bash
set -euo pipefail
project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
cd "$project_dir"
formatter=${CLANG_FORMAT:-clang-format-16}
mapfile -d '' sources < <(find src test -type f \( -name '*.cpp' -o -name '*.hpp' \) -print0)
"$formatter" --dry-run --Werror "${sources[@]}"
