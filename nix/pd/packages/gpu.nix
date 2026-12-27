# gpu.nix - the graphics drivers, Mesa and their tests, a part of packages.nix
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ pkgs, lib, self, callPackage, ... }:

{
  libdrmVirtgpu = callPackage ../../pkgs/gpu/libdrm-virtgpu.nix {
    libdrmSrc = pkgs.libdrm.src;
    vulkanHeaders = pkgs.vulkan-headers;
  };
  vdrmsmoke = callPackage ../../pkgs/gpu/vdrmsmoke.nix {
    libdrmSrc = pkgs.libdrm.src;
  };
  libelf = callPackage ../../pkgs/gpu/elftoolchain-libelf.nix {
    appleSdk = pkgs.appleSdk;
    gnum4 = pkgs.gnum4;
  };
  metal-apple-samples = callPackage ../../pkgs/gpu/metal-apple-samples.nix {
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    unzip = pkgs.unzip;
  };
  metalObjc = callPackage ../../pkgs/gpu/metal-objc-pd.nix {
    llvm = self.llvmDrivers.dev;
    # compiles and links against AppKit only, the real framework comes from the image at run time
    appkit = self.appkit-sdk;
    vulkanHeaders = pkgs.vulkan-headers;
  };
  mps = callPackage ../../pkgs/gpu/mps.nix {
    src = ../../../src/Frameworks/MetalPerformanceShaders;
  };
  mslc = callPackage ../../pkgs/gpu/mslc.nix { };
  mslc-pd = callPackage ../../pkgs/gpu/mslc-pd.nix {
    clangHeaders = pkgs.llvmPackages_21.clang-unwrapped;
  };
  nvidia580 = callPackage ../../pkgs/gpu/nvidia-580.nix { };
  nvidiaDrmSrc = callPackage ../../pkgs/gpu/nvidia-drm-src.nix { };
  nvidiaUvmSrc = callPackage ../../pkgs/gpu/nvidia-uvm-src.nix { };
  nvidiaLinuxRoot = callPackage ../../pkgs/gpu/nvidia-linux-root.nix {
    linuxPkgs = pkgs;
    libxcb = pkgs.libxcb;
      vulkan-tools = pkgs.vulkan-tools;
    virglrenderer = pkgs.virglrenderer.overrideAttrs (o: {
      patches = (o.patches or [ ]) ++ [ ../../pkgs/gpu/virglrenderer-host-pointer.patch ];
    });
    vulkan-loader = pkgs.vulkan-loader;
  };
  pd-metal-surface = callPackage ../../pkgs/gpu/pd-metal-surface.nix {
    vulkanHeaders = pkgs.vulkan-headers;
  };
  pdgltri = callPackage ../../pkgs/gpu/pdgltri.nix {
    mesa = self.mesaDefaultBuild;
    appleSdk = pkgs.appleSdk;
  };
  pdnvprobe = callPackage ../../pkgs/gpu/pdnvprobe.nix {
    appleSdk = pkgs.appleSdk;
  };
  pdnvvk = callPackage ../../pkgs/gpu/pdnvvk.nix { };
  spirvCross = callPackage ../../pkgs/gpu/spirv-cross-pd.nix { };
  glfw = callPackage ../../pkgs/gpu/glfw-pd.nix {
    inherit (pkgs.glfw) src version;
    xHeaders = [ self.libX11SharedBuild self.libXextSharedBuild self.libXrenderSharedBuild self.libXrandrSharedBuild
                    self.libXfixesSharedBuild self.libXiSharedBuild self.libXcursorSharedBuild pkgs.libXinerama ];
    compatInclude = ../../../nix/pkgs/wayland/pd-compat-include;
    inherit (pkgs) xorgproto;
  };
  gluBuild = callPackage ../../pkgs/mesa/glu.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    mesa = self.mesaBuild;
    inherit (pkgs) meson ninja pkg-config;
    appleSdk = pkgs.appleSdk;
  };
  libdisplayInfo = callPackage ../../pkgs/mesa/libdisplay-info.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    inherit (pkgs) libdisplay-info hwdata;
    appleSdk = pkgs.appleSdk;
    meson = pkgs.meson;
    ninja = pkgs.ninja;
  };
  llvmDrivers = callPackage ../../pkgs/mesa/llvm-drivers.nix {
    inherit (pkgs) appleSdk ldid;
  };
  mesaBuild = callPackage ../../pkgs/mesa/mesa.nix {
    llvm = self.llvmDrivers.dev;
    nativeMesonTools = self.nativeMesonToolsDir;
    libX11 = self.libX11SharedBuild;
    libXext = self.libXextSharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    virglWinsysSrc = ../../../nix/pkgs/mesa/virgl-puredarwin;
    virglAbiHeader = ../../../src/Kernel/Extensions/VirtIO/IOVirtIOGPU/IOVirtIOGPU3DShared.h;
    inherit (pkgs) meson ninja pkg-config python3 bison flex xorgproto xtrans;
    appleSdk = pkgs.appleSdk;
    libelf = pkgs.libelf;
      libdrmAmdgpu = null;
  };
  mesaDemos = callPackage ../../pkgs/mesa/mesa-demos.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    mesa = self.mesaBuild;
    openglFramework = self.openglFrameworkBuild;
    inherit (pkgs) meson ninja pkg-config xorgproto xtrans;
    appleSdk = pkgs.appleSdk;
    wayland = pkgs.wayland;
    waylandProtocols = null;
    waylandScanner = null;
    xkbcommon = null;
  };
  metal-pd = callPackage ../../pkgs/gpu/metal-pd.nix {
    llvm = self.llvmDrivers.dev;
    vulkanHeaders = pkgs.vulkan-headers;
    inherit (pkgs) spirv-headers glm stb xxd;
  };
  venus-tests = callPackage ../../pkgs/gpu/venus-tests.nix {
    vulkanHeaders = pkgs.vulkan-headers;
    inherit (pkgs) glslang;
  };
  vulkan-tools = callPackage ../../pkgs/mesa/vulkan-tools.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    vulkanTools = pkgs.vulkan-tools;
    vulkanHeaders = pkgs.vulkan-headers;
    libX11 = self.libX11SharedBuild;
    libXext = self.libXextSharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    libXrandr = self.libXrandrSharedBuild;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  vulkanLoader = callPackage ../../pkgs/mesa/vulkan-loader.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    vulkanLoader = pkgs.vulkan-loader;
    vulkanHeaders = pkgs.vulkan-headers;
    libX11 = self.libX11SharedBuild;
    libxcb = self.libxcbSharedBuild;
    libXau = self.libXauSharedBuild;
    libXdmcp = self.libXdmcpSharedBuild;
    libXrandr = self.libXrandrSharedBuild;
    libXrender = self.libXrenderSharedBuild;
    inherit (pkgs) xorgproto;
    appleSdk = pkgs.appleSdk;
    cmake = pkgs.cmake;
    ninja = pkgs.ninja;
  };
  gluNox = self.gluBuild.override { mesa = self.mesa; };
  libva = callPackage ../../pkgs/gpu/libva.nix {
    nativeMesonTools = self.nativeMesonToolsDir;
    appleSdk = pkgs.appleSdk;
    libdrm = self.libdrmAmdgpu;
    src = pkgs.libva-minimal.src;
    version = pkgs.libva-minimal.version;
    inherit (pkgs) meson ninja pkg-config;
  };
  mesaAmdgpu = self.mesaNox.override {
                withAmdgpuDrm = true;
                libdrmAmdgpu = self.libdrmAmdgpu;
                libelf = self.libelf;
                libva = self.libva;
              };
  mesaDemosNox = self.mesaDemos.override {
                withX11 = false;
                mesa = self.mesaNox;
                openglFramework = self.openglFrameworkNox;
                wayland = self.wayland;
                xkbcommon = self.xkbcommonNoxBuild;
                waylandScanner = self.waylandScanner;
                waylandProtocols = self.waylandProtocols;
                libX11 = null; libXext = null; libxcb = null; libXau = null;
                libXdmcp = null; xorgproto = null; xtrans = null;
              };
  mesaGpu = self.mesaAmdgpu.override {
              withIntelDrm = true;
              withNouveauDrm = true;
              withNvk = true;
              rustDarwin = self.ladybird-rust;
              rust-bindgen = pkgs.rust-bindgen-unwrapped;
              inherit (pkgs) rust-cbindgen;
              clangResourceDir = "${pkgs.clang}/resource-root";
              withVirgl = true;
              virglDrm = true;
              mesaClcTools = pkgs.mesa.cross_tools;
            };
  mesaHeaders = callPackage ../../pkgs/mesa/mesa-headers.nix { mesa = self.mesaNox; };
  mesaNox = self.mesaBuild.override {
                withX11 = false;
                libX11 = null; libXext = null; libxcb = null; libXau = null;
                libXdmcp = null; libXxf86vm = null; xorgproto = null; xtrans = null;
              };
  metalAppleSamplesNox = self.metal-apple-samples.override { metalObjc = self.metalObjcPdNox; };
  metalObjcPdNox = self.metalObjc.override {
                vulkanLoader = self.vulkanLoaderNox;
                metalPd = self.metalPdNox;
              };
  metalPdNox = self.metal-pd.override { vulkanLoader = self.vulkanLoaderNox; };
  mpsNox = self.mps.override { metalObjc = self.metalObjcPdNox; };
  venusTestsNox = self.venus-tests.override { vulkanLoader = self.vulkanLoaderNox; };
  vulkanLoaderNox = self.vulkanLoader.override {
                withX11 = false;
                libX11 = null; libxcb = null; libXau = null; libXdmcp = null;
                libXrandr = null; libXrender = null; xorgproto = null;
              };
  vulkanToolsNox = self.vulkan-tools.override {
                withX11 = false;
                vulkanLoader = self.vulkanLoaderNox;
                libX11 = null; libXext = null; libxcb = null; libXau = null;
                libXdmcp = null; libXrandr = null; xorgproto = null;
              };
  pdVirglShim = (self.mkPureDarwin {
                pname = "puredarwin-pd-virgl-shim";
                src = self.userlandSourceFor "puredarwin-pd-virgl-shim-source" [ "Graphics/pd-virgl-shim" ];
                buildTargets = [ "pd_virgl_shim" ];
                enableProjects = false;
                enableKernel = false;
                enableLibraries = false;
                installUserland = false;
                installKernel = false;
                # links only libSystem's exports, so the link stub, an edit to libSystem's code leaves Mesa alone
                prebuiltLibSystem = self.libSystemForLink;
              }).overrideAttrs (old: {
                installPhase = ''
                  runHook preInstall
                  mkdir -p $out/usr/lib $out/include
                  ar=${self.darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-ar
                  mkdir -p repack && ( cd repack && \
                    "$ar" x ../build-nix/src/Userspace/Graphics/pd-virgl-shim/libpd_virgl_shim.a )
                  ${self.darwinCrossToolchain}/bin/x86_64-apple-darwin20.4-clang \
                    -dynamiclib -fuse-ld=${self.nativeLd}/bin/ld -nostdlib \
                    -L${self.libSystemForLink}/usr/lib \
                    -Wl,-install_name,/usr/lib/libpd_virgl_shim.dylib \
                    -Wl,-platform_version,macos,26.5,26.5 -Wl,-fixup_chains \
                    repack/*.o -lSystem \
                    -o $out/usr/lib/libpd_virgl_shim.dylib
                  cp src/Libraries/PDVirglShim/include/pd_virgl_shim.h $out/include/
                  runHook postInstall
                '';
              });
}
