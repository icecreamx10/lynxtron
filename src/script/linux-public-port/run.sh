#!/usr/bin/env bash
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$repo"
if [[ $# -lt 1 || $# -gt 2 ]]; then
  echo 'Usage: run.sh bundle [software|gl]' >&2
  exit 2
fi
mode=${2:-gl}
case "$mode" in software|gl) ;; *) echo "Invalid renderer: $mode" >&2; exit 2;; esac
out=${LYNX_GTK_BUILD_DIR:-out/PublicGtk}
export GDK_BACKEND=${GDK_BACKEND:-x11}
export GSK_RENDERER=${GSK_RENDERER:-gl}
export LYNX_GTK_ENABLE_JS=1
exec "$out/lynx_gtk_smoke" "$1" third_party/icu/flutter/icudtl.dat "$mode"
