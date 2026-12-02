#!/usr/bin/env bash
# Launch the source-built Go app inside the prepared Linux SDK.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$repo"
runtime=${LYNXTRON_BUILD_DIR:-$repo/out/PublicGo}/lynxtron
app=${1:-$repo/examples/lynxtron-go/dist/desktop}
if [[ $# -gt 0 ]]; then shift; fi
if [[ ! -x "$runtime" || ! -f "$app/main.js" ]]; then
  echo 'Build the Lynxtron runtime and Lynxtron Go first; see GO-BUILD.md.' >&2
  exit 1
fi
export LYNXTRON_LOCAL_ROOT="$repo"
# Projects install their JS dependencies but reuse this supplied runtime.
export LYNXTRON_SKIP_DOWNLOAD=1
exec "$repo/src/script/linux-public-port/run-xvfb.sh" "$runtime" "$app" "$@"
