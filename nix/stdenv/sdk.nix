# sdk.nix - PureDarwin's SDK with the file names nixpkgs' apple-sdk expects, its src in place of Apple's download
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ runCommand
, appleSdkXcode
}:

let
  libraries = ../../src/Libraries;
in
runCommand "MacOSX.sdk" { } ''
  cp -r ${appleSdkXcode}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/. $out
  chmod -R u+w $out

  # userland's <libkern/OSAtomic.h> is libplatform's. The plain SDK keeps the kernel's, objc4 and others shim around it
  cp ${libraries + "/libSystem/libplatform/include/libkern"}/*.h $out/usr/include/libkern/
  # LLVM's MachO.h has an enum with these names, macOS headers define none of them
  sed -i '/^#define CPU_TYPE_RISCV/d; /^#define CPU_SUBTYPE_RISCV/d' $out/usr/include/mach/machine.h

  # a comment with the store path of the kernel's source, the stdenv must not refer to that
  sed -i 's|created from /nix/store/[^/]*/|created from |' $out/usr/include/sys/syscall.h

  frameworks=$out/System/Library/Frameworks
  # curl reads the proxy settings through these
  mkdir -p $frameworks/SystemConfiguration.framework/Headers
  cp ${libraries + "/SystemConfiguration/include/SystemConfiguration"}/*.h $frameworks/SystemConfiguration.framework/Headers/
  # ld finds a reexported framework by its install name, Versions/A/<name>
  for framework in $frameworks/*.framework; do
    name=$(basename $framework .framework)
    mkdir -p $framework/Versions/A
    ln -s ../../$name.tbd $framework/Versions/A/$name.tbd
  done
  # CoreServices reexports CoreFoundation, clang's file watcher links only CoreServices
  sed -i "0,/^exports:/s||reexported-libraries:\n  - targets: [ x86_64-macos, arm64-macos ]\n    libraries: [ '/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation' ]\nexports:|" \
    $frameworks/CoreServices.framework/CoreServices.tbd
  # nixpkgs puts CoreSymbolication's headers into Versions/A and links to Current
  mkdir -p $out/System/Library/PrivateFrameworks/CoreSymbolication.framework/Versions
  ln -s A $out/System/Library/PrivateFrameworks/CoreSymbolication.framework/Versions/Current

  # the second names a macOS SDK has, dbm is part of libSystem
  cd $out/usr/lib
  for pair in libSystem:libSystem.B libSystem:libSystem.B_asan libSystem:libdbm libc++:libc++.1 libc++abi:libc++abi.1; do
    cp ''${pair%%:*}.tbd ''${pair#*:}.tbd
  done
''
