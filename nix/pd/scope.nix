# scope.nix - one PureDarwin package set per target: each package is written once in packages.nix, its PureDarwin
# dependencies are found by name in the same target's set, nixpkgs inputs are passed by name at the call
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# shared: the inputs that are the same for every target (source trees, the SDK, host tools)
{ lib, pkgs, shared ? { } }:

# target: the cross toolchain and triple the set builds with, nativeLd, and (while the move is under way) the
# packages not yet in packages.nix, by the names the recipes take them
# overrides: this target's own choice for a package the shared definitions would build otherwise (a stub, a variant);
# a function of the finished set when a replacement needs other packages of it
{ darwinCrossToolchain, targetTriple ? null, nativeLd, bridge ? { }, overrides ? { } }:

let
  # recipes that read libSystem's built products (static XPC libraries, guest headers, the dylib itself), the
  # rest only link against it and see the SDK's tbd
  needsLibSystemBuild = [ "cmake.nix" "openssh.nix" "airjitd.nix" "launchctl.nix" "launchd.nix" "systemstarter.nix" "swift-runtime.nix" "swift-supplemental.nix" "swift-sysroot.nix" "swift-tests.nix" "swift-foundation.nix" "swift-foundation-overlay.nix" "swift-frameworks.nix" "cryptokit.nix" "link-stub-check.nix" "link-stub-smoke.nix" ];
  # recipes compile and link against the frameworks' stubs, so a change inside a framework rebuilds that framework alone.
  # These read the built frameworks
  needsFrameworkBuild = [ "appkit-sdk/default.nix" "appkit-sdk/check.nix" ];
  # the part of app-frameworks a recipe uses, so that a new export in the rest does not rebuild it. All of it without an entry
  usesAppFrameworks = {
    "apps/wine.nix" = [ "ApplicationServices" "CoreMIDI" "ModelIO" ];
    "apps/ffmpeg.nix" = [ "CoreMedia" "VideoToolbox" ];
    "apps/sdl2.nix" = [ "AVFoundation" "CoreMedia" ];
    "ladybird/qt6.nix" = [ "Accelerate" "ApplicationServices" "ColorSync" "ImageIO" "ModelIO" "UniformTypeIdentifiers" ];
  };
  # the checked-in export list is the x86_64 one, other targets link the built libSystem
  hasLinkStub = targetTriple == null || lib.hasPrefix "x86_64" targetTriple;
in
lib.makeScope pkgs.newScope (self:
  let
    fnArgs = f: lib.functionArgs (if lib.isFunction f then f else import f);
    # a recipe that takes libSystem gets the link stub, so a change to libSystem's code does not rebuild it
    # apps/wine.nix of a recipe's path
    recipeName = f: let p = toString f; in "${baseNameOf (dirOf p)}/${baseNameOf p}";
    frameworkArgs = f:
      if lib.isFunction f || lib.elem (recipeName f) needsFrameworkBuild then { }
      else builtins.intersectAttrs (fnArgs f) (self.frameworkStubs // { appkit = self.appkit-sdk; }
        // lib.optionalAttrs (usesAppFrameworks ? ${recipeName f}) {
          appFrameworks = self.frameworkStubs.appFrameworks.only usesAppFrameworks.${recipeName f};
        });
    linkCallPackage = f: args:
      self.callPackage f (frameworkArgs f // (lib.optionalAttrs
        (hasLinkStub && (fnArgs f) ? libSystem && !(lib.isFunction f) && !(lib.elem (baseNameOf (toString f)) needsLibSystemBuild))
        { libSystem = self.libSystemLink; }) // args);
  in
  shared // lib.optionalAttrs (targetTriple != null && lib.hasPrefix "arm64-" targetTriple && shared ? swiftToolchain) {
    # compiles for the oldest arm64 CPU, as the cross toolchain does
    swiftToolchain = pkgs.callPackage ../pkgs/toolchain/swift-toolchain-baseline.nix { inherit (shared) swiftToolchain; };
  } // bridge // {
    inherit darwinCrossToolchain nativeLd;
    # what the frameworks built with build.nix's libSystemHeadersOnly link against, the stub where there is one
    libSystemForLink = if hasLinkStub then self.libSystemLink else self.libSystem;
  }
  # x86_64 recipes take their default triple, an explicit one here would still be the same value
  // lib.optionalAttrs (targetTriple != null) { inherit targetTriple; }
  // import ./packages.nix { inherit pkgs lib self; callPackage = linkCallPackage; }
  // (if lib.isFunction overrides then overrides self else overrides))
