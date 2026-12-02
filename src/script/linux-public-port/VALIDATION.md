# Linux public-baseline port — first window gate

Validated locally on 2026-12-02. The standalone **Lynx GTK4 host** builds from
the public Lynx baseline and displays an interactive Lynx bundle. This does not
establish that the full Lynxtron executable or Lynxtron Go builds/runs.

## Source and environment

- Public Lynx base: `8c4c424e3ae157ab6d7b6aa919710642b3213d73`.
- Engine port: `f7332a4da5619b3b38f7c263f6468a1adc15812f`.
- Lynxtron base: `e59865f75edeb791d0b24c74c91ed0b8dded3cf1`.
- Recovered shell checkpoint: `3c716a2` (not compiled in this gate).
- ARM64 Lima VM, Ubuntu 22.04, Linux `5.15.0-198-generic`.
- SDK image `lynxtron-gtk422-sdk:m1`, image ID
  `sha256:eb6d79dd4762d60a3047998c6ad55247783383b60d6297075366598b704a5fe6`.
- GTK 4.22.4, libepoxy 1.5.10, Clang 21, QuickJS, Skity.
- X11/Xvfb `:102`, Openbox, Mesa llvmpipe (LLVM 21.1.8).
- Engine source was newly compiled into `out/PublicGtk`; vendor sources and
  installed toolchains were reused. This is not hardware-GPU acceptance.
- The VM retains two formatting-only cache variants of `compile_options.h`
  and `lynx_config_decoder.h`; the host commit restores their public formatting.

## Results

| Check | Observed result |
| --- | --- |
| Compile/link `lynx_gtk_smoke` | PASS, ARM64 executable |
| Software first frame | PASS, actual Lynx bundle displayed |
| Skity GL first frame | PASS; host reports shared texture, GPU fences, `cpu_readback=0` |
| Click handler / React state | PASS, visible counter 0 → 2 |
| Keyboard input | PASS, visible `Linux port` text |
| Latin/CJK font lookup | PASS |
| Window close | PASS, process exit 0 and `GTK4_CLOSED PASS` |
| Software lifecycle | PASS, 20 cycles / 40 views, exit 0 |
| GL lifecycle | PASS, 20 cycles / 40 views, exit 0 |
| Delayed-task cleanup | PASS, exit 0 |
| Skity software canvas tests | PASS, 4 tests, exit 0 |
| GTK partial redraw in this VM | PASS with VM-only GLX selection; no full-redraw workaround |
| GL resize across five sizes | PASS, full frame and click updates at each size |

Lifecycle coverage includes two concurrent views, detach/reparent, hide/show,
window replacement and view destruction, including calls from the wrong thread
being rejected. It is not a complete Linux API, accessibility, IME or gesture suite.

Resize tracing confirmed both the produced texture and GTK viewport become
960×720. A standalone native GtkGLArea reproduced the black strip, isolating the
defect to this VM's EGL presentation path. Selecting GLX with `GDK_DISABLE=egl`
resolved it without engine changes or `GSK_DEBUG=full-redraw`. The VM wrapper
`run-xvfb.sh` scopes this choice to preview/testing. Five sizes (720×600, 960×720,
640×480, 980×700, 720×600) passed corner-pixel checks and click updates; GL
lifecycle passed 20 cycles/40 views again. Producer readback and tracing were
diagnostic only and reverted before the accepted build.

## Reproduce in the prepared VM

The checkout is `<checkout-dir>`.
The build container is `lynx-public-port-20261202`, and the runtime container
with the X11 socket and shared IPC is `lynx-public-preview-20261202`.

```sh
sudo docker exec lynx-public-port-20261202 \
  ninja -C out/PublicGtk -j6 \
  lynx_gtk_smoke gtk_lifecycle_smoke gtk_task_runner_smoke skity_unit_test

sudo docker exec -e GSK_RENDERER=gl -e GDK_DISABLE=egl \
  lynx-public-preview-20261202 \
  dbus-run-session -- out/PublicGtk/lynx_gtk_smoke \
  validation/fixture/mvp.bundle third_party/icu/flutter/icudtl.dat gl
```

For lifecycle tests substitute `gtk_lifecycle_smoke`; omit the final `gl` to
exercise software rendering. The runtime container sets `LYNX_GTK_ENABLE_JS=1`.
The legacy fixture bundle is preserved byte-for-byte, rather than rebuilt from
the adjacent working fixture sources. Those sources include a later animation
variant and are not asserted to reproduce `mvp.bundle` exactly.

- `mvp.bundle` SHA-256:
  `66354f6a58476ca087492571343cbd37be151cd1695aacb08096de49a0c52d80`.
- Final `lynx_gtk_smoke` SHA-256:
  `94965a7a93f21fe2574934c5afcf96fc8a53022fc562996b424e62c537dd705e`.

Preview: <http://127.0.0.1:6083/vnc.html?autoconnect=true&resize=scale>.
The standalone acceptance screenshot records counter 2 and keyboard input.
The live preview now hosts the full Go app; see [GO-VALIDATION.md](GO-VALIDATION.md).

## Evidence and recovery

Local evidence lives in this checkout's `validation/`: `results.json`,
`final-preview.png`, `final-preview.log`, `final-lifecycle-{software,gl}.log`,
`final-{task-runner,skity}.log`, their exit-code files, compile logs and resize
screenshots/traces. Evidence is intentionally outside the source commits.

The engine commit is the authoritative committed file set. `dependencies.json` and `patches/` preserve
public dependency pins plus recovered Textra and Skity deltas.

A sibling `linux-public-port-backup-20261202` directory contains independent
source/Git archives and evidence. The engine is a shallow checkout; use its
Git archive (which retains `.git/shallow`) or source snapshot for restoration.
A plain Git bundle from this shallow history was not independently cloneable.
Restoration from the Git archive was checked by `git fsck --full` and a fresh
checkout of `f7332a4`.

The subsequent full shell and Go gate is recorded in
[GO-VALIDATION.md](GO-VALIDATION.md). Native Wayland, packaged runtimes, physical GPUs and other-platform
regressions remain outside this gate.
