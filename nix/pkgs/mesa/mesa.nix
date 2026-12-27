# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, glslang
, spirv-tools
, lib
, fetchurl
, meson
, ninja
, pkg-config
, python3
, bison
, flex
, nativeMesonTools
, ldid
, darwinCrossToolchain
, nativeLd
, libSystem
, libcxxDylib
, libcxxabiDylib
, llvm
, libxshmfence
, zlib
, expat
, libX11 ? null
, libXext ? null
, libxcb ? null
, libXau ? null
, libXdmcp ? null
, libXxf86vm ? null
, xorgproto ? null
, xtrans ? null
, wayland
, waylandProtocols
, waylandScanner
, pdVirglShim
, virglWinsysSrc
, corefoundation
, iokit
, virglAbiHeader
  # Wayland-only build: no x11 platform, no GLX, and no X11 library anywhere in
  # the closure. See the with_dri patch in postPatch for why that needs help.
, withX11 ? true
# radv on the amdgpu kernel driver through /dev/dri, instead of the IOKit
# virgl path; Darwin is treated as a drm system for this build
, withAmdgpuDrm ? false
# crocus (gen4-7), iris (gen8+) and anv (gen9+ vulkan + vulkan video) for i915,
# their CL kernels compile with the host's mesa_clc
, withIntelDrm ? false
# freedreno on the msm kernel driver through /dev/dri (adreno), the same drm platform as amdgpu
, withMsmDrm ? false
# Gallium Asahi on a passed-through Linux render node.
, withAsahiDrm ? false
# gallium panfrost on PDDRMpanfrost through /dev/dri (mali bifrost), its precompiled kernels
# built with the host's mesa_clc and panfrost_compile
, withPanfrostDrm ? false
# gallium nouveau on the nouveau kernel driver through /dev/dri, next to the amdgpu and intel drivers
, withNouveauDrm ? false
# NVK next to the other vulkan drivers, after Tristan Ross's arm64 build of it. Its shader compiler is Rust,
# which needs these four
, withNvk ? false
, rustDarwin ? null
, rust-bindgen ? null
, rust-cbindgen ? null
# clang's builtin headers for the unwrapped bindgen, matching its libclang
, clangResourceDir ? null
# virgl next to the drm drivers
, withVirgl ? false
# virgl through the upstream drm winsys on the virtio_gpu drm node (PDDRMvirtio), as Linux does,
# in place of PD's IOKit winsys and its shim
, virglDrm ? false
# host mesa_clc and vtn_bindgen2, crocus precompiles its CL kernels with them
, mesaClcTools ? null
, libdrmAmdgpu ? null
, libva ? null
, libelf ? null
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
}:

let
  targetInfo = import ../../lib/target-info.nix targetTriple;

  pythonEnv = python3.withPackages (ps: [ ps.mako ps.pyyaml ps.setuptools ]);

  # /dev/dri drivers: Darwin is a drm system, libdrm comes from PD's /dev/dri build
  drm = withAmdgpuDrm || withMsmDrm || withNouveauDrm || withAsahiDrm || withPanfrostDrm;
  virgl = withVirgl || !drm;

  rustTarget = if targetInfo.mesonCpuFamily == "aarch64" then "aarch64-apple-darwin" else "x86_64-apple-darwin";
  # rustc links through the cross clang, which needs the same flags as the C link
  rustLinkArgs = lib.concatMapStringsSep ", " (arg: "'-C', 'link-arg=${arg}'") [
    "-isysroot" "$DARWIN_SDK_ROOT" "-mmacosx-version-min=26.5" "-fuse-ld=${nativeLd}/bin/ld" "-nostdlib"
    "-L${libSystem}/usr/lib" "-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib"
    "-Wl,-platform_version,macos,26.5,26.5" "-Wl,-fixup_chains" "-lSystem"
  ];
  # the crates mesa's subprojects name, for --wrap-mode=nodownload
  nvkCrates = map ({ name, version, sha256 }: fetchurl {
    url = "https://crates.io/api/v1/crates/${name}/${version}/download";
    name = "${name}-${version}.tar.gz";
    inherit sha256;
  }) [
    { name = "paste"; version = "1.0.14"; sha256 = "de3145af08024dea9fa9914f381a17b8fc6034dfb00f3a84013f7ff43f29ed4c"; }
    { name = "proc-macro2"; version = "1.0.86"; sha256 = "5e719e8df665df0d1c8fbfd238015744736151d4445ec0836b8e628aae103b77"; }
    { name = "quote"; version = "1.0.35"; sha256 = "291ec9ab5efd934aaf503a6466c5d5251535d108ee747472c3977cc5acc868ef"; }
    { name = "rustc-hash"; version = "2.1.1"; sha256 = "357703d41365b4b27c590e3ed91eabb1b663f07c4c084095e60cbed4362dff0d"; }
    { name = "syn"; version = "2.0.87"; sha256 = "25aa4ce346d03a6dcd68dd8b4010bcb74e54e62c90c573f394c46eae99aba32d"; }
    { name = "unicode-ident"; version = "1.0.12"; sha256 = "3354b9ac3fae1ff6755cb6db53683adb661634f67557942dea4facebec0fee4b"; }
  ];

  depIncludes = lib.optionals withAmdgpuDrm [
    "-I${libelf}/usr/include"
  ] ++ lib.optionals drm [
    "-I${libdrmAmdgpu}/include"
    "-I${libdrmAmdgpu}/include/libdrm"
  ] ++ [
    "-I${lib.getDev zlib}/include"
    "-I${lib.getDev expat}/include"
    "-I${llvm}/usr/include"
    "-I${corefoundation}/include"
  ] ++ map (p: "-I${lib.getDev p}/include") xDeps;
  depLibs = lib.optionals withAmdgpuDrm [
    "-L${libelf}/usr/lib"
  ] ++ lib.optionals drm [
    "-L${libdrmAmdgpu}/lib"
  ] ++ [
    "-L${zlib}/lib"
    "-L${expat}/lib"
    "-L${llvm}/usr/lib"
    "-L${corefoundation}/usr/lib"
    "-F${iokit}/System/Library/Frameworks"
    "-Wl,-framework,IOKit"
    "-lCoreFoundation"
    "-L${wayland}/lib"
  ];

  xDeps = [ wayland waylandProtocols ]
    ++ lib.optionals withX11 [ libX11 libXext libxcb libXau libXdmcp libXxf86vm
                               xorgproto xtrans libxshmfence ];
  xPkgConfigPath = lib.concatMapStringsSep ":"
    (p: "${p}/lib/pkgconfig:${p}/share/pkgconfig")
    (xDeps ++ lib.optional drm libdrmAmdgpu)
    + lib.optionalString withAmdgpuDrm ":${libelf}/usr/lib/pkgconfig";
in
stdenv.mkDerivation rec {
  pname = "puredarwin-mesa${lib.optionalString (!withX11) "-nox"}${lib.optionalString withAmdgpuDrm "-amdgpu"}${lib.optionalString withIntelDrm "-intel"}${lib.optionalString withNouveauDrm "-nouveau"}${lib.optionalString withNvk "-nvk"}${lib.optionalString withMsmDrm "-msm"}${lib.optionalString withAsahiDrm "-asahi"}${lib.optionalString withPanfrostDrm "-panfrost"}${lib.optionalString (withVirgl && drm) "-virgl"}";
  version = "26.1.6";

  # archive.mesa3d.org and the rest of freedesktop have been unreachable, so
  # Debian's pool is listed first - its .orig tarball is upstream's, unpacking
  # to the same mesa-<version>/ layout. Upstream stays as a fallback for when
  # it comes back.
  src = fetchurl {
    urls = [
      "http://deb.debian.org/debian/pool/main/m/mesa/mesa_${version}.orig.tar.xz"
      "https://archive.mesa3d.org/mesa-${version}.tar.xz"
    ];
    sha256 = "01l62p9a90rwnhmgp975h752ixxdpfi518ddp4n2w08y1y5bi5jj";
  };

  nativeBuildInputs = [ meson ninja pkg-config pythonEnv bison flex glslang spirv-tools waylandScanner ]
    ++ lib.optional (withIntelDrm || withAsahiDrm || withPanfrostDrm || withNvk) mesaClcTools
    ++ lib.optionals withNvk [ rustDarwin rust-bindgen rust-cbindgen ];
  buildInputs = [ zlib expat ];

  postPatch = ''
    patchShebangs .
  '' + lib.optionalString (withAsahiDrm || withMsmDrm) ''
    # Honeykrisp and Turnip use DRM image modifiers, from the vulkan runtime's vk_image: without it on Darwin
    # vk_common_GetImageDrmFormatModifierPropertiesEXT is missing, its weak entry point binds to NULL, and the
    # wayland WSI called NULL creating a swapchain image
    substituteInPlace src/vulkan/runtime/vk_image.h src/vulkan/runtime/vk_image.c \
      --replace-fail '#if DETECT_OS_LINUX || DETECT_OS_BSD' '#if DETECT_OS_LINUX || DETECT_OS_BSD || DETECT_OS_APPLE'
    # and Turnip keeps the modifier it chose under the same guard: without it the image reports
    # DRM_FORMAT_MOD_INVALID and the WSI's lookup of that in the compositor's list ran off its end
    ${lib.optionalString withMsmDrm ''
    substituteInPlace src/freedreno/vulkan/tu_image.cc \
      --replace-fail '#if DETECT_OS_LINUX || DETECT_OS_BSD' '#if DETECT_OS_LINUX || DETECT_OS_BSD || DETECT_OS_APPLE'
    ''}
  '' + lib.optionalString withNouveauDrm ''
    # prefer Zink over NVK from Ada onwards, with NOUVEAU_USE_ZINK=1 for earlier GPUs
    substituteInPlace src/loader/loader.c \
      --replace-fail 'r.value >= 0x160)' 'r.value >= ${if withNvk then "0x190" else "0x1a0"})'
  '' + lib.optionalString withAsahiDrm ''
    # As with RADV, Honeykrisp dispatch tables use optional weak entrypoints.
    substituteInPlace src/asahi/vulkan/meson.build \
      --replace-fail 'link_args: [ld_args_build_id],' "link_args: [ld_args_build_id, '-Wl,-undefined,dynamic_lookup'],"
    # Mesa reads LC_UUID as the build ID on Mach-O and pads it for the cache key.
    substituteInPlace src/asahi/vulkan/hk_instance.c \
      --replace-fail 'if (build_id_len < BUILD_ID_EXPECTED_HASH_LENGTH)' \
                     'if (build_id_len < (DETECT_OS_APPLE ? 16 : BUILD_ID_EXPECTED_HASH_LENGTH))'
    substituteInPlace src/asahi/vulkan/hk_physical_device.c \
      --replace-fail '#include "hk_private.h"' '#include "hk_private.h"
    #include <errno.h>
    #include <xf86drmPuredarwin.h>' \
      --replace-fail 'int fd = open(path, O_RDWR | O_CLOEXEC);' 'int fd = open(path, O_RDWR | O_CLOEXEC);
       bool opened_by_iokit = false;
       if (fd < 0 && (errno == EACCES || errno == EPERM)) {
          fd = drmPuredarwinOpenRenderNode(path);
          opened_by_iokit = fd >= 0;
       }' \
      --replace-fail 'if (stat(drm_device->nodes[DRM_NODE_RENDER], &st))' \
                     'if (opened_by_iokit ? fstat(fd, &st) : stat(path, &st))'
    # Prefer GL over Honeykrisp for Asahi render nodes after user and driconf overrides.
    substituteInPlace src/loader/loader.c \
      --replace-fail '      driver = loader_get_kernel_driver_name(fd);' \
                     '      driver = loader_get_kernel_driver_name(fd);
      if (driver && strcmp(driver, "asahi") == 0) {
         free(driver);
         return strdup("zink");
      }'
    mkdir -p compat/sys
    printf '#include <sys/types.h>\n' > compat/sys/sysmacros.h
    cat > compat/asahi-darwin.h <<'EOF'
    #undef _GNU_SOURCE
    #ifndef _IOC_SIZE
    #define _IOC_SIZE(command) (((command) >> 16) & 0x1fff)
    #endif
    EOF
  '' + ''

    patch -p1 < ${./mesa-virgl-darwin.patch}
    # a CGL context may be current on several threads, EGL refuses the second one
    patch -p1 < ${./mesa-shared-context.patch}

    # The XFIXES QueryVersion reply is dereferenced without a NULL check, unlike
    # the DRI3/Present queries right above it, so a server that advertises
    # XFIXES but does not answer the version request takes every Vulkan X11
    # client down. Guard it the way its neighbours already are.
    substituteInPlace src/vulkan/wsi/wsi_common_x11.c \
      --replace 'wsi_conn->has_xfixes = (ver_reply->major_version >= 2);' \
                'wsi_conn->has_xfixes = ver_reply != NULL && (ver_reply->major_version >= 2);'
    # the Present version reply has the same hole: a client whose connection Xlib owns (GLFW) gets NULL
    substituteInPlace src/vulkan/wsi/wsi_common_x11.c \
      --replace-fail 'has_present_v1_2 =
            (ver_reply->major_version' 'has_present_v1_2 = ver_reply != NULL &&
            (ver_reply->major_version' \
      --replace-fail 'has_present_v1_4 =
            (ver_reply->major_version' 'has_present_v1_4 = ver_reply != NULL &&
            (ver_reply->major_version'

    # Mesa equates "darwin" with "macOS running XQuartz" and picks the applegl
    # DRI platform, whose GLX provider is a client of libXplugin - an XQuartz
    # private library that cannot exist here, so libGL comes out with an
    # unsatisfiable /usr/lib/libXplugin.1.dylib dependency and nothing that
    # links it can be loaded at all. pseudo-drm is the platform for exactly
    # this shape: real X11, no KMS/DRM device underneath.
  '' + (if drm then ''
    # /dev/dri is a real drm device here, so Darwin takes the drm platform
    substituteInPlace meson.build \
      --replace-fail "  with_dri_platform = 'apple'" \
                     "  with_dri_platform = 'drm'" \
      --replace-fail "'android', 'managarm'].contains(host_machine.system())" \
                     "'android', 'managarm', 'darwin'].contains(host_machine.system())" \
      --replace-fail "llvm_modules += ['amdgpu', 'bitreader', 'ipo']" \
                     "llvm_modules += amd_with_llvm ? ['amdgpu', 'bitreader', 'ipo'] : []"
  '' else ''
    substituteInPlace meson.build \
      --replace "  with_dri_platform = 'apple'" \
                "  with_dri_platform = 'pseudo-drm'"
  '') + ''
    # __PAGEZERO makes mincore(0) succeed on darwin, misreading wl_egl_window.version (3) as a pointer
    substituteInPlace src/egl/main/eglglobals.c \
      --replace-fail "if (p == NULL)" "if (addr < page_size)"

    # darwin eglplatform.h uses 32-bit int for EGLNativeDisplayType, truncating wl_display*
    substituteInPlace include/EGL/eglplatform.h \
      --replace-fail "typedef int   EGLNativeDisplayType;" \
                     "typedef void *EGLNativeDisplayType;"

  '' + lib.optionalString (!withX11) ''
    # with_dri is what EGL requires, and Mesa only sets it from
    # system_has_kms_drm (false on Darwin) or glx=='dri' - and glx=dri in turn
    # demands the x11 platform. That circle forces X11 into an otherwise
    # Wayland-only build. Darwin already gets the pseudo-drm DRI platform
    # above, so let it reach the same with_dri via the egl branch instead.
    substituteInPlace meson.build \
      --replace "if with_gallium and (system_has_kms_drm or (freedreno_kmds.contains('kgsl') and with_gallium_zink))" \
                "if with_gallium and (system_has_kms_drm or host_machine.system() == 'darwin' or (freedreno_kmds.contains('kgsl') and with_gallium_zink))"

    # Mesa only builds a desktop GL library as part of the GLX target, so
    # disabling GLX leaves libEGL/libGLESv2 and no libGL at all. The dispatch
    # generator already has an "opengl" target (libglvnd's libOpenGL set: every
    # desktop entry point, no GLX), so build that as libGL alongside es2api.
    mkdir -p src/mesa/glapi/openglapi
    cp ${./openglapi/meson.build} src/mesa/glapi/openglapi/meson.build
    cp ${./openglapi/libopengl_public.c} src/mesa/glapi/openglapi/libopengl_public.c
    # Appended rather than spliced into the gles2 block: by the end of
    # src/meson.build every variable the target needs (shared_glapi_lib,
    # glapi_xml_py_deps, inc_mesa, gl_priv_libs) is already in scope.
    echo "subdir('mesa/glapi/openglapi')" >> src/meson.build
  '' + lib.optionalString withMsmDrm ''
    # freedreno sizes its buffer cache from linux's sysinfo, mesa's own portable call works here
    substituteInPlace src/gallium/drivers/freedreno/freedreno_screen.c \
      --replace-fail '#include <sys/sysinfo.h>' '#include "util/os_misc.h"' \
      --replace-fail 'struct sysinfo si;' 'uint64_t ram = 0;' \
      --replace-fail 'sysinfo(&si);' 'os_get_total_physical_memory(&ram);' \
      --replace-fail 'screen->ram_size = si.totalram;' 'screen->ram_size = ram;'
    # turnip: darwin has no pthread_condattr_setclock. Only the kgsl backend (not built) times out on
    # timeline_cond, so skip it on apple, as mesa's own util/cnd_monotonic.c does
    substituteInPlace src/freedreno/vulkan/tu_device.cc \
      --replace-fail '   if (pthread_condattr_setclock(&condattr, CLOCK_MONOTONIC) != 0) {' \
                     '#if DETECT_OS_APPLE
       if (0) {
    #else
       if (pthread_condattr_setclock(&condattr, CLOCK_MONOTONIC) != 0) {
    #endif'
    # turnip opens the device's primary node as the VK_KHR_display fd. PDDRMmsm's card node has no KMS (the
    # display is PDDRMFramebuffer's), so drmModeGetResources fails there and every display query answered
    # VK_ERROR_OUT_OF_HOST_MEMORY (vulkaninfo). Keep the fd only for a KMS node:
    # without one, KHR_display reports no displays, as it does for lavapipe
    substituteInPlace src/freedreno/vulkan/tu_knl.cc \
      --replace-fail '#include "util/libdrm.h"' '#include "util/libdrm.h"
    #include <xf86drmMode.h>' \
      --replace-fail '      master_fd = open(primary_path, O_RDWR | O_CLOEXEC);' \
                     '      master_fd = open(primary_path, O_RDWR | O_CLOEXEC);
          if (DETECT_OS_APPLE && master_fd >= 0 && !drmIsKMS(master_fd)) {
             close(master_fd);
             master_fd = -1;
          }'
    # as with radv and honeykrisp, turnip's dispatch tables name optional entry points (and per-chip
    # template variants) as weak symbols; on mach-o those link only as flat lookups, missing ones bind to NULL
    substituteInPlace src/freedreno/vulkan/meson.build \
      --replace-fail "link_args : [vulkan_icd_link_args, ld_args_bsymbolic, ld_args_gc_sections, ld_args_build_id]," \
                     "link_args : [vulkan_icd_link_args, ld_args_bsymbolic, ld_args_gc_sections, ld_args_build_id, '-Wl,-undefined,dynamic_lookup'],"
  '' + lib.optionalString drm ''
    # the few files that call ppoll take it from a small compat header
    cp ${./amdgpu-puredarwin/pd_mesa_compat.h} src/util/pd_mesa_compat.h
    for f in src/gallium/drivers/llvmpipe/lp_fence.c src/loader/loader_wayland_helper.c; do
      sed -i '0,/^#include/s//#include "util\/pd_mesa_compat.h"\n#include/' "$f"
    done
    # addrlib's __APPLE__ branches are for Apple's own driver build, PD takes
    # the ordinary userspace path that HAVE_TSERVER also selects
    sed -i -e 's/defined(__APPLE__) && !defined(HAVE_TSERVER)/0/' \
           -e 's/!defined(__APPLE__) || defined(HAVE_TSERVER)/1/' \
      src/amd/addrlib/inc/addrtypes.h src/amd/addrlib/src/core/addrcommon.h
    # PD's drm answers DRM_CAP_PRIME like Linux, without it EGL refuses dma-buf imports
    substituteInPlace src/gallium/auxiliary/util/u_screen.c \
      --replace-fail "(DETECT_OS_LINUX || DETECT_OS_BSD || DETECT_OS_MANAGARM)" \
                     "(DETECT_OS_LINUX || DETECT_OS_BSD || DETECT_OS_MANAGARM || DETECT_OS_APPLE)"
    # PD's kernel answers the kcmp file comparison through a private fcntl
    python3 -c 'import sys; p=sys.argv[1]; s=open(p).read(); s=s.replace("#ifdef SYS_kcmp\n   return syscall", "#if DETECT_OS_APPLE\n   return fcntl(fd1, 0x5044 /* F_PD_SAMEFILE */, fd2);\n#elif defined(SYS_kcmp)\n   return syscall"); open(p, "w").write(s)' src/util/os_file.c
    grep -q F_PD_SAMEFILE src/util/os_file.c
    # radv's layer tables name optional entry points as weak symbols; on
    # mach-o those link only as flat lookups, and the missing ones bind to NULL
    substituteInPlace src/amd/vulkan/meson.build \
      --replace-fail "ld_args_build_id, ld_args_bsymbolic, ld_args_gc_sections, vulkan_icd_link_args," \
                     "ld_args_build_id, ld_args_bsymbolic, ld_args_gc_sections, vulkan_icd_link_args, '-Wl,-undefined,dynamic_lookup',"
    '' + lib.optionalString withNvk ''
    substituteInPlace src/nouveau/vulkan/meson.build \
      --replace-fail 'link_args: [ld_args_build_id, ld_args_bsymbolic, ld_args_gc_sections],' \
                     "link_args: [ld_args_build_id, ld_args_bsymbolic, ld_args_gc_sections, '-Wl,-undefined,dynamic_lookup'],"
    # devfs puts the clone slot above the low eight bits of the DRM minor, even for stat(path).
    # Report the stable minor in VK_EXT_physical_device_drm and match it in Zink and Wayland.
    substituteInPlace src/nouveau/vulkan/nvk_physical_device.c \
      --replace-fail '#include <sys/sysmacros.h>' '#include <sys/types.h>' \
      --replace-fail 'minor(nvkmd->drm.render_dev);' 'minor(nvkmd->drm.render_dev) & 0xff;' \
      --replace-fail 'minor(nvkmd->drm.primary_dev);' 'minor(nvkmd->drm.primary_dev) & 0xff;'
    substituteInPlace src/gallium/drivers/zink/zink_screen.c \
      --replace-fail 'drm_props.renderMajor == dev_major &&' 'drm_props.hasRender && drm_props.renderMajor == dev_major &&' \
      --replace-fail 'drm_props.renderMinor == dev_minor)' '(drm_props.renderMinor & 0xff) == (dev_minor & 0xff))'
    substituteInPlace src/vulkan/wsi/wsi_common_wayland.c \
      --replace-fail 'minor(display->main_device) == wsi_wl->wsi->drm_info.renderMinor' \
                     '(minor(display->main_device) & 0xff) == (wsi_wl->wsi->drm_info.renderMinor & 0xff)' \
      --replace-fail 'minor(display->main_device) == wsi_wl->wsi->drm_info.primaryMinor' \
                     '(minor(display->main_device) & 0xff) == (wsi_wl->wsi->drm_info.primaryMinor & 0xff)'
    # A fallback to LINEAR is valid when allocating storage. An imported dma-buf
    # already has a layout, including its stride, and must keep the explicit modifier.
    substituteInPlace src/gallium/drivers/zink/zink_resource.c \
      --replace-fail '   if (!success)
          return roc_fail_and_free_object;

       if (ici.tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT && srgb &&' \
                     '   if (!success || (winsys_modifier &&
                        (ici.tiling != VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT ||
                         mod != alloc_info->whandle->modifier)))
          return roc_fail_and_free_object;

       if (ici.tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT && srgb &&'
    # NIL computes the pitch of block-linear images. A foreign pitch that NIL
    # cannot represent must fail the import instead of tripping its assertion.
    substituteInPlace src/nouveau/vulkan/nvk_image.c \
      --replace-fail '.explicit_row_stride_B = explicit_row_stride_B[plane],' \
                     '.explicit_row_stride_B = image->vk.drm_format_mod == DRM_FORMAT_MOD_LINEAR ? explicit_row_stride_B[plane] : 0,' \
      --replace-fail '   const enum pipe_format plane0_format = image->planes[0].nil.format.p_format;' \
                     '   for (uint8_t plane = 0; plane < image->plane_count; plane++) {
          if (explicit_row_stride_B[plane] &&
              explicit_row_stride_B[plane] != image->planes[plane].nil.levels[0].row_stride_B)
             return vk_error(dev, VK_ERROR_INVALID_DRM_FORMAT_MODIFIER_PLANE_LAYOUT_EXT);
       }

       const enum pipe_format plane0_format = image->planes[0].nil.format.p_format;'
    # KHR_display needs atomic KMS. Nouveau defaults to legacy KMS, where the missing CRTC_ID
    # connector property made display enumeration return VK_ERROR_OUT_OF_HOST_MEMORY.
    substituteInPlace src/nouveau/vulkan/nvkmd/nouveau/nvkmd_nouveau_pdev.c \
      --replace-fail '   /* TODO: Test if the FD is usable? */' '   if (fd >= 0 && drmSetClientCap(fd, DRM_CLIENT_CAP_ATOMIC, 1) != 0) {
          close(fd);
          fd = -1;
       }'
    substituteInPlace src/nouveau/vulkan/nvk_instance.c \
      --replace-fail 'if (build_id_len < BUILD_ID_EXPECTED_HASH_LENGTH)' \
                     'if (build_id_len < (DETECT_OS_APPLE ? 16 : BUILD_ID_EXPECTED_HASH_LENGTH))'
    mkdir -p subprojects/packagecache
    ${lib.concatMapStrings (crate: "cp ${crate} subprojects/packagecache/${crate.name}\n    ") nvkCrates}
    '' + lib.optionalString withIntelDrm ''
    # Implement util/futex on Darwin using XNU __ulock_wait / __ulock_wake for ANV
    substituteInPlace src/util/futex.h \
      --replace-fail "#elif defined(__OpenBSD__)" "#elif defined(__OpenBSD__) || defined(__APPLE__)"
    python3 -c '
import sys
p = sys.argv[1]
s = open(p).read()
darwin = """#elif defined(__APPLE__)
#include <errno.h>
#include <stdint.h>
#include <time.h>

extern int __ulock_wait(uint32_t op, void *addr, uint64_t val, uint32_t timeout_us);
extern int __ulock_wake(uint32_t op, void *addr, uint64_t wake_val);

int futex_wake(uint32_t *addr, int32_t count)
{
   return __ulock_wake(1u /* UL_COMPARE_AND_WAIT */ | (count == 1 ? 0u : 0x100u /* ULF_WAKE_ALL */), addr, 0);
}

int futex_wait(uint32_t *addr, int32_t value, const struct timespec *timeout)
{
   uint32_t us = 0;
   if (timeout != NULL) {
      struct timespec now;
      clock_gettime(CLOCK_MONOTONIC, &now);
      int64_t diff_us = (int64_t)(timeout->tv_sec - now.tv_sec) * 1000000 +
                        (int64_t)(timeout->tv_nsec - now.tv_nsec) / 1000;
      if (diff_us <= 0) { errno = ETIMEDOUT; return -1; }
      us = diff_us > 0xffffffffLL ? 0xffffffffu : (uint32_t)diff_us;
   }
   return __ulock_wait(1u /* UL_COMPARE_AND_WAIT */, addr, (uint64_t)value, us);
}

#elif defined(_WIN32)"""
assert "#elif defined(_WIN32)" in s
open(p, "w").write(s.replace("#elif defined(_WIN32)", darwin, 1))
' src/util/futex.c
    # PureDarwin is a DRM system; ANV uses vk_image.drm_format_mod
    substituteInPlace src/vulkan/runtime/vk_image.h src/vulkan/runtime/vk_image.c \
      --replace-fail "#if DETECT_OS_LINUX || DETECT_OS_BSD" "#if DETECT_OS_LINUX || DETECT_OS_BSD || DETECT_OS_APPLE"
    # Mach-O LC_UUID is 16 bytes (vs ELF SHA1 20 bytes), same as Honeykrisp
    substituteInPlace src/intel/vulkan/anv_physical_device.c \
      --replace-fail "if (build_id_len < BUILD_ID_EXPECTED_HASH_LENGTH)" \
                     "if (build_id_len < (DETECT_OS_APPLE ? 16 : BUILD_ID_EXPECTED_HASH_LENGTH))"
    # Skip opening non-Intel, non-virtio PCI DRM nodes in ANV (Mesa 26.1 opens before checking vendor_id)
    substituteInPlace src/intel/vulkan/anv_physical_device.c \
      --replace-fail "fd = open(path, O_RDWR | O_CLOEXEC);" \
                     "if (!(drm_device->available_nodes & (1 << DRM_NODE_RENDER)) || (drm_device->bustype == DRM_BUS_PCI && drm_device->deviceinfo.pci->vendor_id != 0x8086 && drm_device->deviceinfo.pci->vendor_id != 0x1af4)) return VK_ERROR_INCOMPATIBLE_DRIVER; fd = open(path, O_RDWR | O_CLOEXEC);"
    # Mach-O uses LC_UUID in src/util/build_id.c instead of ELF dl_iterate_phdr
    substituteInPlace meson.build \
      --replace-fail "elif with_intel_vk or with_intel_hasvk" \
                     "elif (with_intel_vk or with_intel_hasvk) and host_machine.system() != 'darwin'"
    # the same two changes for hasvk, the driver for haswell and broadwell
    substituteInPlace src/intel/vulkan_hasvk/anv_device.c \
      --replace-fail "if (build_id_len < BUILD_ID_EXPECTED_HASH_LENGTH)" \
                     "if (build_id_len < (DETECT_OS_APPLE ? 16 : BUILD_ID_EXPECTED_HASH_LENGTH))"
    substituteInPlace src/intel/vulkan_hasvk/meson.build \
      --replace-fail "link_args : [vulkan_icd_link_args, ld_args_build_id," \
                     "link_args : [vulkan_icd_link_args, '-Wl,-undefined,dynamic_lookup', ld_args_build_id,"
    substituteInPlace src/intel/vulkan/meson.build \
      --replace-fail "link_args : [vulkan_icd_link_args, ld_args_build_id, ld_args_bsymbolic, ld_args_gc_sections]," \
                     "link_args : [vulkan_icd_link_args, ld_args_build_id, ld_args_bsymbolic, ld_args_gc_sections, '-Wl,-undefined,dynamic_lookup'],"
    
  '' + ''
    # darwin traps EL0 reads of CTR_EL0 (SCTLR_EL1.UCT clear, as Apple's kernel has it): the cache
    # geometry comes from hw.cachelinesize instead. Turnip read it at device creation and died of SIGILL
    python3 ${./patch-cache-ops-darwin.py} src/util/cache_ops_aarch64.c ${./cache_ops_darwin_ctr.c}
    grep -q hw.cachelinesize src/util/cache_ops_aarch64.c
    # zink runs on PD's own vulkan devices (venus, lavapipe), not MoltenVK, so the darwin branch that demands
    # MoltenVK headers and objective-c mode goes, and the MoltenVK includes stay off
    substituteInPlace src/gallium/drivers/zink/meson.build \
      --replace-fail "if host_machine.system() == 'darwin'" "if false"
    for f in src/gallium/drivers/zink/zink_resource.c src/gallium/drivers/zink/zink_screen.c \
             src/gallium/drivers/zink/zink_instance.py; do
      substituteInPlace "$f" --replace-quiet '#ifdef __APPLE__' '#if defined(__APPLE__) && defined(PD_ZINK_MOLTENVK)'
    done
    # PureDarwin's DRM layer supports DMA-BUF file descriptors and sync ioctls.
    substituteInPlace src/gallium/drivers/zink/zink_screen.c \
      --replace-fail '#if defined(HAVE_LIBDRM) && (DETECT_OS_LINUX || DETECT_OS_BSD)' \
                     '#if defined(HAVE_LIBDRM) && (DETECT_OS_LINUX || DETECT_OS_BSD || DETECT_OS_APPLE)'
    substituteInPlace src/gallium/drivers/zink/zink_resource.c \
      --replace-fail '#if !defined(__APPLE__)' '#if !defined(__APPLE__) || defined(HAVE_LIBDRM)'
    # A vtest Vulkan device has no DRM render node. Use fd-less Zink for Wayland
    # clients and honor explicit Zink requests on the surfaceless platform (CGL).
    substituteInPlace src/egl/drivers/dri2/egl_dri2.h \
      --replace-fail 'dri2_detect_swrast_kopper(_EGLDisplay *disp);' \
                     'dri2_detect_swrast_kopper(_EGLDisplay *disp);
    bool dri2_zink_uses_vtest(_EGLDisplay *disp);'
    substituteInPlace src/egl/drivers/dri2/egl_dri2.c \
      --replace-fail 'void
    dri2_detect_swrast_kopper(_EGLDisplay *disp)' 'bool
    dri2_zink_uses_vtest(_EGLDisplay *disp)
    {
       static const struct debug_control vn_options[] = {
          { "vtest", 1 },
          { NULL, 0 },
       };
       const char *driver = debug_get_option("GALLIUM_DRIVER", NULL);
       const char *override = debug_get_option("MESA_LOADER_DRIVER_OVERRIDE", NULL);

       if (disp->Options.ForceSoftware || _eglHasAttrib(disp, EGL_DEVICE_EXT))
          return false;
       if (override || driver) {
          if (strcmp(override ? override : driver, "zink") != 0)
             return false;
       } else if (disp->Platform != _EGL_PLATFORM_WAYLAND) {
          return false;
       }

       return parse_debug_string(debug_get_option("VN_DEBUG", NULL), vn_options) & 1;
    }

    void
    dri2_detect_swrast_kopper(_EGLDisplay *disp)'
    substituteInPlace src/egl/drivers/dri2/platform_surfaceless.c \
      --replace-fail '   driver_loaded = surfaceless_probe_device(disp, disp->Options.ForceSoftware,
                                                disp->Options.Zink);' \
                     '   if (dri2_zink_uses_vtest(disp)) {
          disp->Options.Zink = EGL_TRUE;
          driver_loaded = surfaceless_probe_device_sw(disp);
       } else {
          driver_loaded = surfaceless_probe_device(disp, disp->Options.ForceSoftware,
                                                   disp->Options.Zink);
       }'
    substituteInPlace src/egl/drivers/dri2/platform_wayland.c \
      --replace-fail '   if (!dri2_setup_device(disp, disp->Options.ForceSoftware)) {' \
                     '   if (!dri2_setup_device(disp, disp->Options.ForceSoftware ||
                                             dri2_zink_uses_vtest(disp))) {' \
      --replace-fail 'dri2_initialize_wayland(_EGLDisplay *disp)
    {
       if (disp->Options.ForceSoftware)' 'dri2_initialize_wayland(_EGLDisplay *disp)
    {
       if (dri2_zink_uses_vtest(disp)) {
          disp->Options.Zink = EGL_TRUE;
          return dri2_initialize_wayland_swrast(disp);
       }
       if (disp->Options.ForceSoftware)'

    # with no DRM device zink takes the first device the loader lists and drops it when that is a CPU one,
    # so a lavapipe listed before venus would turn zink off. take the first non-CPU device instead
    substituteInPlace src/gallium/drivers/zink/zink_screen.c \
      --replace-fail '      VkPhysicalDevice pdev;
          unsigned pdev_count = 1;
          VkResult result = VKSCR(EnumeratePhysicalDevices)(screen->instance, &pdev_count, &pdev);' \
                         '      VkPhysicalDevice pdev, pdevs[16];
          unsigned pdev_count = 16;
          VkResult result = VKSCR(EnumeratePhysicalDevices)(screen->instance, &pdev_count, pdevs);
          pdev = pdev_count ? pdevs[0] : VK_NULL_HANDLE;
          for (unsigned i = 0; i < pdev_count; i++) {
             VkPhysicalDeviceProperties p;
             VKSCR(GetPhysicalDeviceProperties)(pdevs[i], &p);
             if (p.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) {
                pdev = pdevs[i];
                break;
             }
          }'
  '' + lib.optionalString (virgl && virglDrm) ''
    # upstream's drm and vtest winsys build as they are, libdrm is already a dependency here

    # virgl hands neuswc the host resource id to scan out, as the IOKit winsys did
    # the drm winsys hands out its host resource id, the driver cannot see its hw_res layout
    cat >> src/gallium/winsys/virgl/drm/virgl_drm_winsys.c <<'EOF'

uint32_t virgl_pd_res_handle(struct virgl_hw_res *res);

uint32_t
virgl_pd_res_handle(struct virgl_hw_res *res)
{
   return res ? res->res_handle : 0;
}
EOF
    cat >> src/gallium/drivers/virgl/virgl_resource.c <<'EOF'

uint32_t virgl_pd_res_handle(struct virgl_hw_res *res);
void virgl_pd_init_interop(struct pipe_screen *screen);

static uint32_t
virgl_pd_interop_export_object(struct pipe_screen *screen, struct pipe_resource *res,
                               uint32_t size, void *data, bool *need_export_dmabuf)
{
   uint32_t id = virgl_pd_res_handle(virgl_resource(res)->hw_res);

   *need_export_dmabuf = false;
   if (size < sizeof(id) || !id)
      return 0;
   memcpy(data, &id, sizeof(id));
   return sizeof(id);
}

void
virgl_pd_init_interop(struct pipe_screen *screen)
{
   screen->interop_export_object = virgl_pd_interop_export_object;
}
EOF
    substituteInPlace src/gallium/drivers/virgl/virgl_resource.c \
      --replace-fail '    screen->resource_get_handle = virgl_resource_get_handle;' \
                     '    screen->resource_get_handle = virgl_resource_get_handle;
    { void virgl_pd_init_interop(struct pipe_screen *); virgl_pd_init_interop(screen); }'
  '' + lib.optionalString (virgl && !virglDrm) ''
    substituteInPlace src/gallium/drivers/virgl/meson.build \
      --replace-fail "dependencies : [dep_libdrm, idep_mesautil" "dependencies : [idep_mesautil" \
      --replace-fail "if not with_platform_windows" "if not with_platform_windows and host_machine.system() != 'darwin'"
    substituteInPlace src/gallium/meson.build \
      --replace-fail "  if not with_platform_windows
    subdir('winsys/virgl/drm')" "  if not with_platform_windows and host_machine.system() != 'darwin'
    subdir('winsys/virgl/drm')"
    substituteInPlace src/gallium/drivers/virgl/virgl_context.c \
      --replace-fail '#ifndef _WIN32
#include <libsync.h>' '#if !defined(_WIN32) && !defined(__APPLE__)
#include <libsync.h>'
    mkdir -p src/gallium/winsys/virgl/puredarwin
    cp ${virglWinsysSrc}/virgl_puredarwin_winsys.c src/gallium/winsys/virgl/puredarwin/
    cp ${virglWinsysSrc}/virgl_puredarwin_public.h src/gallium/winsys/virgl/puredarwin/
    cp ${pdVirglShim}/include/pd_virgl_shim.h src/gallium/winsys/virgl/puredarwin/
    cp ${virglAbiHeader} src/gallium/winsys/virgl/puredarwin/IOVirtIOGPU3DShared.h

    # gl interop hands neuswc the host resource id to scan out, virgl had no interop_export_object
    # so st fell back to resource_get_handle, which this winsys does not have
    cat >> src/gallium/drivers/virgl/virgl_resource.c <<'EOF'

uint32_t virgl_puredarwin_res_handle(struct virgl_hw_res *res);
void virgl_pd_init_interop(struct pipe_screen *screen);

static uint32_t
virgl_pd_interop_export_object(struct pipe_screen *screen, struct pipe_resource *res,
                               uint32_t size, void *data, bool *need_export_dmabuf)
{
   uint32_t id = virgl_puredarwin_res_handle(virgl_resource(res)->hw_res);

   *need_export_dmabuf = false;
   if (size < sizeof(id) || !id)
      return 0;
   memcpy(data, &id, sizeof(id));
   return sizeof(id);
}

void
virgl_pd_init_interop(struct pipe_screen *screen)
{
   screen->interop_export_object = virgl_pd_interop_export_object;
}
EOF
    substituteInPlace src/gallium/drivers/virgl/virgl_resource.c \
      --replace-fail '    screen->resource_get_handle = virgl_resource_get_handle;' \
                     '    screen->resource_get_handle = virgl_resource_get_handle;
    { void virgl_pd_init_interop(struct pipe_screen *); virgl_pd_init_interop(screen); }'

    # Two changes beyond swapping vtest for our winsys. The wrap returns NULL
    # when IOVirtIOGPU has no 3D user client (real hardware, or virtio-gpu
    # without virgl), and virgl_create_screen() is not prepared for that - so
    # guard it. And virgl only ever got picked when GALLIUM_DRIVER named it,
    # which left every default launch on llvmpipe; adding it to the implicit
    # list ahead of llvmpipe makes it the preference while still falling
    # through when the device is not there. LIBGL_ALWAYS_SOFTWARE still forces
    # software, and an explicit GALLIUM_DRIVER still wins outright.
    helper=src/gallium/auxiliary/target-helpers/inline_sw_helper.h
    for helper in src/gallium/auxiliary/target-helpers/inline_sw_helper.h \
                  src/gallium/auxiliary/target-helpers/sw_helper.h; do
      substituteInPlace "$helper" \
      --replace '#include "virgl/vtest/virgl_vtest_public.h"' \
                '#include "virgl/puredarwin/virgl_puredarwin_public.h"' \
      --replace 'vws = virgl_vtest_winsys_wrap(winsys);' \
                'vws = virgl_puredarwin_winsys_wrap(winsys);' \
      --replace 'screen = virgl_create_screen(vws, NULL);' \
                'screen = vws ? virgl_create_screen(vws, NULL) : NULL;' \
      --replace '      "llvmpipe",' \
                '#if defined(GALLIUM_VIRGL)
      (sw_vk || only_sw) ? "" : "virpipe",
#endif
      "llvmpipe",'
    done

    # llvmpipe's screen-creation branch also accepts the EMPTY driver name, and
    # the candidate list starts with $GALLIUM_DRIVER - empty whenever the user
    # has not asked for anything - so llvmpipe was created on the very first
    # iteration and the virpipe entry added below it was never reached. That is
    # why GALLIUM_DRIVER=virpipe gave the host GPU but the default did not.
    # Match its own name only: an unset GALLIUM_DRIVER now falls through to
    # virpipe, and back to llvmpipe when virgl is unavailable (the wrap returns
    # NULL without an IOVirtIOGPU 3D device, e.g. on real hardware).
    # LIBGL_ALWAYS_SOFTWARE still forces software via the only_sw guard.
    substituteInPlace src/gallium/auxiliary/target-helpers/sw_helper.h \
      --replace 'if (screen == NULL && (strcmp(driver, "llvmpipe") == 0 || !driver[0]))' \
                'if (screen == NULL && strcmp(driver, "llvmpipe") == 0)'

    # The DRI helper still contains the Linux virtio-gpu entry point even
    # though the Darwin virgl build intentionally omits the DRM winsys.
    # Leave the descriptor as a stub on Darwin; the PureDarwin winsys is
    # selected through the software frontend below.
    drmhelper=src/gallium/auxiliary/target-helpers/drm_helper.h
    substituteInPlace "$drmhelper" \
      --replace '#if defined(GALLIUM_VIRGL)' \
                '#if defined(GALLIUM_VIRGL) && !defined(__APPLE__)'

    dritarget=src/gallium/targets/dri/meson.build
    substituteInPlace "$dritarget" \
      --replace "files('dri_target.c')," \
                "files('dri_target.c', '../../winsys/virgl/puredarwin/virgl_puredarwin_winsys.c')," \
      --replace "include_directories('../../frontends/dri')," \
                "include_directories('../../frontends/dri'), include_directories('../../winsys/virgl/puredarwin'), inc_virtio," \
      --replace 'gallium_dri_ld_args = [cc.get_supported_link_arguments' \
                "gallium_dri_ld_args = ['-L${pdVirglShim}/usr/lib', '-lpd_virgl_shim'] + [cc.get_supported_link_arguments"

    xmeson=src/gallium/targets/libgl-xlib/meson.build
    substituteInPlace $xmeson \
      --replace "files('xlib.c')," \
                "files('xlib.c', '../../winsys/virgl/puredarwin/virgl_puredarwin_winsys.c')," \
      --replace 'gallium_xlib_ld_args = []' \
                "gallium_xlib_ld_args = ['-L${pdVirglShim}/usr/lib', '-lpd_virgl_shim']" \
      --replace "include_directories('../../frontends/glx/xlib')," \
                "include_directories('../../frontends/glx/xlib'), include_directories('../../winsys/virgl/puredarwin'), inc_virtio,"
  '';

  configurePhase = ''
    runHook preConfigure
    export PATH="${llvm}/usr/bin:${nativeMesonTools}/bin:${waylandScanner}/bin:$PATH"

    mkdir -p sdk
    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    export PKG_CONFIG_PATH="${lib.getDev zlib}/lib/pkgconfig:${lib.getDev expat}/lib/pkgconfig:${xPkgConfigPath}${lib.optionalString (libva != null) ":${libva}/usr/lib/pkgconfig"}"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"
  '' + lib.optionalString withNvk ''
    # rustc rejects a repeated -l that has link modifiers, and meson repeats static deps like zlib
    cat > rustc-darwin <<'EOF'
    #!${stdenv.shell}
    seen=" "
    args=()
    for arg in "$@"; do
      case "$arg" in
        -l*)
          case "$seen" in *" $arg "*) continue ;; esac
          seen="$seen$arg "
          ;;
      esac
      args+=("$arg")
    done
    exec ${rustDarwin}/bin/rustc "''${args[@]}"
    EOF
    chmod +x rustc-darwin
    # meson gives bindgen only the defines. bindgen is unwrapped, so it sees no build machine headers
    export BINDGEN_EXTRA_CLANG_ARGS="--target=${rustTarget} -mmacosx-version-min=26.5 -isysroot $DARWIN_SDK_ROOT -resource-dir=${clangResourceDir} -I${libSystem}/usr/include ${lib.concatStringsSep " " depIncludes}"
  '' + ''
    # meson asks for wayland-scanner as a native dependency, so it resolves
    # through the build machine's pkg-config rather than the cross one above.
    export PKG_CONFIG_PATH_FOR_BUILD="${waylandScanner}/lib/pkgconfig"
    export PKG_CONFIG_LIBDIR_FOR_BUILD="${waylandScanner}/lib/pkgconfig"

    cat > puredarwin-cross.ini <<EOF
[binaries]
c = '${darwinCrossToolchain}/bin/${targetTriple}-clang'
cpp = '${darwinCrossToolchain}/bin/${targetTriple}-clang++'
objc = '${darwinCrossToolchain}/bin/${targetTriple}-clang'
objcpp = '${darwinCrossToolchain}/bin/${targetTriple}-clang++'
ar = '${darwinCrossToolchain}/bin/${targetTriple}-ar'
strip = '${darwinCrossToolchain}/bin/${targetTriple}-strip'
pkg-config = '${pkg-config}/bin/pkg-config'
install_name_tool = '${darwinCrossToolchain}/bin/${targetTriple}-install_name_tool'
llvm-config = '${llvm}/usr/bin/llvm-config'${lib.optionalString withNvk "\nrust = ['$PWD/rustc-darwin', '--target', '${rustTarget}', ${rustLinkArgs}]"}

[built-in options]
c_args = [${lib.optionalString withAsahiDrm "'-I$PWD/compat', '-include', '$PWD/compat/asahi-darwin.h', "}'-isysroot', '$DARWIN_SDK_ROOT', '-mmacosx-version-min=26.5', '-Qunused-arguments', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-fno-stack-protector', '-I${libSystem}/usr/include', ${lib.concatMapStringsSep ", " (s: "'${s}'") depIncludes}]
objc_args = ['-isysroot', '$DARWIN_SDK_ROOT', '-mmacosx-version-min=26.5', '-Qunused-arguments', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-fno-stack-protector', '-I${libSystem}/usr/include', ${lib.concatMapStringsSep ", " (s: "'${s}'") depIncludes}]
cpp_args = ['-isysroot', '$DARWIN_SDK_ROOT', '-mmacosx-version-min=26.5', '-Qunused-arguments', '-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=0', '-fno-stack-protector', '-nostdinc++', '-I${libcxxDylib}/usr/include/c++/v1', '-I${libSystem}/usr/include', ${lib.concatMapStringsSep ", " (s: "'${s}'") depIncludes}]
c_link_args = ['-isysroot', '$DARWIN_SDK_ROOT', '-mmacosx-version-min=26.5', '-fuse-ld=${nativeLd}/bin/ld', '-nostdlib', '-L${libSystem}/usr/lib', ${lib.concatMapStringsSep ", " (s: "'${s}'") depLibs}, '-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib', '-Wl,-platform_version,macos,26.5,26.5', '-Wl,-fixup_chains', '-lSystem']
objc_link_args = ['-isysroot', '$DARWIN_SDK_ROOT', '-mmacosx-version-min=26.5', '-fuse-ld=${nativeLd}/bin/ld', '-nostdlib', '-L${libSystem}/usr/lib', ${lib.concatMapStringsSep ", " (s: "'${s}'") depLibs}, '-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib', '-Wl,-platform_version,macos,26.5,26.5', '-Wl,-fixup_chains', '-lSystem']
cpp_link_args = ['-isysroot', '$DARWIN_SDK_ROOT', '-mmacosx-version-min=26.5', '-fuse-ld=${nativeLd}/bin/ld', '-nostdlib', '-L${libSystem}/usr/lib', '-L${libcxxDylib}/usr/lib', '-L${libcxxabiDylib}/usr/lib', ${lib.concatMapStringsSep ", " (s: "'${s}'") depLibs}, ${lib.optionalString withX11 "'-L${libXau}/lib', '-L${libXdmcp}/lib', "} '-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib', '-Wl,-platform_version,macos,26.5,26.5', '-Wl,-fixup_chains', ${lib.optionalString withX11 "'-lXau', '-lXdmcp', "}'-lc++', '-lc++abi', '-lSystem']

[host_machine]
system = 'darwin'
subsystem = 'macos'
cpu_family = '${targetInfo.mesonCpuFamily}'
cpu = '${targetInfo.mesonCpu}'
endian = '${targetInfo.mesonEndian}'

[properties]
needs_exe_wrapper = true
EOF

    # glx-direct: direct contexts are the only ones that can work. The module
    # the X server loads for AIGLX is Mesa's "dril" stub, whose
    # createNewContext returns NULL by design, so an indirect context cannot be
    # created at all (and the server then crashes destroying it)
    # the sandbox has no network: an optional dependency meson would fetch a wrap for (freedreno's
    # libarchive) is left out instead of failing the configure
    meson setup build \
      --wrap-mode=nodownload \
      --cross-file puredarwin-cross.ini \
      --prefix=$out/usr \
      --libdir=lib \
      --buildtype=release \
      -Ddefault_library=shared \
      -Dgallium-drivers=${if withAsahiDrm then "llvmpipe,softpipe,asahi,zink" else if withPanfrostDrm then "llvmpipe,softpipe,panfrost" else if withMsmDrm then "llvmpipe,softpipe,freedreno" else if withNouveauDrm && !withAmdgpuDrm then "llvmpipe,softpipe,nouveau" else if withAmdgpuDrm then "llvmpipe,softpipe,radeonsi,r600,zink${lib.optionalString withIntelDrm ",crocus,iris"}${lib.optionalString withNouveauDrm ",nouveau"}${lib.optionalString withVirgl ",virgl"}" else "llvmpipe,softpipe,virgl,zink"} \
      -Dvulkan-drivers=${if withAmdgpuDrm then "swrast,amd${lib.optionalString withIntelDrm ",intel,intel_hasvk"}${lib.optionalString withNvk ",nouveau"}" else if withAsahiDrm then "swrast,asahi" else if withMsmDrm then "swrast,freedreno" else "swrast"} \
      ${lib.optionalString withMsmDrm "-Dfreedreno-kmds=msm"} \
      ${lib.optionalString withAmdgpuDrm "-Damd-use-llvm=false"} \
      ${lib.optionalString (withIntelDrm || withAsahiDrm || withPanfrostDrm || withNvk) "-Dmesa-clc=system"} \
      ${lib.optionalString withNvk "--wrap-mode=nodownload"} \
      ${lib.optionalString (withAsahiDrm || withPanfrostDrm) "-Dprecomp-compiler=system --wrap-mode=nodownload"} \
      -Dplatforms=${if withX11 then "x11,wayland" else "wayland"} \
      -Dopengl=true \
      -Dgles1=disabled \
      -Dgles2=enabled \
      -Dglx=${if withX11 then "dri" else "disabled"} \
      -Dglx-direct=true \
      -Degl=enabled \
      -Dgbm=disabled \
      -Dllvm=enabled \
      -Dshared-llvm=enabled \
      ${lib.optionalString withAmdgpuDrm "-Dvideo-codecs=all"} \
      -Dgallium-va=${if (withAmdgpuDrm && libva != null) then "enabled" else "disabled"} \
      ${lib.optionalString (withAmdgpuDrm && libva != null) "-Dva-libs-path=lib/dri"} \
      -Dgallium-rusticl=false \
      -Dglvnd=false \
      -Dlmsensors=disabled \
      -Dzstd=disabled \
      -Dvalgrind=disabled \
      -Dlibunwind=disabled \
      -Dxlib-lease=disabled \
      -Dbuild-tests=false

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C build
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    ninja -C build install

    # Re-root the install_names at /usr/lib (image layout) and rewrite any
    # @rpath refs, same postInstall dance as libepoxy.nix.
    INSTALL_NAME_TOOL="${nativeMesonTools}/bin/install_name_tool"
    dylibs=$(find "$out/usr/lib" -maxdepth 1 -name "*.dylib" -not -type l)
    for dylib in $dylibs; do
      base=$(basename "$dylib")
      "$INSTALL_NAME_TOOL" -id "/usr/lib/$base" "$dylib" || true
    done
    allfiles=$(
      [ ! -d "$out/usr/bin" ] || find "$out/usr/bin" -type f
      [ ! -d "$out/usr/lib" ] || find "$out/usr/lib" -type f
    )
    for f in $allfiles; do
      for dylib in $dylibs; do
        base=$(basename "$dylib")
        # Rewrite both @rpath and absolute-store-path refs (meson records inter-
        # library deps like libGL -> libglapi by their $out build path) to the
        # image layout so they resolve from /usr/lib at runtime.
        "$INSTALL_NAME_TOOL" -change "@rpath/$base" "/usr/lib/$base" "$f" 2>/dev/null || true
        "$INSTALL_NAME_TOOL" -change "$out/usr/lib/$base" "/usr/lib/$base" "$f" 2>/dev/null || true
      done
    done

    # The EGL Wayland platform links libwayland-client directly, and that one
    # comes from another package, so the loop above never sees it. It installs
    # at /lib on the image, not /usr/lib.
    for f in $allfiles; do
      for dylib in ${wayland}/lib/*.dylib; do
        [ -e "$dylib" ] || continue
        base=$(basename "$dylib")
        "$INSTALL_NAME_TOOL" -change "@rpath/$base" "/lib/$base" "$f" 2>/dev/null || true
      done
    done

    # libdrm and its amdgpu and nouveau parts are @rpath-named too and sit at /lib on the image,
    # libgallium would not load without them
    ${lib.optionalString (libdrmAmdgpu != null) ''
    for f in $allfiles; do
      for dylib in ${libdrmAmdgpu}/lib/*.dylib; do
        [ -e "$dylib" ] || continue
        base=$(basename "$dylib")
        "$INSTALL_NAME_TOOL" -change "@rpath/$base" "/lib/$base" "$f" 2>/dev/null || true
      done
    done
    ''}

    # The generated ICD manifest points library_path at the store path, which
    # does not exist on the guest. The loader accepts a bare filename and then
    # resolves it the way dlopen would, i.e. from /usr/lib.
    for icd in "$out"/usr/share/vulkan/icd.d/*.json; do
      [ -e "$icd" ] || continue
      sed -i "s|\"library_path\": \".*/\([^/]*\.dylib\)\"|\"library_path\": \"/usr/lib/\1\"|" "$icd"
      # Keep system driver metadata alongside the libraries for Darwin clients.
      install -Dm644 "$icd" "$out/usr/lib/vulkan/icd.d/''${icd##*/}"
    done

    while IFS= read -r -d "" dylib; do
      ${ldid}/bin/ldid -S "$dylib"
    done < <(find "$out/usr/lib" -type f -name '*.dylib' -print0)

    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Mesa native Radeon, virgl and software rendering for PureDarwin";
    platforms = platforms.unix;
  };
}
