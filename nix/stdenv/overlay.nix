# overlay.nix - nixpkgs for x86_64-darwin on PureDarwin's open source SDK in place of Apple's
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# sdkSrc       what sdk.nix built
# crossTools   what cross-tools.nix returns, only for a Linux build host
# Any other platform is left as upstream has it, aarch64-darwin above all.
{ sdkSrc
, crossTools ? null
}:

final: prev:
let
  inherit (prev) lib;
  isPd = platform: platform.isDarwin && platform.isx86_64;
  hostIsPd = isPd prev.stdenv.hostPlatform;
  targetIsPd = isPd prev.stdenv.targetPlatform;
  # the Linux hosted packages whose compiler makes PureDarwin programs
  isCross = prev.stdenv.hostPlatform.isLinux && targetIsPd;
  # the programs that compiler makes, which is to say the bootstrap tools
  isCrossBuilt = hostIsPd && prev.stdenv.buildPlatform.isLinux;

  sdk = (prev.apple-sdk.override {
    darwinSdkMajorVersion = "26";
    enableBootstrap = isCross || prev.stdenv.name == "bootstrap-stage0-stdenv-darwin";
  }).overrideAttrs (old: {
    version = "26.5";
    src = sdkSrc;
    # our libSystem stub lists every symbol itself and reexports nothing
    buildPhase = builtins.replaceStrings
      [ "| .main_library.reexported_libraries[].names[] |=" ]
      [ "| .main_library.reexported_libraries[]?.names[] |=" ]
      old.buildPhase;
  });

  # an empty package, for a library of macOS' that nothing in the stdenv links
  emptied = package: package.overrideAttrs {
    phases = [ "installPhase" ];
    buildInputs = [ ];
    propagatedBuildInputs = [ ];
    installPhase = ''
      for output in $(getAllOutputNames); do mkdir -p "''${!output}"; done
      mkdir -p $out/lib
    '';
  };

  staticPng = prev.libpng.overrideAttrs { dontDisableStatic = true; };

  # ApplicationServices only finds an Xcode, and CoreServices lacks the CarbonCore call CPack looks for. cmake has a
  # path without either, nix/pkgs/base/cmake.nix takes it too
  withoutXcode = cmake: cmake.overrideAttrs (old: {
    postPatch = (old.postPatch or "") + ''
      substituteInPlace Source/cmGlobalXCodeGenerator.cxx \
        --replace-fail '#  if !TARGET_OS_IPHONE' '#  if 0'
      substituteInPlace Source/CMakeLists.txt \
        --replace-fail 'check_include_file("CoreServices/CoreServices.h" HAVE_CoreServices)' 'set(HAVE_CoreServices 0)'
    '';
  });
in
lib.optionalAttrs (hostIsPd || targetIsPd) {
  apple-sdk = sdk;
  apple-sdk_14 = sdk;
  apple-sdk_15 = sdk;
  apple-sdk_26 = sdk;

  darwin = prev.darwin.overrideScope (_: darwin: {
    # crt1.o, only for programs that run on 10.7 and older
    Csu = emptied darwin.Csu;
    # needs removefile, which libSystem does not have yet
    libutil = emptied darwin.libutil;
    # sysctl and getconf are all nixpkgs takes from it, others need OpenDirectory, which the SDK does not have.
    # The blocks of the build file are separated by empty lines
    system_cmds = darwin.system_cmds.overrideAttrs (old: {
      buildInputs = [ ];
      postPatch = (old.postPatch or "") + ''
        awk -v RS= -v ORS='\n\n' "
          /(^|\n)(project|add_project_arguments)\(|fake_gperf = |pgperf = / { print }
          /^executable\(\n *'(getconf|sysctl)',/ { print }
        " meson.build > meson.build.new
        mv meson.build.new meson.build
      '';
    });
  } // lib.optionalAttrs isCross {
    # Darwin's locale does not build on Linux
    locale = prev.glibc.bin;
  });
}
// lib.optionalAttrs isCross {
  inherit (crossTools) cctools ld64;
  # gcc 15 no longer includes cstdint by accident
  xcbuild = prev.xcbuild.overrideAttrs (old: {
    cmakeFlags = (old.cmakeFlags or [ ]) ++ [ "-DCMAKE_CXX_FLAGS=-include cstdint" ];
  });
}
// lib.optionalAttrs hostIsPd {
  # overrideScope drops override, which the stages of the darwin stdenv call (nixpkgs#447012)
  llvmPackages_21 =
    let
      llvm = prev.llvmPackages_21;
      scope = _: packages: {
        compiler-rt-libc = packages.compiler-rt-libc.overrideAttrs (old: {
          cmakeFlags = (old.cmakeFlags or [ ]) ++ [
            # the SDK has no Mac Catalyst variant
            "-DCOMPILER_RT_ENABLE_MACCATALYST=OFF"
          ]
          # all of these intercept libSystem calls it does not export yet, malloc_num_zones and __mmap among them
          ++ map (part: "-DCOMPILER_RT_BUILD_${part}=OFF") [
            "SANITIZERS"
            "LIBFUZZER"
            "XRAY"
            "MEMPROF"
            "ORC"
            "CTX_PROFILE"
          ];
        });
      };
    in
    lib.makeOverridable (lib.mirrorFunctionArgs llvm.override (args: (llvm.override args).overrideScope scope)) { };
  # its check looks for zones that agree from today on, Phoenix and Vancouver do since autumn 2026. This is the
  # date of the release
  tzdata = prev.tzdata.overrideAttrs (old: {
    checkFlags = (old.checkFlags or [ ]) ++ [ "CHECK_NOW_TIMESTAMP=1776924460" ];
  });
  # it looks for gettext in /usr, where macOS has no headers and PureDarwin does
  libxo = prev.libxo.overrideAttrs (old: {
    configureFlags = (old.configureFlags or [ ]) ++ [ "--disable-gettext" ];
  });
  # python's bootstrap installs to /lib below its destdir, and PureDarwin's /lib is a symlink into the system
  pythonPackagesExtensions = prev.pythonPackagesExtensions ++ [
    (_: python: {
      installer = python.installer.overridePythonAttrs (old: {
        patches = (old.patches or [ ]) ++ [ ./python-installer-destdir.patch ];
      });
    })
  ];
  cmake = withoutXcode prev.cmake;
  cmakeMinimal = withoutXcode prev.cmakeMinimal;
  # the SDK has neither CoreGraphics nor ImageIO yet. xcbuild reads images with libpng elsewhere, and has it as an
  # input. A static one, as the stdenv refers to xcbuild and must not refer to libpng
  xcbuild = prev.xcbuild.overrideAttrs (old: {
    cmakeFlags = (old.cmakeFlags or [ ]) ++ [ "-DPNG_LIBRARY=${lib.getLib staticPng}/lib/libpng16.a" ];
    postPatch = (old.postPatch or "") + ''
      substituteInPlace Libraries/graphics/CMakeLists.txt \
        --replace-fail 'elseif ("''${CMAKE_SYSTEM_NAME}" MATCHES "Darwin")' 'elseif (FALSE)'
      substituteInPlace Libraries/graphics/Sources/Format/PNG.cpp \
        --replace-fail '#elif defined(__APPLE__)' '#elif 0'
    '';
  });
  # only its tests run locale, and they do not run on Darwin
  gawk = prev.gawk.override { locale = null; };
}
// lib.optionalAttrs isCrossBuilt {
  # libiconv loads its modules from its own store path, which the bootstrap tools do not have. In the C locale it
  # printed the error of dlopen to the output of every command substitution
  bashNonInteractive = prev.bashNonInteractive.overrideAttrs (old: {
    configureFlags = (old.configureFlags or [ ]) ++ [ "am_cv_func_iconv=no" ];
  });
}
