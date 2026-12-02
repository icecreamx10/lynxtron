# Linux Lynxtron Go acceptance — 2026-12-02

This gate runs the complete Go desktop distribution on the public-baseline
GTK4 port. It does not cover every gallery showcase or every Linux platform API.

## Build identity

- Lynxtron public base: `e59865f75edeb791d0b24c74c91ed0b8dded3cf1`.
- Lynx public base: `8c4c424e3ae157ab6d7b6aa919710642b3213d73`;
  recovered GTK engine checkpoint: `f7332a4da5619b3b38f7c263f6468a1adc15812f`.
- Accepted engine commit: `44f2edf75f5b22a0a38b83b7902276ba46a93305`.
- Accepted examples commit: `0ed4126f617723ca43735ec05ea7f31334d32db5`.
- Examples public base: `3848754525a06ced6e3a315c6d9b42e14d9c8002`.
- Native executable: `out/PublicGo/lynxtron`, V8/Node, GTK 4.22.4, Skity GL.
- App: `examples/lynxtron-go/dist/desktop`, Go package 0.1.18; public
  Lynx header/package dependency 0.0.28. The executable is the source build,
  not a downloaded 0.0.28 runtime. Its UI version string is a build placeholder.
- ARM64 Lima VM on Ubuntu 22.04; Ubuntu 26.04.1 SDK container with X11/Xvfb
  `:102`, Openbox and Mesa llvmpipe. This is not physical-GPU acceptance.
- Runtime environment and dependency pins: `GO-BUILD.md`, `go-dependencies.json`.

## Observed checks

| Check | Result |
| --- | --- |
| Complete native build/link | PASS, `go-native-accepted.exit` = 0 |
| Runtime shared libraries | PASS, no missing libraries |
| Scintilla extension symbols | PASS, all 104 required Lynx/N-API symbols exported |
| Go production frontend build | PASS |
| Go unit tests / typecheck | PASS, 326 tests; 2 skipped; typecheck passed |
| Staged resources | PASS, native module, shared library, licenses, app resources and dependency closure |
| Missing editor library rejection | PASS, staging fails explicitly; library restored and positive check passed |
| GTK editor dispatch shutdown | PASS, queued shutdown, late rejection and host isolation |
| Menu insertion/removal | PASS, runtime assertions and exit 0 |
| Actual Go main window | PASS, four native Scintilla editors visible |
| Native keyboard editing and save | PASS, typed comment visible and saved to project `App.tsx` |
| Gallery open / return | PASS, editors suppressed under gallery, restored with edited text |
| Resize settled frame | PASS, four timed sizes; details below |
| Dependency-install failure handling | PASS, timeout shown in console, Run restored, child exited |
| Source rebuild and showcase launch | PASS, Run rebuilt edited source and opened Hello Lynxtron using this native executable |
| Stop and child cleanup | PASS, launched showcase exited and Run became available |
| Restart persistence and clean exit | PASS, saved comment and four editors restored; main window close returned 0 |
| Close during dependency installation | PASS after preload teardown fix; main process, extension host and npm process all reaped |

The first two npm install attempts exceeded Go's existing 300-second timeout while
fetching public-registry dependencies (the second fetched the tasm archive near
the timeout). The third attempt completed and built/launched the edited source. The timeout and cleanup were observed;
the expectation was not weakened. The SDK's npm `prefer-offline` option was then
enabled to reuse downloaded metadata/packages on retry. The launcher sets
`LYNXTRON_SKIP_DOWNLOAD=1` because the native runtime is supplied separately.

## Shutdown regression

Closing Go while npm was installing originally left npm running: freeing the
embedded Node environment did not emit its synchronous `process.exit` event.
`LynxNodeModule::OnRuntimeDetach` now emits it in the Node context before freeing
the environment, so existing preload disposal aborts installation and stops the
extension host. After rebuilding, an actual Run was interrupted by closing the
main window: Go PID 80555, extension host 80602 and npm 80623 were all gone,
with app exit code 0. See `go-active-exit.json` and `go-active-exit.log`.

The SDK container uses `sleep infinity` as PID 1, which does not reap adopted
children. The acceptance launcher therefore runs under `tini -s`; fresh runtime
containers should use `docker run --init`. This is separate from the application
cleanup fix: the pre-fix npm was still running, not merely a zombie.

## Repaint and resize

A native GtkGLArea probe reproduced the persistent EGL black strip without Lynx.
The VM-only `run-xvfb.sh` selects GLX using `GDK_DISABLE=egl`; it does not enable
`GSK_DEBUG=full-redraw` or change the product-wide graphics backend.

The standalone gate passed five sizes, counter updates and 20 lifecycle cycles.
Full Go was additionally sampled at 1000×700, 1200×800, 980×720 and 1180×780.
Enlargement samples at 0.1 seconds could still show the old surface extent;
the timed runs showed complete frames by 0.3 seconds and stayed complete through
5 seconds. An earlier single 1-second sample also caught an unfinished frame
and subsequently recovered without input. This establishes no persistent black
strip in the tested VM; it is not a claim of instantaneous resize or GPU latency.

## Evidence and limits

Local evidence is in `validation/`, outside source commits: build logs,
`go-extension-symbols.json`, `go-menu-runtime.log`, `go-source-sync.json`,
`go-sdk-versions.txt`, `go-runtime-first.log`, `go-preload.log`,
`go-exit-build.log` / `.exit` (final rebuild), `go-active-exit.json`, screenshots `go-main.png`, `go-edit.png`,
`go-gallery.png`, `go-gallery-return.png`, `go-hello-running.png`,
`go-stopped.png`, `go-persistence.png`, and `go-resize-timing.json` with frames.
The actual launch uses a PTY and D-Bus session through `launch-go-preview.sh`.

CEF examples, native Wayland, hardware GPUs, IME composition, complete
accessibility, Linux x64, installers and macOS/Windows regressions are not
accepted by this gate. Native GTK editor widgets are suppressed under Go
modals/gallery; full hybrid overlay composition is not implemented.
