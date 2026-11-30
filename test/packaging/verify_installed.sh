#!/usr/bin/env bash
# Run only inside a disposable, minimal Debian-family container as root.
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
packages_dir=${1:-/packages}
project_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
apt-get update
apt-get install --no-install-recommends -y "$packages_dir"/myhexeditor-cli_v*.deb
if dpkg-query -W -f='${Status}' libqt5core5a 2>/dev/null | grep -q 'install ok installed'; then
    printf 'Unexpected Qt dependency in the CLI installation\n' >&2
    exit 1
fi
myhexeditor-cli --version
test "$(printf abc | sha256sum | cut -d' ' -f1)" = "$(printf abc > /tmp/check.bin; myhexeditor-cli hash /tmp/check.bin)"
apt-get install --no-install-recommends -y "$packages_dir"/myhexeditor-tui_v*.deb "$packages_dir"/myhexeditor_v*.deb
for command in myhexeditor myhexeditor-cli myhexeditor-tui; do
    "$command" --version
    test "$(readlink "/usr/bin/$command")" = "/opt/myhexeditor/bin/$command"
done
test -f /usr/share/applications/myhexeditor.desktop
test -f /usr/share/icons/hicolor/48x48/apps/myhexeditor.png
if ldd /usr/bin/myhexeditor-cli /usr/bin/myhexeditor-tui | grep -q 'libQt'; then exit 1; fi
# Python is a test dependency; application runtime dependencies were installed above.
apt-get install --no-install-recommends -y python3
python3 "$project_dir/test/cli/test_cli.py" /usr/bin/myhexeditor-cli
python3 "$project_dir/test/tui/test_tui.py" /usr/bin/myhexeditor-tui
python3 "$project_dir/test/integration/test_recovery.py" /usr/bin/myhexeditor-cli /usr/bin/myhexeditor-tui
set +e
QT_QPA_PLATFORM=offscreen timeout 3 myhexeditor /tmp/check.bin >/tmp/gui.log 2>&1
result=$?
set -e
test "$result" = 124
dpkg --verify myhexeditor myhexeditor-cli myhexeditor-tui
apt-get install --reinstall --no-install-recommends -y "$packages_dir"/myhexeditor-cli_v*.deb "$packages_dir"/myhexeditor-tui_v*.deb "$packages_dir"/myhexeditor_v*.deb
apt-get purge -y myhexeditor myhexeditor-cli myhexeditor-tui
for command in myhexeditor myhexeditor-cli myhexeditor-tui; do
    test ! -e "/opt/myhexeditor/bin/$command"
    test ! -L "/usr/bin/$command"
done
test ! -e /usr/share/applications/myhexeditor.desktop
printf 'Clean install, dependency resolution, reinstall and purge passed\n'
