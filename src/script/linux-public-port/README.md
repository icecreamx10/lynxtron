# Lynxtron Linux GTK4 Windowed Port — Guide & Status

This directory documents the **Linux GTK4 windowed mode** port built on public upstream baselines (`lynx`, `lynxtron`, and `lynxtron-examples`), including how to build and run it, what has been implemented and verified, and what remains out of scope.

---

## 1. Branches & Public Baselines

All three repositories are branched directly from public upstream commits with modular, reviewable commit histories:

| Repository | Experimental Branch | Public Upstream Base | Role |
| --- | --- | --- | --- |
| `lynx` | [`icecreamx10/lynx@experimental/linux-gtk4-host`](https://github.com/icecreamx10/lynx/tree/experimental/linux-gtk4-host) | `8c4c424` | GTK4 `LynxView` host, Skity GL/software surface, overlay compositor, Fontconfig, opt-in Node/V8 loop |
| `lynxtron` | [`icecreamx10/lynxtron@experimental/linux-gtk4-window`](https://github.com/icecreamx10/lynxtron/tree/experimental/linux-gtk4-window) | `e59865f` | GTK4 `NativeWindow`, desktop APIs (Menu/Dialog/Clipboard/Screen/PowerMonitor/Shell/Notification/Tray), build recipes |
| `lynxtron-examples` | [`icecreamx10/lynxtron-examples@experimental/linux-gtk4-go`](https://github.com/icecreamx10/lynxtron-examples/tree/experimental/linux-gtk4-go) | `3848754` | GTK4 Scintilla native editor extension, Lynxtron Go Linux staging/runtime resolution, `linux-arm64` release platform support |

---

## 2. How to Build & Run

### 2.1 Environment Prerequisites

Validated environment: **Ubuntu 26.04.1 SDK container (ARM64) on Linux 5.15+**, with:

- **System libraries (pkg-config)**: `gtk4 >= 4.22`, `gio-unix-2.0`, `epoxy`, `x11`, `xscrnsaver`, `fontconfig`, `freetype2`, `dbus-1`
  - Note: `libdbusmenu-glib` is **not** required (Tray uses pure GIO/GDBus).
- **Toolchains**: Clang / LLD / `clang-format` 21, Rust 1.93+ & `bindgen` 0.72+, Python 3, `gn`, `ninja`, CMake
- **Node / JS**: Node 22.18+ (`pnpm` 10 for `lynxtron-examples`; `pnpm` 7.33 via `buildtools/corepack` for Lynx core JS)
- **Headless / VM display (optional)**: `xvfb`, `openbox`, `dbus-x11` (`dbus-run-session`), `x11vnc`, `websockify` + `novnc`, `tini`

### 2.2 Dependency Pins & Patches

Pinned dependency revisions live in [`dependencies.json`](dependencies.json) and [`go-dependencies.json`](go-dependencies.json). Four patches under [`patches/`](patches/) are applied to third-party checkouts before building:

1. `patches/chromium-rust-allocator-v2.patch` → apply in `build/` (Rust 1.93+ allocator compatibility)
2. `patches/node-gn-root-filter.patch` → apply in `third_party/node/` (aligns `generate_config_gypi.py` with app-only GN root filtering)
3. `patches/skity-cache.patch` → apply in `third_party/skity/` (Linux Skity compatibility deltas)
4. `patches/textra-linux.patch` → apply in Textra (shaping-cluster and bidirectional whitespace support)

See [`GO-BUILD.md`](GO-BUILD.md) for full SDK setup details (`gclient_args.gni`, `LASTCHANGE`, and `node_modules` setup).

### 2.3 Option A — Build & Run Standalone Lynx GTK4 Host (Smoke & Unit Tests)

From the `lynxtron` workspace root:

```sh
# 1. Build standalone GTK4 smoke binaries and unit tests into out/PublicGtk
src/script/linux-public-port/build.sh
ninja -C out/PublicGtk -j6 \
  lynx_gtk_smoke gtk_lifecycle_smoke gtk_task_runner_smoke \
  gtk_overlay_smoke gtk_fml_acceptance_tests skity_unit_test

# 2. Run unit & headless tests
out/PublicGtk/skity_unit_test
out/PublicGtk/gtk_fml_acceptance_tests
out/PublicGtk/gtk_task_runner_smoke

# 3. Run windowed smoke tests (GL or software)
LYNX_GTK_ENABLE_JS=1 dbus-run-session -- \
  out/PublicGtk/gtk_lifecycle_smoke validation/fixture/mvp.bundle third_party/icu/flutter/icudtl.dat gl

LYNX_GTK_ENABLE_JS=1 dbus-run-session -- \
  out/PublicGtk/gtk_overlay_smoke validation/fixture/mvp.bundle third_party/icu/flutter/icudtl.dat gl

# Launch an interactive Lynx bundle directly
LYNX_GTK_ENABLE_JS=1 src/script/linux-public-port/run.sh validation/fixture/mvp.bundle gl
```

### 2.4 Option B — Build Full Lynxtron Runtime (`out/PublicGo/lynxtron`)

```sh
# Builds the full V8/Node + Chromium base + GTK4 Lynxtron runtime binary
src/script/linux-public-port/build-go.sh

# Run any Lynxtron app directory (containing package.json + main.js)
dbus-run-session -- out/PublicGo/lynxtron /path/to/your-app
```

### 2.5 Option C — Build & Run Lynxtron Go (with GTK4 Scintilla)

1. Build the GTK4 Scintilla shared library (`libgtk4scintilla.so`):

   ```sh
   cd third_party/gtk4scintilla
   CXXFLAGS='-fPIC -DGTK -include cstdint' make all -j4
   ```

2. Build and verify Lynxtron Go in the `lynxtron-examples` checkout (`examples/lynxtron-go`):

   ```sh
   cd examples/lynxtron-go
   GTK4_SCINTILLA_ROOT=/abs/path/to/third_party/gtk4scintilla npm run build
   npm run prepare:runtime-deps -- --dependencies-only
   npm run verify:resources
   npm test
   npm run typecheck
   ```

3. Launch Lynxtron Go using the source-built runtime:

   ```sh
   dbus-run-session -- src/script/linux-public-port/run-go.sh
   ```

   *(If running in a container without `--init`, prefix with `tini -s --` so child processes are reaped cleanly on exit.)*

### 2.6 Headless / VM Live Preview (Xvfb + Openbox + noVNC)

On a headless Linux host or VM without a physical display:

```sh
# Start virtual X11 display, window manager, VNC, and noVNC
Xvfb :102 -screen 0 1280x800x24 -ac &
DISPLAY=:102 openbox &
x11vnc -display :102 -rfbport 5903 -listen 127.0.0.1 -forever -shared -nopw -noxdamage -noxfixes -bg
websockify --web /usr/share/novnc 0.0.0.0:6083 127.0.0.1:5903 &

# Launch Lynxtron Go on :102 (run-xvfb.sh sets GDK_DISABLE=egl for Mesa llvmpipe GLX stability)
DISPLAY=:102 dbus-run-session -- src/script/linux-public-port/run-go.sh
```

Then open `http://127.0.0.1:6083/vnc.html?autoconnect=true&resize=scale` in a browser.

> **Why `GDK_DISABLE=egl` in `run-xvfb.sh`?**
> Under Xvfb + Mesa `llvmpipe`, GTK4's EGL `GtkGLArea` presentation reproduces partial-redraw black strips on resize even in a standalone GTK test without Lynx. Selecting GLX via `GDK_DISABLE=egl` resolves it cleanly without `GSK_DEBUG=full-redraw`; this override is scoped only to `run-xvfb.sh`.

---

## 3. What Has Been Done (Implemented & Verified)

### 3.1 Lynx Engine & GTK4 Host (`lynx`)

- **Rendering & Presentation**:
  - `GtkSurface` supporting Skity OpenGL (`GtkGLArea` with shared display context, GPU fences, zero CPU readback, GLX/EGL/`dlsym` proc resolution) and software fallback (`GtkPicture`).
  - Transparent initial GL clear (`rgba(0,0,0,0)`) so dark/transparent windows never flash garbage before first paint.
  - `GtkCompositor` + `PlatformOverlayService` for `cover-view` overlay slices above embedded native views, with raster-thread GL resource retirement (`RetireProducerResources`).
  - Post-layout viewport synchronization via `GdkFrameClock::layout` (`g_signal_connect_after`), eliminating permanent 60Hz idle tick wakeups while keeping resize frames and native child views pixel-aligned.
- **Typography & Input**:
  - Linux Fontconfig Skity font manager (`font_manager_fontconfig_skity.{h,cc}`) with Latin/CJK font lookup.
  - Pointer, keyboard (preserving host WM shortcuts like `Alt+F4`/`Super`), clipboard, drag-and-drop, IME (`GtkIMContext`), and accessibility (`SemanticsMirror`) bridges.
- **Node / V8 Integration**:
  - Opt-in `lynx_use_node_js_thread` (defaults to `false` so standalone Lynx builds remain unaffected).
  - Thread-safe `MessageLoopNode` (marshaling libuv timer work via `uv_async_send`) and guarded `V8IsolateInstanceNodeImpl`.
- **Verified Tests**: `skity_unit_test` (4/4), `gtk_fml_acceptance_tests` (55/55), `gtk_task_runner_smoke`, `gtk_lifecycle_smoke` (20 cycles / 40 views in both software and GL), `gtk_overlay_smoke` (GL), `tools/js_tools/test_build.py` (3/3).

### 3.2 Lynxtron Shell & Desktop APIs (`lynxtron`)

- **`NativeWindow` (`native_window_gtk4_linux.cc`)**:
  - Multi-window lifecycle, show/hide, focus/active state, maximize/unmaximize, minimize/restore, fullscreen, modal transient parent, opacity, resizable/closable/decorated (`frame: false` + `BeginWindowMove`).
  - **`SetBackgroundColor` + Transparent Windows + Theme Sync**: per-window `GtkCssProvider` applying `backgroundColor` (or `transparent`), styling the window menu bar to match, and syncing `gtk-application-prefer-dark-theme` from luminance.
  - **`SetIcon`**: sets X11 `_NET_WM_ICON` from `NativeImage`.
  - **`autoHideMenuBar`**: `autoHideMenuBar` option, `setAutoHideMenuBar`/`isMenuBarAutoHide`/`isMenuBarVisible`, and `Alt`-tap toggle / `Esc` hide.
  - **X11 / EWMH Window Controls** (safe fallback on Wayland): `setPosition`/`getPosition`/`center`, `setAlwaysOnTop` (`_NET_WM_STATE_ABOVE`), `setSkipTaskbar` (`_NET_WM_STATE_SKIP_TASKBAR`), `setVisibleOnAllWorkspaces` (`_NET_WM_STATE_STICKY`), `flashFrame` (`_NET_WM_STATE_DEMANDS_ATTENTION`), and `maxWidth`/`maxHeight` (`XSetWMNormalHints` `PMaxSize` preserved across GTK layout passes).
  - **`SetProgressBar`**: emits `com.canonical.Unity.LauncherEntry.Update` D-Bus signals (supported by GNOME/Ubuntu/KDE/Cinnamon docks) and clears progress on window close.
- **Desktop Modules**:
  - **`Menu`**: `GtkPopoverMenuBar` application menus, `GtkPopoverMenu` context menus, check/radio items, dynamic rebuild, keyboard accelerators.
  - **`Dialog`**: synchronous & asynchronous Open/Save file dialogs (`GtkFileChooserNative`), MessageBox, and ErrorBox.
  - **`Clipboard`**: Text, HTML, Image, `AvailableFormats`, `Clear`, `Write` (feature-parity with macOS/Windows `api_clipboard.cc`).
  - **`Screen`**: multi-monitor enumeration, DPI scale, `GetDisplayNearestWindow`, X11 cursor position and idle time (`XScreenSaver`).
  - **`PowerMonitor`**: UPower (`on-battery`/`on-ac`), systemd-logind (`suspend`/`resume`/`shutdown`), and `org.freedesktop.ScreenSaver` / `org.gnome.ScreenSaver` (`lock-screen`/`unlock-screen` with deduplication).
  - **`Shell`**: `openExternal`, `openPath`, `showItemInFolder` (FileManager1 D-Bus / fallback), `trashItem`, `beep`.
  - **`App`**: POSIX single-instance lock (`second-instance`), default protocol handler registration, XDG autostart login items, recent documents, About panel, file icon loading.
  - **`Notification`**: pure GDBus `org.freedesktop.Notifications` bridge supporting `Notify` (`urgency`, `silent`, `image-data`, `tag` replacement, action buttons), `CloseNotification`, and `show`/`click`/`action`/`close`/`failed` events.
  - **`Tray`**: pure GDBus `org.kde.StatusNotifierItem` + `com.canonical.dbusmenu` implementation (network-order ARGB `IconPixmap`, `ToolTip`, `Title`, watcher auto-re-registration, menu item activation, plus GTK4 `PopUpContextMenu` fallback).
  - **Runtime Teardown**: `LynxNodeModule::OnRuntimeDetach` emits Node `process.exit` inside a safe V8/Context scope before freeing the environment so child processes and extension hosts terminate cleanly on window close.

### 3.3 Lynxtron Go (`lynxtron-examples`)

- GTK4 Scintilla native view (`scintilla_view_linux.cc`) and thread-safe UI dispatch (`gtk_editor_dispatch.h`) verified under ASAN+UBSAN, TSAN, and Linux GTK 4.22.4.
- Linux native runtime resolution & dependency-only staging (`prepare-runtime-deps.js`, `preload-lynxtron-runtime.ts`), plus `linux-arm64` release platform support (`scripts/release-platform.cjs`).
- **End-to-end verified in VM**: Welcome modal editor suppression → 4 aligned dark-theme Scintilla panes → 4-size live resize (`1000×700` → `1200×800` → `980×720` → `1150×740`) → clicking **Run** launches `Hello, Lynxtron!` child app → closing main window cleanly exits all processes (`0` live leftovers).

---

## 4. What Has NOT Been Done (Known Gaps & Deferred Items)

### 4.1 Unimplemented / Partial Platform APIs

- **`vibrancy` / backdrop blur**: No cross-DE Linux blur protocol; remains a no-op.
- **`titleBarStyle: 'hiddenInset'`**: macOS-specific inset traffic lights are not emulated on Linux (use `frame: false` with custom JS window controls if custom chrome is desired).
- **`NativeImage.createThumbnailFromPath`**: Returns a rejected promise on Linux (macOS QuickLook equivalent not implemented).
- **`app.setBadgeCount` / `app.showEmojiPanel` / `app.getVersion` from binary metadata**: Not implemented on Linux (`GetExecutableFileVersion` returns empty).
- **`PowerMonitor` thermal state (`getCurrentThermalState`)**: Not wired on Linux.
- **CEF examples**: Out of scope for this port.

### 4.2 Wayland vs X11 Protocol Constraints

- On **X11 / XWayland**, `setPosition`/`getPosition`/`center`, `setAlwaysOnTop`, `setSkipTaskbar`, `setVisibleOnAllWorkspaces`, `flashFrame`, `maxWidth`/`maxHeight`, `setIcon` (`_NET_WM_ICON`), and `screen.getCursorScreenPoint` / idle time are implemented and verified.
- On **native Wayland**, the Wayland toplevel protocol intentionally disallows client-driven absolute positioning, global cursor polling, and several EWMH window flags; those calls gracefully degrade without crashing.

### 4.3 Testing, Hardware & Packaging Still Needed Before Release

- **Physical GPU & Native Wayland**: All runtime tests so far ran inside an ARM64 Lima VM with Xvfb + Openbox + Mesa `llvmpipe` (GLX). Hardware GPU drivers (Intel/AMD/NVIDIA) and native Wayland compositors (GNOME Mutter, KDE KWin, wlroots) have not been tested yet.
- **Linux `x64` & Packaging**: Only ARM64 source builds have been compiled and tested; `x64` builds, prebuilt runtime distribution artifacts, and Linux installers (`.deb` / `.AppImage` / `.rpm`) are deferred.
- **Full IME & Accessibility Acceptance**: `GtkIMContext` and `SemanticsMirror` are integrated, but full CJK IME candidate-window placement (Fcitx5/IBus) and screen-reader (Orca / AT-SPI) acceptance testing remain open.
- **Cross-platform Regression CI**: macOS and Windows build guards were cleaned up by inspection, but full macOS/Windows CI builds against these commits have not been run yet.
- **Lynxtron Go Frontend Polish** (app-level, outside `lynxtron` runtime): `Outputs.tsx` still displays `⌘R` on Linux, and Scintilla Linux syntax/line-spacing constants can be further tuned to match macOS (`scintilla_view.mm`).

---

## 5. Additional References

- [`GO-BUILD.md`](GO-BUILD.md) — Detailed VM SDK container & third-party dependency setup notes
- [`VALIDATION.md`](VALIDATION.md) — Initial standalone GTK4 host gate notes
- [`GO-VALIDATION.md`](GO-VALIDATION.md) — Initial Lynxtron Go acceptance notes
