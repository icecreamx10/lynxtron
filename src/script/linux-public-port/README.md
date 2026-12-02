# Linux public baseline port

This work ports recoverable Linux changes onto public source. It does **not**
recreate the missing local Lynx commit `70abf4e9`.

## Source identity

- Lynxtron base: `e59865f75edeb791d0b24c74c91ed0b8dded3cf1`.
- Public Lynx base: `8c4c424e3ae157ab6d7b6aa919710642b3213d73`, pinned by
  that Lynxtron revision's `src/dependencies/DEPS.lynx`.
- Recovered engine overlay: 97 hash-verified manifest entries, plus supporting
  Linux/GTK sources recovered from the VM source cache. Recovered sources still require port validation.
- Existing Lynxtron patches 0001–0006 and 0008 were applied before recovery.
  The macOS hybrid-composition patch 0007 does not apply to this public base and
  is not part of this Linux gate.
- Textra: public `14a7c148b59fc44505a9e871c6f90eeeed065054` plus recovered
  shaping-cluster API and implementation.

## First gate

Build the standalone **Lynx GTK host**, load a real Lynx bundle and verify a
visible frame, input and window teardown. This gate does not establish that
Lynxtron Go or all desktop APIs are operational.

The isolated VM checkout is
`<checkout-dir>`.
It uses the existing local `lynxtron-gtk422-sdk:m1` image (GTK 4.22.4), ARM64
Clang 21 and Skity. The source and output directories are separate from the old
recovery and build caches. Vendor **sources** and toolchains are reused; the
window executable is newly compiled.

Generation command in the checkout/container:

```sh
gn gen out/PublicGtk \
  --root-target=//lynx/platform/linux/gtk \
  '--root-pattern=//lynx/platform/linux/gtk:*'
ninja -C out/PublicGtk -j6 lynx_gtk_smoke gtk_lifecycle_smoke gtk_task_runner_smoke skity_unit_test
```

`port-gtk-args.gn` is the argument template. `port-dependencies.json` lists the
initial fetched dependencies; further build dependency provenance and final
validation results are recorded separately as the port progresses.

Runtime checks use isolated Xvfb display `:102`, Openbox and noVNC port 6083.
OpenGL runs on Mesa llvmpipe inside this VM; this is not physical-GPU acceptance.

## Incomplete work

The Lynxtron GTK shell files are staged for subsequent integration. Recovering
an old file is not evidence that it compiles or retains all later fixes.
Other-platform regression, packaging, native Wayland/IME/accessibility and the
full desktop milestone suite are outside this first compilation/window gate.

## Dependency overlays

`patches/textra-linux.patch` applies to Textra `14a7c148...` and preserves the
recovered shaping-cluster and bidirectional whitespace changes.
`patches/skity-cache.patch` records the source delta of the VM Skity cache against
public `d68693d19457fed75ceb8584a66417361e9cc00c`. It also contains pre-existing
Darwin/Metal changes from that cache; those changes were not validated here.
Generated Skity GN files and dependency symlinks are not part of this patch.
The patches are local recovery evidence, not an upstream-ready change set.

The dependency list records revisions used by this build. Preparing a completely
clean machine still requires the SDK image, compiler, Node/GN tools, generated
layout/symlinks and dependencies described in the VM build record; `build.sh`
is the rebuild entry point for the prepared checkout, not a turnkey installer.

## Virtual-machine preview

The preview container shares X11's Unix socket and host IPC with Xvfb. Using
only TCP display forwarding produced a black surface in this environment.
A standalone GtkGLArea reproduces partial redraw and resize corruption with
the current Xvfb/Mesa EGL backend. `run-xvfb.sh` selects GLX for this VM only
(`GDK_DISABLE=egl`) and unsets the earlier `GSK_DEBUG=full-redraw` workaround.
Five alternating window sizes, input updates and 20 create/destroy cycles passed
with GLX. This environment override is not a shipped Linux backend policy.
GTK documents these diagnostic controls at <https://docs.gtk.org/gtk4/running.html>.

```sh
LYNX_GTK_ENABLE_JS=1 src/script/linux-public-port/run-xvfb.sh \
  src/script/linux-public-port/run.sh validation/fixture/mvp.bundle gl
```

Preview: <http://127.0.0.1:6083/vnc.html?autoconnect=true&resize=scale>.
The isolated preview services are `Xvfb :102`, Openbox, x11vnc on 5903 and
websockify/noVNC on 6083. The runtime container is
`lynx-public-preview-20261202`; the build container is
`lynx-public-port-20261202`.

## Full Lynxtron Go gate

The complete GTK4 Go desktop distribution is now running in the build container
on the same noVNC display. See [GO-BUILD.md](GO-BUILD.md) for build/launch setup
and [GO-VALIDATION.md](GO-VALIDATION.md) for the accepted flow and limitations.
