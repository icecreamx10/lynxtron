#!/usr/bin/env bash
# Run in the prepared ARM64 GTK 4.22 SDK; see README.md for dependency setup.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$repo"
out=${LYNXTRON_BUILD_DIR:-out/PublicGo}
mkdir -p "$out"
if [[ ! -f "$out/args.gn" ]]; then
  cp src/script/linux-public-port/args-go.gn "$out/args.gn"
fi
# Chromium's Rust GN rules use nightly features with this SDK's pinned rustc.
export RUSTC_BOOTSTRAP=1
export GN_ROOT_TARGET=//src
export GN_ROOT_PATTERN=//src:lynxtron_app
gn gen "$out" --root-target=//src --root-pattern=//src:lynxtron_app
ninja -C "$out" -j"${BUILD_JOBS:-6}" lynxtron_app
