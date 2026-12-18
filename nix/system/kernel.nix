# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# kernel.nix - the kernel, the xnu headers and the kexts.
# One part of a system's scope (default.nix): s is the whole scope, this file names what it reads from it
s:
let
  inherit (s) arm64 arm64CrossToolchain drmKmodAllSrc dtraceCtfHost kernelSource kextDirSource kextPostPatch kextsFor
    lib mkPureDarwinBuild pkgs xnuHeadersSource;
  kernelBuild = mkPureDarwinBuild {
    pname = "puredarwin-kernel";
    src = kernelSource;
    buildTargets = [ "xnu" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = true;
    xnuKernelConfig = "RELEASE";
    # kernel types for dtrace's translators, the tools only build on a Linux host for now
    extraCmakeFlags = pkgs.lib.optionals pkgs.stdenv.hostPlatform.isLinux
      [ "-DPUREDARWIN_XNU_CTF_TOOLS=${dtraceCtfHost}/bin" ];
  };
  # the release kernel's dSYM, for lldb and xnu's lldbmacros on the host; its symbols
  # match the KC kernel's addresses, lldb needs it loaded by file
  kernelDsymBuild = kernelBuild.overrideAttrs (old: {
    pname = "puredarwin-kernel-dsym";
    postInstall = (old.postInstall or "") + ''
      rm -rf "''${out:?}"/*
      find build-nix -name 'kernel*.dSYM' -type d -prune -exec cp -R '{}' $out/ ';'
      [ -n "$(ls $out)" ] || { echo "no kernel dSYM in the build" >&2; exit 1; }
    '';
  });
  kernelDebugBuild = mkPureDarwinBuild {
    pname = "puredarwin-kernel-debug";
    src = kernelSource;
    buildTargets = [ "xnu" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = true;
    xnuKernelConfig = "DEBUG";
  };
  # the kasan and kcov denylists name .c files the headers source leaves out
  xnuHeadersPostPatch = old: {
    postPatch = (old.postPatch or "") + ''
      printf '#!/bin/sh\nexit 0\n' > src/Kernel/xnu/san/tools/validate_denylist.sh
    '';
  };
  xnuHeadersBuild = (mkPureDarwinBuild {
    pname = "puredarwin-xnu-headers";
    src = xnuHeadersSource;
    buildTargets = [ "xnu_headers.extproj" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installXnuHeaders = true;
    xnuKernelConfig = "RELEASE";
  }).overrideAttrs xnuHeadersPostPatch;
  xnuHeadersArm64Build = (mkPureDarwinBuild {
    pname = "puredarwin-xnu-headers-arm64";
    src = xnuHeadersSource;
    buildTargets = [ "xnu_headers.extproj" ];
    enableUserspace = false;
    installUserland = false;
    installKernel = false;
    installXnuHeaders = true;
    xnuKernelConfig = "RELEASE";
    puredarwinArch = "arm64";
    inherit arm64CrossToolchain;
  }).overrideAttrs xnuHeadersPostPatch;
  # kext builds configure only the kexts and take the xnu headers prebuilt
  kextsOnlyArgs = xnuHeaders: {
    enableTools = false;
    extraCmakeFlags = [
      "-DPUREDARWIN_KEXTS_ONLY=ON"
      "-DPUREDARWIN_PREBUILT_XNU_HEADERS=${xnuHeaders}"
    ];
  };
  mkKext = arch: xnuHeaders: dir:
    let
      own = builtins.filter (k: k.dir == dir) (kextsFor arch);
      built = builtins.filter (k: !(builtins.elem arch (k.plistOnly or [ ]))) own;
    in
    (mkPureDarwinBuild ({
      pname = "puredarwin-kext-${lib.toLower (lib.removeSuffix ".kext" (builtins.head own).name)}";
      src = kextDirSource arch dir;
      # a plist-only kext is just configured, build.ninja is already up to date
      buildTargets = if built == [ ] then [ "build.ninja" ] else map (k: k.target or k.name) built;
      enableUserspace = false;
      installUserland = false;
      installKernel = false;
      installKexts = true;
      installKextNames = map (k: k.name) own;
      enableIOGraphicsFamily = true;
    } // lib.optionalAttrs (arch != "x86_64") {
      puredarwinArch = arch;
      inherit arm64CrossToolchain;
    } // kextsOnlyArgs xnuHeaders // {
      # the fbsdkpi kexts build linuxkpi the drm way, against the one drm-kmod tree every driver shares
      extraCmakeFlags = (kextsOnlyArgs xnuHeaders).extraCmakeFlags
        ++ lib.optional (arch == "x86_64" && builtins.any (k: builtins.elem "src/Kernel/fbsdkpi/fbsdkpi.cmake" (k.extra or [ ])) own)
          "-DPD_DRMKMOD_DIR=${drmKmodAllSrc}";
    })).overrideAttrs (old: {
      postPatch = (old.postPatch or "") + kextPostPatch dir;
    });
  kextDirs = arch: lib.unique (map (k: k.dir) (kextsFor arch));
  kextBuilds = lib.genAttrs (kextDirs "x86_64") (mkKext "x86_64" xnuHeadersBuild);
  # one tree as before, with the links replaced by copies, since the base system splits cp -a it into images
  kextsBuild = pkgs.symlinkJoin {
    name = "puredarwin-kexts-0.1";
    paths = builtins.attrValues kextBuilds;
    postBuild = ''
      find $out -type l | while read -r f; do
        cp --remove-destination "$(readlink -f "$f")" "$f"
      done
    '';
  };
in
{ inherit kernelBuild kernelDebugBuild kernelDsymBuild kextBuilds kextDirs kextsBuild kextsOnlyArgs mkKext
    xnuHeadersArm64Build xnuHeadersBuild xnuHeadersPostPatch; }
