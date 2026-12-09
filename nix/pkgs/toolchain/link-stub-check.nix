# link-stub-check.nix - fails when the SDK's libSystem, libc++ and framework stubs and the built dylibs disagree
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Recipes link against the stubs, never the dylibs, so a symbol the stub lacks only shows up as a failed link or a
# lazy-bound symbol at run time. This derivation may depend on the dylibs, nothing links against it.
{ runCommand, lib, python3, darwinCrossToolchain, appleSdk, libSystem, libSystemLink, frameworkLinkStubs, libcxxDylib, libcxxabiDylib
, corefoundation, coreservices, security, iokit, diskArbitration, systemConfiguration
, targetTriple ? "x86_64-apple-darwin20.4" }:

let
  libSystemParts = [ "libcommonCrypto" "libcompiler_rt" "libcorecrypto" "libdispatch" "libdyld" "libmacho" "libsystem_asl" "libsystem_c"
    "libsystem_configuration" "libsystem_darwin" "libsystem_dnssd" "libsystem_info" "libsystem_kernel" "libsystem_m" "libsystem_malloc"
    "libsystem_notify" "libsystem_platform" "libsystem_pthread" "libsystem_resolv" "libsystem_sandbox" "libsystem_trace" "libunwind" "libxpc" ];
  sdk = "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk";
  tools = "${darwinCrossToolchain}/bin/${targetTriple}";
  installName = name: lib.removePrefix "# install-name: " (lib.findFirst (l: lib.hasPrefix "# install-name:" l) "" (lib.splitString "\n" (builtins.readFile (./link-stubs + "/${name}.x86_64.exports"))));
  fw = pkg: name: "${pkg}/System/Library/Frameworks/${name}.framework/Versions/A/${name}";
  checks = [
    # the umbrella and everything it re-exports, as the built libSystem.tbd lists them
    { tbd = "${libSystemLink}/usr/lib/libSystem.tbd"; install = "/usr/lib/libSystem.B.dylib";
      dylibs = [ "${libSystem}/usr/lib/libSystem.B.dylib" ] ++ map (n: "${libSystem}/usr/lib/system/${n}.dylib") libSystemParts; }
    { tbd = "${sdk}/usr/lib/libc++abi.tbd"; install = "/usr/lib/libc++abi.dylib";
      dylibs = [ "${libcxxabiDylib}/usr/lib/libc++abi.dylib" ]; }
    { tbd = "${sdk}/usr/lib/libc++.tbd"; install = "/usr/lib/libc++.1.dylib";
      dylibs = [ "${libcxxDylib}/usr/lib/libc++.1.dylib" "${libcxxabiDylib}/usr/lib/libc++abi.dylib" ]; }
    { tbd = "${frameworkLinkStubs}/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation.tbd"; install = installName "CoreFoundation"; dylibs = [ (fw corefoundation "CoreFoundation") ]; }
    { tbd = "${frameworkLinkStubs}/System/Library/Frameworks/CoreServices.framework/CoreServices.tbd"; install = installName "CoreServices"; dylibs = [ (fw coreservices "CoreServices") ]; }
    { tbd = "${frameworkLinkStubs}/System/Library/Frameworks/Security.framework/Security.tbd"; install = installName "Security"; dylibs = [ (fw security "Security") ]; }
    { tbd = "${frameworkLinkStubs}/System/Library/Frameworks/IOKit.framework/IOKit.tbd"; install = installName "IOKit"; dylibs = [ (fw iokit "IOKit") ]; }
    { tbd = "${frameworkLinkStubs}/System/Library/Frameworks/DiskArbitration.framework/DiskArbitration.tbd"; install = installName "DiskArbitration"; dylibs = [ (fw diskArbitration "DiskArbitration") ]; }
    { tbd = "${frameworkLinkStubs}/System/Library/Frameworks/SystemConfiguration.framework/SystemConfiguration.tbd"; install = installName "SystemConfiguration"; dylibs = [ (fw systemConfiguration "SystemConfiguration") ]; }
  ];
in
runCommand "puredarwin-link-stub-check" { nativeBuildInputs = [ python3 ]; } ''
  status=0
  ${builtins.concatStringsSep "\n" (map (c: ''
    python3 ${./link-stub-check.py} ${tools}-nm ${tools}-otool ${c.tbd} ${c.install} ${builtins.concatStringsSep " " c.dylibs} || status=1
  '') checks)}
  [ $status = 0 ] || { echo "link stubs disagree with the built dylibs"; exit 1; }
  touch $out
''
