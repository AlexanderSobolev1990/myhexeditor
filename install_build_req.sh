#!/usr/bin/env bash
set -euo pipefail
packages=(build-essential cmake pkg-config libssl-dev libcapstone-dev libboost-dev)
case "${1:---all}" in
    --all) packages+=(qtbase5-dev libncurses-dev python3 clang-format-16 xvfb xdotool lintian dpkg-dev fakeroot desktop-file-utils) ;;
    --headless) packages+=(libncurses-dev python3) ;;
    --cli-only) packages+=(python3) ;;
    *) printf '%s\n' 'Usage: ./install_build_req.sh [--all|--headless|--cli-only]' >&2; exit 2 ;;
esac
if ((EUID == 0)); then apt-get install --no-install-recommends "${packages[@]}"; else sudo apt-get install --no-install-recommends "${packages[@]}"; fi
