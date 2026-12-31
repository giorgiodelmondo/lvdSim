#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Self-contained macOS package, built from the macos-release preset: lvdsim.app with the kernel, its libraries, Tcl and Qt.
#
#   build/package/lvdsim-<ver>-macos-<arch>.tar.xz     lvdsim.app, README.txt
#   build/package/lvdsim-<ver>-macos-<arch>.dmg        the same as a disk image
#   build/package/lvdsim-<ver>-macos-<arch>-work/      lists and icons made on the way, not needed afterwards
#
# Usage: scripts/package-macos.sh [--skip-build] [--no-dmg]
# Environment: QT_DIR (Qt for macOS, the folder with bin/macdeployqt), NVC_BUILD (default kernel/nvc/build, a build of the lvdsim
# branch of the NVC fork with --enable-tcl), TCL_PREFIX (default: Homebrew's tcl-tk@8), OUT_DIR (default build/package).
#
# The programs get an ad-hoc signature only: they are not notarised by Apple, see docs/building-macos.md.
# Existing outputs stop the script, nothing is ever deleted. Works with the bash 3.2 of macOS.
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
version=$(sed -n 's/^project(lvdsim VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
arch=$(uname -m)
name=lvdsim-$version-macos-$arch
nvcBuild=${NVC_BUILD:-$root/kernel/nvc/build}
tcl=${TCL_PREFIX:-$(brew --prefix tcl-tk@8)}
outDir=${OUT_DIR:-$root/build/package}
bin=$root/build/macos-release/bin
stage=$outDir/$name
work=$outDir/$name-work
skipBuild=0
dmg=1
for a in "$@"; do
    case "$a" in
        --skip-build) skipBuild=1 ;;
        --no-dmg) dmg=0 ;;
        *) echo "unknown option $a" >&2; exit 1 ;;
    esac
done
die() { echo "package-macos: $*" >&2; exit 1; }

[ "$(uname -s)" = Darwin ] || die "this script runs on macOS"
[ -x "${QT_DIR:-}/bin/macdeployqt" ] || die "set QT_DIR to the Qt folder that has bin/macdeployqt"
[ -x "$nvcBuild/bin/nvc" ] || die "nvc not found in $nvcBuild/bin (set NVC_BUILD)"
[ -f "$tcl/lib/tcl8.6/init.tcl" ] || die "Tcl 8.6 script library not found in $tcl/lib (set TCL_PREFIX)"
for f in "$stage" "$work" "$stage.tar.xz" "$stage.dmg"; do [ ! -e "$f" ] || die "$f exists; move it or set OUT_DIR"; done

if [ $skipBuild = 0 ]; then
    cmake --preset macos-release -DLVDSIM_BUILD_GUI=ON -DCMAKE_PREFIX_PATH="$QT_DIR"
    cmake --build --preset macos-release
fi
for p in lvdsim-gui lvdsim-cli; do [ -x "$bin/$p" ] || die "$bin/$p missing"; done

app=$stage/lvdsim.app
programs=$app/Contents/MacOS
res=$app/Contents/Resources
mkdir -p "$programs" "$res/nvc/bin" "$res/nvc/lib/dylibs" "$res/nvc/include" "$res/tcl/compat" "$res/scripts/libs" \
    "$res/docs" "$res/examples" "$res/licenses/third-party" "$work/lvdsim.iconset" "$work/refs"

# ---- programs, property list, icon ----
cp "$bin/lvdsim-gui" "$bin/lvdsim-cli" "$programs/"
for t in vlib vmap vdir vdel vcom vlog vopt vsim; do cp "$bin/lvdsim-cli" "$programs/$t"; done
minimum=$(for f in "$bin/lvdsim-gui" "$nvcBuild/bin/nvc"; do
    otool -l "$f" | awk '/LC_BUILD_VERSION/ {b = 1} b && $1 == "minos" {print $2; b = 0}'
done | sort -t. -k1,1n -k2,2n | tail -1)
[ -n "$minimum" ] || die "cannot tell the oldest macOS the programs run on"
sed -e "s|@VERSION@|$version|g" -e "s|@MINIMUM@|$minimum|" packaging/macos/Info.plist.in >"$app/Contents/Info.plist"
plutil -lint "$app/Contents/Info.plist" >/dev/null
for s in 16 32 128 256; do
    sips -z $s $s packaging/lvdsim-256.png --out "$work/lvdsim.iconset/icon_${s}x${s}.png" >/dev/null
done
cp "$work/lvdsim.iconset/icon_32x32.png" "$work/lvdsim.iconset/icon_16x16@2x.png"
cp "$work/lvdsim.iconset/icon_256x256.png" "$work/lvdsim.iconset/icon_128x128@2x.png"
iconutil -c icns -o "$res/lvdsim.icns" "$work/lvdsim.iconset"

# ---- Qt ----
"$QT_DIR/bin/macdeployqt" "$app" -verbose=1
mkdir -p "$app/Contents/PlugIns/platforms"
cp "$QT_DIR/plugins/platforms/libqoffscreen.dylib" "$app/Contents/PlugIns/platforms/" # runs without a window

# ---- kernel, its libraries and the Tcl script library ----
cp "$nvcBuild/bin/nvc" "$res/nvc/bin/"
for l in std std.08 std.19 ieee ieee.08 ieee.19 nvc nvc.08 nvc.19 vital vital.08 vital.19 synopsys synopsys.08 synopsys.19 \
    siginit.so siginit.dylib; do
    if [ -e "$nvcBuild/lib/$l" ]; then cp -R "$nvcBuild/lib/$l" "$res/nvc/lib/"; fi
done
cp kernel/nvc/src/vpi/svdpi.h kernel/nvc/src/vpi/vpi_user.h "$res/nvc/include/"
cp -RL "$tcl/lib/tcl8.6" "$tcl/lib/tcl8" "$res/nvc/lib/" # Tcl looks in <program>/../lib/tcl8.6
ls "$res"/nvc/lib/tcl8/8.*/msgcat-*.tm >/dev/null || die "Tcl module msgcat not found"
chmod -R u+w "$res/nvc"

# ---- shared libraries of the kernel: copy what does not belong to macOS, refer to it relative to the file ----
libs=$res/nvc/lib/dylibs
isMachO() { file -b "$1" | grep -q '^Mach-O'; }
# Only the lines with a version: files for several processors have a heading for each of them.
references() { otool -L "$1" | sed -nE 's/^[[:space:]]+(.*) \(compatibility.*$/\1/p'; }
rpaths() { otool -l "$1" | awk '/LC_RPATH/ {r = 1} r && $1 == "path" {print $2; r = 0}'; }
findLibrary() { # reference, file that has it (at its original place)
    local dir p
    dir=$(cd "$(dirname "$2")" && pwd -P)
    case "$1" in
        @rpath/*)
            for p in $(rpaths "$2") @loader_path @loader_path/../lib; do
                p=${p/#@loader_path/$dir}
                p=${p/#@executable_path/$dir}
                if [ -e "$p/${1#@rpath/}" ]; then echo "$p/${1#@rpath/}"; return; fi
            done ;;
        @loader_path/* | @executable_path/*) echo "$dir/${1#@*/}" ;;
        *) echo "$1" ;;
    esac
}
: >"$work/origins.txt"
bundle() { # file in the package, the same file at its original place, how it reaches the libraries
    local ref src base list
    list=$work/refs/$(basename "$1")
    references "$1" | sort -u >"$list"
    while IFS= read -r ref; do
        case "$ref" in /usr/lib/* | /System/*) continue ;; esac
        base=$(basename "$ref")
        if [ "$base" = "$(basename "$1")" ]; then continue; fi # its own name
        src=$(findLibrary "$ref" "$2")
        if [ -z "$src" ] || [ ! -e "$src" ]; then die "library $ref of $2 not found"; fi
        if [ ! -e "$libs/$base" ]; then
            cp -L "$src" "$libs/$base"
            chmod u+w "$libs/$base"
            printf '%s\t%s\n' "$base" "$(cd "$(dirname "$src")" && pwd -P)" >>"$work/origins.txt"
            install_name_tool -id "@loader_path/$base" "$libs/$base"
            bundle "$libs/$base" "$src" @loader_path
        fi
        install_name_tool -change "$ref" "$3/$base" "$1"
    done <"$list"
}
bundle "$res/nvc/bin/nvc" "$nvcBuild/bin/nvc" @loader_path/../lib/dylibs
for f in "$res"/nvc/lib/siginit.*; do
    [ -f "$f" ] || continue
    if [ -n "$(otool -D "$f" | tail -n +2)" ]; then install_name_tool -id "@loader_path/$(basename "$f")" "$f"; fi
    bundle "$f" "$nvcBuild/lib/$(basename "$f")" @loader_path/dylibs
done

# ---- scripts, documents, examples ----
cp tcl/compat/lvdcompat.tcl "$res/tcl/compat/"
cp scripts/libs/compile_libs.sh "$res/scripts/libs/"
chmod +x "$res/scripts/libs/compile_libs.sh"
for f in docs/*.md; do
    if [ "$(basename "$f")" != upstream-contribution.md ]; then cp "$f" "$res/docs/"; fi
done
cp -R docs/images "$res/docs/"
cp examples/README.md "$res/examples/"
for d in examples/*/; do # the sources and scripts, never what running them leaves behind
    [ -f "$d/run.sh" ] || continue
    ex=$res/examples/$(basename "$d")
    mkdir -p "$ex"
    for f in "$d"*.md "$d"*.sh "$d"*.do; do if [ -f "$f" ]; then cp "$f" "$ex/"; fi; done
    cp -R "${d}src" "$ex/"
    chmod +x "$ex"/*.sh
done

# ---- licences ----
cp -R packaging/licenses/. "$res/licenses/"
cp kernel/nvc/COPYING "$res/licenses/NVC-GPL-3.0.txt"
cp third_party/fstapi/LICENSE "$res/licenses/fstapi-MIT.txt"
printf 'tcl8.6, tcl8\t%s\n' "$(cd "$tcl" && pwd -P)/lib" >>"$work/origins.txt"
{
    echo "Shared libraries of the kernel, bundled in nvc/lib/dylibs (Homebrew builds; only the paths to other libraries were changed)."
    echo "Their licences are in licenses/third-party. The formula of each package names its sources, https://formulae.brew.sh/"
    echo
    while IFS=$'\t' read -r lib from; do
        case "$from" in
            */Cellar/*)
                keg=${from#*/Cellar/}
                pkg=$(echo "$keg" | cut -d/ -f1)
                ver=$(echo "$keg" | cut -d/ -f2)
                printf '%-32s %s %s\n' "$lib" "$pkg" "$ver"
                for l in "${from%%/Cellar/*}/Cellar/$pkg/$ver"/{LICENSE,COPYING,license.terms}*; do
                    if [ -f "$l" ]; then cp "$l" "$res/licenses/third-party/$pkg-$(basename "$l")"; fi
                done ;;
            *) printf '%-32s %s\n' "$lib" "$from" ;;
        esac
    done <"$work/origins.txt"
    echo
    echo "Qt 6 is LGPL-3.0 and linked dynamically: the frameworks in Contents/Frameworks can be replaced by other builds."
} >"$res/licenses/NOTICE-bundled-libraries.txt"

# ---- no path of the build machine may be left, then sign ----
find "$app" -type f >"$work/files.txt"
: >"$work/macho.txt"
while IFS= read -r f; do if isMachO "$f"; then echo "$f" >>"$work/macho.txt"; fi; done <"$work/files.txt"
bad=0
while IFS= read -r f; do
    if references "$f" | grep -vE '^(/usr/lib/|/System/|@)'; then echo "  in $f" >&2; bad=1; fi
done <"$work/macho.txt"
[ $bad = 0 ] || die "references to libraries outside the package"
while IFS= read -r f; do
    case "$f" in "$res"/*) codesign --force --sign - "$f" ;; esac
done <"$work/macho.txt"
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"

sed -e "s|@VERSION@|$version|g" -e "s|@MINIMUM@|$minimum|g" -e "s|@ARCH@|$arch|g" packaging/macos/README.txt.in >"$stage/README.txt"
du -sh "$stage"
(cd "$outDir" && tar -cf - "$name" | xz -T0 -6 >"$name.tar.xz")
if [ $dmg = 1 ]; then
    ln -s /Applications "$stage/Applications"
    made=0
    for i in 1 2 3; do # "Resource busy" happens on loaded machines
        if hdiutil create -volname "lvdsim $version" -srcfolder "$stage" -fs HFS+ -format UDZO "$stage.dmg"; then made=1; break; fi
        echo "attempt $i to create the disk image failed" >&2
        sleep 5
    done
    [ $made = 1 ] || die "cannot create the disk image"
fi
(cd "$outDir" && for f in "$name.tar.xz" "$name.dmg"; do if [ -f "$f" ]; then shasum -a 256 "$f"; fi; done)
