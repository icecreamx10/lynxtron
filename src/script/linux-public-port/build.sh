#!/usr/bin/env bash
# Run inside the GTK 4.22 SDK with public/recovered sources and deps prepared.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$repo"
out=${LYNX_GTK_BUILD_DIR:-out/PublicGtk}
mkdir -p "$out"
if [[ ! -f "$out/args.gn" ]]; then
  cp src/script/linux-public-port/args.gn "$out/args.gn"
fi
gn gen "$out" --root-target=//lynx/platform/linux/gtk \
  '--root-pattern=//lynx/platform/linux/gtk:*'
ninja -C "$out" -j"${BUILD_JOBS:-6}" \
  lynx_gtk_smoke gtk_lifecycle_smoke gtk_task_runner_smoke skity_unit_test
