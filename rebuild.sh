#!/usr/bin/env bash
set -euo pipefail
project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
# Очищать только генерируемые каталоги этого проекта; исходники не затрагиваются.
rm -rf -- "$project_dir/build" "$project_dir/bin"
exec "$project_dir/build.sh" "$@"
