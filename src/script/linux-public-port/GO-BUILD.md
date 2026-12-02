# Full Lynxtron / Go source build

This extends the standalone GTK gate. The Go frontend and native runtime are
separate builds. A successful frontend build does not establish a working
Lynxtron executable.

## Prepared environment

The source checkout is the isolated public port in the ARM64 Lima VM. The
`lynx-public-port-20261202` container uses Ubuntu 26.04.1 and GTK 4.22.4; the
VM itself runs Ubuntu 22.04. Build dependencies include Clang/LLD/clang-format 21, Rust
1.93.1, bindgen 0.72.1, GTK4, libepoxy, libdbusmenu-glib, libXss and libdbus.
Apply `patches/chromium-rust-allocator-v2.patch` with `patch -d build -p1`.
This is Chromium's upstream allocator compatibility fix from commit
[`8641acb2be1575bccc49f2b9ee19aa8d6ec1154f`](https://chromium.googlesource.com/chromium/src/build/+/8641acb2be1575bccc49f2b9ee19aa8d6ec1154f),
which provides the function-form allocation-failure policy required by newer
Rust standard libraries when C++ drives the final link.
The compiler and its libraries must be installed in a writable container layer,
not over a read-only `/usr/lib/llvm-21` mount. `clang-format` must be on PATH:
without it, config generation accumulates whitespace in `compile_options.h`
and repeatedly invalidates native objects. Two consecutive generations were
checked to preserve both bytes and mtimes after installing the formatter.

`go-dependencies.json` supplements the standalone dependency record. Small
Chromium tools directories are pinned Gitiles archives, not a complete tools
Git checkout. Apply the existing `src/patches/tools` and `src/patches/url`
patches to their matching sources. Node's `test/cctest` directory and V8's
`test/torque` directory are also needed during generation, even for the app
build; broken links to a deleted original checkout are not valid source inputs.
Apply `patches/node-gn-root-filter.patch` to Node so its configuration query
uses the same app-only GN graph as generation. `build-go.sh` supplies the
matching filter; other Node builds retain their default behavior.
Node is pinned to `c9ff1aecf268802fc29272c93aaa4b0691c7c6d8`, V8 to
`fdb12b460f148895f6af2ff0e0d870ff8889f154`.
The recovered Node cache contained unrelated startup timing/cache experiments.
`src/node_builtins.cc`, `src/node_realm.cc`, `src/api/environment.cc` and
`src/api/embed_helpers.cc` were restored from that public Node pin with the
matching patches in `src/patches/node/.patches` reapplied. Their old diagnostic
variants are preserved in the local validation evidence, not linked into Go.

The prepared `build/config/gclient_args.gni` declares `build_with_chromium` with
a false default; `args-go.gn` explicitly enables it. This lets the standalone
GTK gate retain its original mode. The normal Lynxtron dependency setup instead
writes `build_with_chromium=true` directly. The standalone default must not be
used for the full Chromium base/V8/Node build.

The source-only VM checkout has no root Git metadata. Its generated
`build/util/LASTCHANGE` and `.committime` use public Lynxtron base
`e59865f75edeb791d0b24c74c91ed0b8dded3cf1` / `1788428649`; they do not use a
fabricated zero timestamp.

Build tool npm dependencies are installed from `src/package.json`'s
`devDependencies` into `validation/build-tools`, with `src/node_modules`
linked to that install. Link `@lynx-js/lynxtron` inside that install back to
`src/packages/lynxtron`, preserving the local workspace type declarations. The
default-app package has a separate install in
`validation/default-app-tools`. Their installed locks are retained as evidence.
This avoids interpreting Yarn workspace protocol declarations with npm.
For Lynx core JS, `buildtools/corepack/pnpm/pnpm` selects pnpm 7.33.6; install
the frozen Lynx lockfile with `--filter @lynx-js/lynx-core... --ignore-scripts`
before invoking the native build. Run the normal dependency generation hooks
`tools/feature_count/generate_feature_count.py` and
`tools/error_code/gen_error_code.py` from `lynx/` to provide the core JS
feature/error tables. This is separate from Go's pnpm 10 install.

```sh
src/script/linux-public-port/build-go.sh
```

## Go and editor

The independent examples checkout is `examples/`, based on public
`lynx-community/lynxtron-examples` commit
`3848754525a06ced6e3a315c6d9b42e14d9c8002`. Install its frozen pnpm lockfile
with Node 22.18.0 / pnpm 10.15.1. The pinned GTK4 Scintilla community port is
built with environment-provided `CXXFLAGS` so its Makefile can append includes:

```sh
cd third_party/gtk4scintilla
CXXFLAGS='-fPIC -DGTK -include cstdint' make all -j4
```

Then in `examples/lynxtron-go`:

```sh
GTK4_SCINTILLA_ROOT=/absolute/path/to/third_party/gtk4scintilla npm run build
npm run prepare:runtime-deps -- --dependencies-only
npm run verify:resources
npm test
npm run typecheck
```

The dependencies-only staging mode does not download a published Linux runtime
or produce an installer. Supply the source-built executable explicitly. It
stages the Scintilla shared library and licenses alongside the native module.

Use `run-xvfb.sh` for the current Xvfb/Mesa preview. It selects GLX for this VM
and clears the obsolete full-redraw workaround. Physical GPUs, Wayland,
notifications and packaged distribution compatibility need separate acceptance.
The recovered build list referenced a missing Linux notification bridge; the
public notification service has no Linux implementation wired in, so that stale
source-list entry is removed rather than claiming notification support.

## Acceptance flow

Artifact: the freshly built Go `dist/desktop` distribution, including its host,
preload, Lynx bundle, native Scintilla module and staged dependency closure.
Runtime: `out/PublicGo/lynxtron` from this public-baseline source build. The
portable Go UI and service logic is retained; the GTK native editor, window and
menu integration are adapted. Linux installer publication, CEF, native Wayland
and hardware-GPU testing are deferred.

Launch from the prepared SDK with its X11 display available:

```sh
tini -s -- dbus-run-session -- src/script/linux-public-port/run-go.sh
```

Use a terminal/PTY for the native app. Install `tini` when the SDK container
was created without `--init`; it reaps adopted children during shutdown.
The acceptance harness uses `script -e -q -f` around the D-Bus command, under
`tini -s`, and records its exit status.

The wrapper accepts another Go `dist/desktop` directory as its first argument.
`LYNXTRON_BUILD_DIR` selects another native output directory. It selects the
VM-specific GLX presentation wrapper and tells Go which source runtime package
to use when launching child showcases.
It also sets the package's `LYNXTRON_SKIP_DOWNLOAD=1` option for child project
dependency installs, since this launcher supplies the runtime itself.

The required golden flow is: open Go, type into the native editor, save and
restore the edit, resize the window, open/close gallery overlays, run and stop
a showcase, observe a representative failure, then close without a hung
process. Build and unit-test success alone do not satisfy this gate.
