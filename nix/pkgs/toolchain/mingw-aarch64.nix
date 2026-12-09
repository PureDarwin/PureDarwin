# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs
, system
, llvmVersion ? "21"
}:

let
  # compiler-rt for a Windows host: no atomics library and no pthread atomics. nixpkgs turns both on for
  # LLVM 19+, and neither builds for mingw. The two arguments set as nixpkgs' defaults would have them for
  # Windows, so the derivations are the same, without importing a patched nixpkgs (which flake check
  # --no-build cannot evaluate)
  noWindowsAtomics = rt:
    if rt.stdenv.hostPlatform.isWindows
    then rt.override { withAtomicsPthread = false; withAtomicsLib = false; }
    else rt;
  fixCompilerRt = llvm: llvm.overrideScope (f: p: {
    compiler-rt-libc = noWindowsAtomics p.compiler-rt-libc;
    compiler-rt-no-libc = noWindowsAtomics p.compiler-rt-no-libc;
  });

  # Applied to both the cross set and the build-host set: the cross stdenv's
  # compiler comes from buildPackages, so pinning only one leaves the other.
  pinLlvm = final: prev:
    let llvm = fixCompilerRt prev."llvmPackages_${llvmVersion}";
    # the versioned name too: the cross compiler's own compiler-rt comes from it
    in { llvmPackages = llvm; "llvmPackages_${llvmVersion}" = llvm; };

  crossPkgs = import pkgs.path {
    # `system` explicitly: flake evaluation is pure, so the nested import cannot
    # fall back to builtins.currentSystem.
    inherit system;
    crossSystem = {
      config = "aarch64-w64-mingw32";
      libc = "ucrt";
      useLLVM = true;
    };
    crossOverlays = [ pinLlvm ];
    # A Darwin stdenv is bootstrapped from llvmPackages itself. It asserts that
    # nothing replaced it, so its default is already the pinned version.
    overlays = if pkgs.stdenv.buildPlatform.isDarwin then [ ] else [ pinLlvm ];
  };
  # winpthreads supplies mingw's pthread.h/sched.h. nixpkgs' aarch64 build fails
  # because windres gets no include path from the wrapper, so its version.rc
  # cannot find <winver.h>. A third upstream bug in this cross set.
  pthreads = crossPkgs.windows.mingw_w64_pthreads.overrideAttrs (old: {
    RCFLAGS = "-I${crossPkgs.windows.mingw_w64_headers}/include";
  });
  arm64ecCc = pkgs.runCommand "arm64ec-w64-mingw32-toolchain" { } ''
    mkdir -p $out/bin
    # Wine's PE linker still asks for libgcc.a. LLVM MinGW provides the
    # equivalent compiler-rt builtins archive, so expose this compatibility
    # name only in the ARM64EC wrapper.
    mkdir -p $out/lib
    ln -s ${crossPkgs.stdenv.cc}/resource-root/lib/windows/libclang_rt.builtins-aarch64.a \
      $out/lib/libgcc.a
    for t in clang clang++ cc c++; do
      cat > $out/bin/arm64ec-w64-mingw32-$t <<EOF
    #!${pkgs.bash}/bin/bash
    export NIX_CC_WRAPPER_SUPPRESS_TARGET_WARNING=1
    args=()
    skip_target_value=0
    response_index=0
    for arg in "\$@"; do
      case "\$arg" in
        -print-file-name=libgcc.a|-print-file-name=libgcc_eh.a)
          printf '%s\\n' "$out/lib/libgcc.a"
          exit 0
          ;;
      esac
      if [ "\$skip_target_value" = 1 ]; then
        skip_target_value=0
        continue
      fi
      # Wine's configure probes pass -target arm64ec-windows.  That spelling
      # is not a complete MinGW target and would override the canonical
      # arm64ec-w64-windows-gnu target below.
      if [ "\$arg" = -target ] || [ "\$arg" = --target ]; then
        skip_target_value=1
        continue
      fi
      case "\$arg" in
        -target=*|--target=*) continue ;;
      esac
      if [ "\$arg" = libgcc.a ]; then
        arg="$out/lib/libgcc.a"
      fi
      case "\$arg" in
        @*)
          response_file="\$arg"
          response_file="\''${response_file#@}"
          if [ -f "\$response_file" ]; then
            response_copy="\$TMPDIR/arm64ec-response-\$\$-\$response_index"
            sed "s#libgcc\\.a#$out/lib/libgcc.a#g" "\$response_file" > "\$response_copy"
            arg="@\$response_copy"
            response_index=\$((response_index + 1))
          fi
          ;;
      esac
      args+=("\$arg")
    done
    exec ${crossPkgs.stdenv.cc}/bin/aarch64-w64-mingw32-$t \\
      --target=arm64ec-w64-windows-gnu \\
      -fuse-ld=${crossPkgs.stdenv.cc.bintools}/bin/ld.lld -L$out/lib "\''${args[@]}"
    EOF
      chmod +x $out/bin/arm64ec-w64-mingw32-$t
    done
    # Binutils are target-agnostic enough for PE here; symlink under the names
    # Wine and CMake look for.
    # Clang looks up the target-prefixed linker when the ARM64EC target is
    # selected. Expose both linker names as well as the ancillary binutils.
    for t in ar ranlib strip objcopy dlltool windres nm objdump ld ld.lld; do
      if [ -e ${crossPkgs.stdenv.cc}/bin/aarch64-w64-mingw32-$t ]; then
        ln -s ${crossPkgs.stdenv.cc}/bin/aarch64-w64-mingw32-$t \
          $out/bin/arm64ec-w64-mingw32-$t
      fi
    done
  '';
  arm64ecSysroot = pkgs.callPackage ./mingw-arm64ec-sysroot.nix {
    llvmPackages = pkgs."llvmPackages_${llvmVersion}";
    mingwHeaders = crossPkgs.windows.mingw_w64_headers;
    mingwSrc = crossPkgs.windows.mingw_w64.src;
  };
  # only the compilers: a package with an include directory would be put on the build machine's C path too
  arm64ecBin = pkgs.runCommand "arm64ec-w64-mingw32-bin" { } ''
    mkdir -p $out
    ln -s ${arm64ecSysroot}/bin $out/bin
  '';
in
{
  inherit arm64ecSysroot arm64ecBin;
  cc = crossPkgs.stdenv.cc;
  mingw = crossPkgs.windows.mingw_w64;
  inherit pthreads;
  inherit arm64ecCc;
  inherit crossPkgs;
}
