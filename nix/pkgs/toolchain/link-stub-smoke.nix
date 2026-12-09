# link-stub-smoke.nix - links one program against the link stubs and against the built libraries, and compares the load commands
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Fails when the stubs make ld pick other install names than the real libraries do, or fail to link.
{ runCommand, darwinCrossToolchain, nativeLd, appleSdk, libSystem, libSystemLink, frameworkLinkStubs
, libcxxDylib, libcxxabiDylib, corefoundation, coreservices, security, iokit, diskArbitration, systemConfiguration
, targetTriple ? "x86_64-apple-darwin20.4" }:

let
  sdk = "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk";
  tools = "${darwinCrossToolchain}/bin/${targetTriple}";
  fwDirs = pkgs: builtins.concatStringsSep " " (map (p: "-F${p}/System/Library/Frameworks") pkgs);
  frameworks = "-framework CoreFoundation -framework CoreServices -framework Security -framework IOKit -framework DiskArbitration -framework SystemConfiguration";
  common = "-isysroot ${sdk} -fuse-ld=${nativeLd}/bin/ld -nostdlib -Wl,-platform_version,macos,26.5,26.5";
in
runCommand "puredarwin-link-stub-smoke" { } ''
  cat > t.c <<'EOF'
  extern void CFStringCreateWithCString(), SecRandomCopyBytes(), IOServiceGetMatchingService(), DASessionCreate(),
    SCNetworkReachabilityCreateWithName(), FSEventStreamCreate(), malloc(), _tlv_atexit(), _dyld_image_count(), _ZNSt3__16localeC1Ev(), __cxa_throw();
  void *refs[] = { CFStringCreateWithCString, SecRandomCopyBytes, IOServiceGetMatchingService, DASessionCreate,
    SCNetworkReachabilityCreateWithName, FSEventStreamCreate, malloc, _tlv_atexit, _dyld_image_count, _ZNSt3__16localeC1Ev, __cxa_throw };
  int main(void) { return refs[0] != 0; }
  EOF
  sed -i 's/^  //' t.c
  ${tools}-clang ${common} -L${libSystemLink}/usr/lib ${fwDirs [ frameworkLinkStubs ]} ${frameworks} -lc++ -lc++abi -lSystem t.c -o stub
  ${tools}-clang ${common} -L${libSystem}/usr/lib -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
    ${fwDirs [ coreservices security diskArbitration systemConfiguration iokit corefoundation ]} ${frameworks} -L${libcxxDylib}/usr/lib -L${libcxxabiDylib}/usr/lib -lc++ -lc++abi -lSystem t.c -o real
  ${tools}-otool -L stub | tail -n +2 | awk '{print $1}' | sort > stub.lc
  ${tools}-otool -L real | tail -n +2 | awk '{print $1}' | sort > real.lc
  cat stub.lc
  diff stub.lc real.lc || { echo "load commands differ"; exit 1; }
  touch $out
''
