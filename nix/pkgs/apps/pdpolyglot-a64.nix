# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# PDPolyglot for arm64 Darwin programs on x86_64 PureDarwin, translated by the a64x core.
# The kernel hands an arm64 Mach-O to /usr/libexec/pdpolyglot/runtime, pdpolyglot=0
# turns that off. The runtime maps it with the arm64 dyld and libSystem kept
# under /usr/libexec/pdpolyglot/arm64 and runs them in a64x.
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
  # the runtime's own x86_64 libSystem and C++ library
, libSystem
, libcxxDylib
, libcxxabiDylib
, appleSdk
, targetTriple ? "x86_64-apple-darwin20.4"
  # the arm64 cross toolchain and libSystem: its dyld and dylibs are the guest's root
, arm64CrossToolchain
, arm64LibSystem
  # arm64 libraries and frameworks outside libSystem, their dylibs and frameworks join the root
, arm64Libraries ? [ ]
  # an image takes it without the programs in usr/libexec/pdpolyglot/tests
, installTests ? true
  # arm64 app bundles to try, copied to usr/libexec/pdpolyglot/tests/Applications
, arm64TestApps ? [ ]
  # what the Foundation test builds against, { objc, corefoundation, foundation } for each side
, arm64TestLibraries ? null
, x86TestLibraries ? null
  # arm64 programs to try the translator with, copied to usr/libexec/pdpolyglot/tests/arm64
, arm64TestPrograms ? [ ]
  # the same programs built for x86_64, to compare against, copied to usr/libexec/pdpolyglot/tests/x86_64
, x86TestPrograms ? [ ]
}:

let
  arm64Triple = "arm64-apple-darwin20.4";
in
stdenv.mkDerivation {
  pname = "puredarwin-pdpolyglot-a64";
  version = "0.1";

  src = ../../../src/Userspace/Compat/pdpolyglot;
  # sw_vers, built for both architectures as a plain libSystem tool to compare
  swVersSrc = ../../../src/Userspace/CLI/System/sw_vers/sw_vers.c;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export CC="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    export CXX="${darwinCrossToolchain}/bin/${targetTriple}-clang++"
    export PD_CFLAGS="-isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -Qunused-arguments -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -fno-stack-protector -I${libSystem}/usr/include"
    export PD_CXXFLAGS="$PD_CFLAGS -nostdinc++ -I${libcxxDylib}/usr/include/c++/v1"
    export PD_LDFLAGS="-isysroot $DARWIN_SDK_ROOT -mmacosx-version-min=26.5 -fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -L${libcxxDylib}/usr/lib -L${libcxxabiDylib}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lc++ -lSystem"
    bash ./build-a64.sh $PWD/pdpolyglot-runtime

    # the arm64 probes, linked against the arm64 libSystem like any arm64 program
    A64CC="${arm64CrossToolchain}/bin/${arm64Triple}-clang -isysroot $DARWIN_SDK_ROOT -I${arm64LibSystem}/usr/include -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -O2"
    A64LD="-fuse-ld=${nativeLd}/bin/ld -nostdlib -L${arm64LibSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${arm64LibSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"
    $A64CC -o hello-arm64 tests/hello.c $A64LD
    $A64CC -o translated-arm64 tests/translated.c $A64LD
    $A64CC -fno-builtin -o sw_vers-arm64 $swVersSrc $A64LD
    X86CC="$CC -isysroot $DARWIN_SDK_ROOT -I${libSystem}/usr/include -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -O2"
    X86LD="-fuse-ld=${nativeLd}/bin/ld -nostdlib -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib -Wl,-dylinker_install_name,/usr/lib/dyld -Wl,-platform_version,macos,26.5,26.5 -lSystem"
    # the same source for both, their output must match
    for t in threads dispatch idle signals crash; do
      $A64CC -fblocks -o $t-arm64 tests/$t.c $A64LD
      $X86CC -fblocks -o $t-x86_64 tests/$t.c $X86LD
    done
    $X86CC -fno-builtin -o sw_vers-x86_64 $swVersSrc $X86LD
    # universal files, the arm64e half only stands there: a plain one with the other subtype in its header
    $X86CC -o slice-x86_64 tests/slice.c $X86LD
    $A64CC -o slice-arm64 tests/slice.c $A64LD
    $A64CC -DSLICE='"arm64e"' -o slice-arm64e tests/slice.c $A64LD
    printf '\002' | dd of=slice-arm64e bs=1 seek=8 conv=notrunc 2> /dev/null
    lipo=$(ls ${darwinCrossToolchain}/bin/*lipo | head -1)
    $lipo -create slice-x86_64 slice-arm64 -output universal-x86_64-first
    $lipo -create slice-arm64 slice-x86_64 -output universal-arm64-first
    $lipo -create slice-arm64 -output universal-arm64-only
    $lipo -create slice-arm64e slice-arm64 -output universal-arm64e-first
    ${lib.optionalString (arm64TestLibraries != null && x86TestLibraries != null) ''
      foundation() {
        prog=$1 objc=$2 cf=$3 foundation=$4
        shift 4
        "$@" -w -x objective-c -fblocks -fno-objc-arc -I$objc/usr/include -I$cf/include -I$foundation/usr/include \
          -L$objc/usr/lib -L$cf/usr/lib -L$foundation/usr/lib -o $prog tests/foundation.m -lFoundation -lCoreFoundation -lobjc
      }
      foundation foundation-arm64 ${arm64TestLibraries.objc} ${arm64TestLibraries.corefoundation} ${arm64TestLibraries.foundation} $A64CC $A64LD
      foundation foundation-x86_64 ${x86TestLibraries.objc} ${x86TestLibraries.corefoundation} ${x86TestLibraries.foundation} $X86CC $X86LD
    ''}
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    dir=$out/usr/libexec/pdpolyglot
    root=$dir/arm64
    mkdir -p $root/usr/lib/system $dir/tests/arm64 $dir/tests/x86_64
    install -m 755 pdpolyglot-runtime $dir/runtime

    cp ${arm64LibSystem}/usr/lib/dyld ${arm64LibSystem}/usr/lib/libSystem.B.dylib $root/usr/lib/
    cp ${arm64LibSystem}/usr/lib/system/*.dylib $root/usr/lib/system/
    # some libraries name each other by /lib
    ln -s usr/lib $root/lib
    # libSystem's other names, the image makes the same links
    for l in System bsm bsm.0 c dbm dl info m poll proc pthread resolv resolv.9; do
      ln -s libSystem.B.dylib $root/usr/lib/lib$l.dylib
    done
    # dylibs and frameworks only: no headers, archives or stubs in the guest root
    ${lib.concatMapStringsSep "\n" (p: ''
      if [ -d ${p}/usr/lib ] || [ -d ${p}/lib ]; then
        # links within the folder stay links, one that leads out of it is copied. A library with one of
        # libSystem's other names replaces the link, cp alone would write through it into libSystem
        for f in ${p}/lib/* ${p}/usr/lib/*; do
          case $(readlink "$f") in
            */*) if [ -f "$f" ]; then cp -f --remove-destination "$f" $root/usr/lib/; fi ;;
            ?*) cp -Pf "$f" $root/usr/lib/ ;;
            *) case $f in *.dylib) cp -f --remove-destination "$f" $root/usr/lib/ ;; esac ;;
          esac
        done
      fi
      for d in System/Library/Frameworks System/Library/PrivateFrameworks usr/lib/swift; do
        if [ -d ${p}/$d ]; then
          mkdir -p $root/$d
          cp -a --remove-destination ${p}/$d/. $root/$d/
        fi
      done
      # store copies are read-only, the next library merges into the same dirs
      chmod -R u+w $root
    '') arm64Libraries}
    cmp ${arm64LibSystem}/usr/lib/libSystem.B.dylib $root/usr/lib/libSystem.B.dylib
    # where Apple has them, programs name Foundation and AppKit by version C
    for f in Foundation AppKit; do
      v=$root/System/Library/Frameworks/$f.framework/Versions
      if [ -d $v/A ] && [ ! -e $v/C ]; then ln -s A $v/C; fi
    done
    find $root \( -name Headers -o -name PrivateHeaders -o -name Modules -o -name '*.swiftmodule' \) -prune -exec rm -rf {} +
    find $root \( -name '*.a' -o -name '*.tbd' -o -name '*.h' \) -delete

    # everything a library in the root loads has to be in the root too
    otool=$(ls ${arm64CrossToolchain}/bin/*otool | head -1)
    find $root -type f -perm -u+r | while read -r f; do
      case $(od -An -tx4 -N4 "$f" | tr -d ' ') in feedfacf) ;; *) continue ;; esac
      $otool -L "$f" | sed -n -e 's|^[[:space:]]*@rpath/|/usr/lib/|' -e 's/^[[:space:]]*\(\/[^ ]*\) (.*/\1/p' | while read -r l; do
        [ -e "$root$l" ] || [ -e "$root/usr/lib/swift/''${l##*/}" ] || echo "''${f#$root} loads $l"
      done
    done | sort -u > missing
    [ ! -s missing ] || { echo "not in the arm64 root:"; cat missing; exit 1; }

    install -m 755 hello-arm64 translated-arm64 $dir/tests/arm64/
    install -m 755 sw_vers-arm64 $dir/tests/arm64/sw_vers
    install -m 755 sw_vers-x86_64 $dir/tests/x86_64/sw_vers
    for t in threads dispatch idle signals crash; do
      install -m 755 $t-arm64 $dir/tests/arm64/$t
      install -m 755 $t-x86_64 $dir/tests/x86_64/$t
    done
    install -m 755 tests/compare.sh tests/universal.sh $dir/tests/
    mkdir $dir/tests/universal
    for t in x86_64-first arm64-first arm64-only arm64e-first; do
      install -m 755 universal-$t $dir/tests/universal/$t
    done
    ${lib.optionalString (arm64TestLibraries != null && x86TestLibraries != null) ''
      install -m 755 foundation-arm64 $dir/tests/arm64/foundation
      install -m 755 foundation-x86_64 $dir/tests/x86_64/foundation
    ''}
    ${lib.concatMapStringsSep "\n" (p: "cp ${p} $dir/tests/arm64/") arm64TestPrograms}
    ${lib.concatMapStringsSep "\n" (p: "cp ${p} $dir/tests/x86_64/") x86TestPrograms}
    ${lib.concatMapStringsSep "\n" (p: "mkdir -p $dir/tests/Applications; cp -r ${p}/Applications/. $dir/tests/Applications/") arm64TestApps}
    chmod -R u+w $out
    ${lib.optionalString (!installTests) "rm -r $dir/tests"}
    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  meta = with lib; {
    description = "arm64 Darwin binaries on x86_64 PureDarwin through a64x";
    platforms = platforms.unix;
  };
}
