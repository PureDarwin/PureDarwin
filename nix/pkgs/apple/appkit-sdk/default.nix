# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# default.nix - the AppKit SDK stub: AppKit's public headers and a tbd made from the target's checked-in export list
# (nix/pkgs/toolchain/link-stubs/AppKit.x86_64.exports or AppKit.arm64.exports). Packages that only compile and link against AppKit take this in
# place of pd.<target>.appkit and load the real framework from the image at run time. No AppKit code is in here, so
# its hash changes only with AppKit's headers or exports, not with a change inside a method.
# appkit-sdk-check (check.nix) fails when the list and the built dylib disagree.
{ runCommand, lib, python3, src, targetTriple ? "x86_64-apple-darwin20.4" }:

let
  arch = if lib.hasPrefix "arm64" targetTriple then "arm64" else "x86_64";
  # the headers alone, the same files AppKit stages flat under AppKit/ and installs
  headers = lib.fileset.toSource {
    root = src;
    fileset = lib.fileset.fileFilter (f: f.hasExt "h") src;
  };
  list = ../../toolchain/link-stubs + "/AppKit.${arch}.exports";
in
runCommand "puredarwin-appkit-sdk" {
  nativeBuildInputs = [ python3 ];
  passthru = {
    # what a recipe passes to -reexport_library or links by path, the tbd here and the dylib in appkit.nix
    linkFile = "System/Library/Frameworks/AppKit.framework/Versions/A/AppKit.tbd";
    exportsList = list;
    inherit arch;
  };
} ''
  fw=$out/System/Library/Frameworks/AppKit.framework
  mkdir -p $fw/Versions/A/Headers
  find ${headers} -name '*.h' -exec cp {} $fw/Versions/A/Headers/ \;
  chmod 644 $fw/Versions/A/Headers/*.h
  python3 ${./appkit-sdk.py} tbd ${list} ${arch} > $fw/Versions/A/AppKit.tbd
  ln -s A $fw/Versions/Current
  ln -s Versions/Current/AppKit.tbd $fw/AppKit.tbd
  ln -s Versions/Current/Headers $fw/Headers
  mkdir -p $out/usr/lib $out/usr/include
  ln -s ../../System/Library/Frameworks/AppKit.framework/Versions/A/AppKit.tbd $out/usr/lib/libAppKit.tbd
  ln -s ../../System/Library/Frameworks/AppKit.framework/Versions/A/Headers $out/usr/include/AppKit
''
