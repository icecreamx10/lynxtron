#!/usr/bin/env bash
# Xvfb/Mesa compatibility for this VM, not a product-wide graphics override.
set -euo pipefail
export GDK_BACKEND=x11
export LIBGL_ALWAYS_SOFTWARE=1
# EGL + this Xvfb server reproduces partial redraw/resize corruption even in a
# standalone GtkGLArea. GLX preserves partial redraw and the resized surface.
export GDK_DISABLE="${GDK_DISABLE:+$GDK_DISABLE:}egl"
export GSK_RENDERER=gl
unset GSK_DEBUG
if [[ $# -eq 0 ]]; then
  echo 'Usage: run-xvfb.sh executable [args...]' >&2
  exit 2
fi
exec "$@"
