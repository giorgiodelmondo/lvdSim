# Building on macOS

**State: preview.** The maintainer has no Mac. The macOS build is made and tested only by the workflow
[`.github/workflows/macos.yml`](../.github/workflows/macos.yml) on the machines of GitHub (Apple silicon, macOS 15). Nobody has used the program by
hand on a Mac yet; reports are welcome. Intel Macs are not covered.

The test suite of the kernel, all tests of lvdsim and the test of the package pass there. The machines of GitHub gave no Metal device to the window of
the package test, which was drawn with QPainter: the GPU renderer in a window is not tested on macOS.

The workflow is the reference for every step below. It is started by hand (Actions > macos > Run workflow, or
`gh workflow run macos.yml -f kernel_ref=lvdsim`) and by a version tag, and has three jobs:

| Job | What it does | Artifact |
|---|---|---|
| kernel test suite | debug build of the kernel, `make check` | `kernel-suite` (output of the tests) |
| build, test, package | release build of the kernel, lvdsim with the GUI, all its tests, the package | `package` (`.tar.xz`, `.dmg`) |
| try the package | unpacks it on another machine without Homebrew, simulates a mixed VHDL and SystemVerilog design, saves two pictures of the GUI | `pictures` |

## 1. Packages

Xcode command line tools, [Homebrew](https://brew.sh/), and:

    brew install llvm automake libffi pkgconf zstd readline tcl-tk@8 cmake ninja xz
    brew install check          # only for the test suite of the kernel

Qt 6.8 or newer with the module *Qt Shader Tools*, from the Qt installer. Below, `QT_DIR` is its folder `6.x.y/macos`.

## 2. Kernel

    sh kernel/build/fetch-nvc.sh
    cd kernel/nvc && ./autogen.sh && mkdir build && cd build
    export PKG_CONFIG_PATH="$(brew --prefix tcl-tk@8)/lib/pkgconfig:$(brew --prefix libffi)/lib/pkgconfig"
    ../configure --enable-tcl --with-llvm="$(brew --prefix llvm)/bin/llvm-config" \
        CPPFLAGS="-I$(brew --prefix readline)/include" LDFLAGS="-L$(brew --prefix readline)/lib"
    make -j "$(sysctl -n hw.logicalcpu)"

GNU readline is needed: the library of that name in macOS is another one, and the GUI depends on how the shell prints its prompt.

## 3. lvdsim

    cmake --preset macos-release -DLVDSIM_BUILD_GUI=ON -DCMAKE_PREFIX_PATH="$QT_DIR"
    cmake --build --preset macos-release
    export LVDSIM_NVC="$PWD/kernel/nvc/build/bin/nvc" LVDSIM_NVC_LIBDIR="$PWD/kernel/nvc/build/lib"
    QT_QPA_PLATFORM=offscreen ctest --preset macos-release

The programs are in `build/macos-release/bin`.

## 4. Package

    QT_DIR=... scripts/package-macos.sh --skip-build
    scripts/test-macos-package.sh build/package/lvdsim-<ver>-macos-arm64.tar.xz /tmp/try

See [Packaging](packaging.md#macos) for the layout.
