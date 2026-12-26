# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, src
, version
, meson
, ninja
, pkg-config
, python3
, bison
, flex
, glslang
, nativeMesonTools
, darwinCrossToolchain
, nativeLd
, libSystem
, libcxxDylib
, libcxxabiDylib
, zlib
, libdrmVirtgpu
  # mesa on the stock libdrm and the virtio-gpu drm node (PDDRMvirtio), libdrmVirtgpu is then PD's libdrm
, directDrm ? false
, targetTriple ? "x86_64-apple-darwin20.4"
, appleSdk
  # x11 wsi over the shared guest x libraries, no dri3 on PD, so frames go through the software path
, withX11 ? false
, libX11 ? null
, libxcb ? null
, libXau ? null
, libXdmcp ? null
, libxshmfence ? null
, xorgproto ? null
  # wayland wsi (wl_shm through the same software path), for CAMetalLayer on PD's Wayland windows
, withWayland ? false
, wayland ? null
, waylandProtocols ? null
, waylandScanner ? null
}:

# mesa's venus vulkan driver alone: vulkan commands are serialized to the host's virglrenderer and run on
# the host gpu. it reaches IOVirtIOGPU's venus client through libdrm-virtgpu
let
  targetInfo = import ../../lib/target-info.nix targetTriple;
  pythonEnv = python3.withPackages (ps: [ ps.mako ps.pyyaml ps.packaging ps.setuptools ]);
  sdk = "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk";
  q = s: "'${s}'";
  commonArgs = [
    "-isysroot" sdk "-mmacosx-version-min=26.5" "-Qunused-arguments"
    "-U_FORTIFY_SOURCE" "-D_FORTIFY_SOURCE=0" "-fno-stack-protector"
    "-I${libSystem}/usr/include" "-I${lib.getDev zlib}/include" "-I@COMPAT@"
  ] ++ map (d: "-I${lib.getDev d}/include") xDeps;
  linkArgs = [
    "-isysroot" sdk "-mmacosx-version-min=26.5" "-fuse-ld=${nativeLd}/bin/ld" "-nostdlib"
    "-L${libSystem}/usr/lib" "-L${zlib}/lib"
    "-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib"
    "-Wl,-platform_version,macos,26.5,26.5" "-Wl,-fixup_chains"
  ] ++ map (d: "-L${d}/lib") xDeps;
  xDeps = lib.optionals withX11 [ libX11 libxcb libXau libXdmcp libxshmfence xorgproto ]
    ++ lib.optionals withWayland [ wayland waylandProtocols ];
  wsiPlatforms = lib.concatStringsSep "," (lib.optional withX11 "x11" ++ lib.optional withWayland "wayland");
  xPkgConfigPath = lib.concatMapStrings (d: ":${lib.getDev d}/lib/pkgconfig:${lib.getDev d}/share/pkgconfig") xDeps;
  list = l: lib.concatMapStringsSep ", " q l;
in
stdenv.mkDerivation {
  pname = "puredarwin-mesa-venus${lib.optionalString withX11 "-x11"}${lib.optionalString withWayland "-wayland"}";
  inherit version src;

  nativeBuildInputs = [ meson ninja pkg-config pythonEnv bison flex glslang ] ++ lib.optional withWayland waylandScanner;

  postPatch = ''
    patchShebangs .

    # linux headers the driver includes: the uapi's _BITULL and __u types
    mkdir -p compat/linux
    printf '#ifndef _BITULL\n#define _BITULL(x) (1ULL << (x))\n#endif\n' > compat/linux/const.h
    printf '#include <stdint.h>\n' > compat/linux/types.h

    # no kms on darwin, but the virtgpu backend talks to IOVirtIOGPU through a libdrm shim
    python3 - <<'PY'
    import re
    p = 'meson.build'
    s = open(p).read()
    old = "if system_has_kms_drm\n  dep_libdrm = dependency("
    assert s.count(old) == 1
    s = s.replace(old, "if system_has_kms_drm or (host_machine.system() == 'darwin' and with_virtio_vk)\n  dep_libdrm = dependency(")
    s = s.replace("required : with_dri2 or with_dri or with_gbm,", "required : with_dri2 or with_dri or with_gbm or not system_has_kms_drm,", 1)
    open(p, 'w').write(s)

    p = 'src/virtio/vulkan/meson.build'
    s = open(p).read()
    old = "if system_has_kms_drm\n  libvn_files += files('vn_renderer_virtgpu.c')"
    assert s.count(old) == 1
    s = s.replace(old, "if system_has_kms_drm or host_machine.system() == 'darwin'\n  libvn_files += files('vn_renderer_virtgpu.c')")
    open(p, 'w').write(s)

    # mesa maps blobs with mmap on the drm fd, on PD that goes through the user client
    if ${if directDrm then "False" else "True"}:
        p = 'src/virtio/vulkan/vn_renderer_virtgpu.c'
        s = open(p).read()
        old = '#include <xf86drm.h>\n'
        assert s.count(old) == 1
        s = s.replace(old, old + '#ifdef __APPLE__\n#include "pd_virtgpu_drm.h"\n#define mmap pd_drm_mmap\n#define munmap pd_drm_munmap\n#endif\n')
        open(p, 'w').write(s)

    # darwin has no SOCK_CLOEXEC, the vtest socket is only used with VN_DEBUG=vtest
    p = 'src/virtio/vulkan/vn_renderer_vtest.c'
    s = open(p).read()
    s = s.replace('SOCK_STREAM | SOCK_CLOEXEC', 'SOCK_STREAM')
    open(p, 'w').write(s)

    # Darwin's SYS_gettid reads overridden credentials. Use the full Mach
    # thread ID for WSI queue ownership and the ring watchdog.
    from pathlib import Path

    vn = Path('src/virtio/vulkan')
    replacements = {
        'vn_common.h': [
            ('#include <sys/syscall.h>', '#if DETECT_OS_APPLE\n#include <pthread.h>\n#endif\n#include <sys/syscall.h>'),
            ('atomic_int tid;', '_Atomic uint64_t tid;'),
            ('static inline pid_t\nvn_gettid(void)', 'static inline uint64_t\nvn_gettid(void)'),
            ('   return GetCurrentThreadId();', """   return GetCurrentThreadId();
    #elif DETECT_OS_APPLE
       uint64_t tid;
       pthread_threadid_np(NULL, &tid);
       return tid;"""),
        ],
        'vn_common.c': [('pid_t tid = vn_gettid();', 'uint64_t tid = vn_gettid();')],
        'vn_queue.h': [
            ('pid_t tid;', '_Atomic uint64_t tid;'),
            ('bool initialized;', 'atomic_bool initialized;'),
            ('bool pending;', 'atomic_bool pending;'),
        ],
        'vn_device.c': [
            ('   vn_cached_storage_init(&queue->storage, &dev->base.vk.alloc);', """   atomic_init(&queue->async_present.tid, 0);
       atomic_init(&queue->async_present.initialized, false);
       atomic_init(&queue->async_present.pending, false);
       vn_cached_storage_init(&queue->storage, &dev->base.vk.alloc);"""),
        ],
        'vn_wsi.c': [
            # Inspect the request only from the worker. Other callers must
            # take the queue mutex even while the worker is presenting.
            ('queue->async_present.tid != vn_gettid())',
             'queue->async_present.tid != vn_gettid() ||\n       !queue->async_present.info)'),
            ('const pid_t tid = vn_gettid();', 'const uint64_t tid = vn_gettid();'),
            ('dev->queues[i].async_present.tid == tid) {',
             'dev->queues[i].async_present.tid == tid &&\n          dev->queues[i].async_present.info) {'),
            ('   queue->async_present.initialized = true;\n', ""),
            # The caller owns thread creation and publishes initialized only
            # after it can join the worker, even if cloning the request fails.
            ("""                        queue) != thrd_success)
             return VK_ERROR_OUT_OF_HOST_MEMORY;""", """                        queue) != thrd_success) {
             cnd_destroy(&queue->async_present.cond);
             mtx_destroy(&queue->async_present.mutex);
             simple_mtx_destroy(&queue->async_present.queue_mutex);
             return VK_ERROR_OUT_OF_HOST_MEMORY;
          }
          queue->async_present.initialized = true;"""),
            ("""      queue->async_present.pending = true;
          cnd_signal(&queue->async_present.cond);""", """      if (queue->async_present.info) {
             queue->async_present.pending = true;
             cnd_signal(&queue->async_present.cond);
          } else {
             result = VK_ERROR_OUT_OF_HOST_MEMORY;
          }"""),
        ],
    }
    for name, changes in replacements.items():
        p = vn / name
        s = p.read_text()
        for old, new in changes:
            assert s.count(old) == 1, (name, old)
            s = s.replace(old, new)
        p.write_text(s)
    PY

    # Software WSI on vtest uses a CPU-visible Vulkan staging buffer. On the
    # server it may be backed by an imported host pointer, which Vulkan
    # disallows for dedicated allocations.
    python3 - <<'PY'
    from pathlib import Path

    p = Path('src/virtio/vulkan/vn_device_memory.c')
    s = p.read_text()
    old = """   if (VN_PERF(NO_ASYNC_MEM_ALLOC)) {
          return vn_call_vkAllocateMemory(dev->primary_ring, dev_handle,
                                          alloc_info, NULL, &mem_handle);
       }"""
    new = """   const bool vtest_wsi = VN_DEBUG(VTEST) &&
          vk_find_struct_const(alloc_info->pNext, WSI_MEMORY_ALLOCATE_INFO_MESA);
       VkMemoryAllocateInfo vtest_info;
       if (vtest_wsi &&
           !vk_find_struct_const(alloc_info->pNext, EXPORT_MEMORY_ALLOCATE_INFO) &&
           !__vk_find_struct((void *)alloc_info->pNext,
                             VK_STRUCTURE_TYPE_IMPORT_MEMORY_RESOURCE_INFO_MESA)) {
          const VkMemoryDedicatedAllocateInfo *dedicated =
             vk_find_struct_const(alloc_info->pNext, MEMORY_DEDICATED_ALLOCATE_INFO);
          if (dedicated && alloc_info->pNext == dedicated && dedicated->buffer) {
             vtest_info = *alloc_info;
             vtest_info.pNext = dedicated->pNext;
             alloc_info = &vtest_info;
          }
       }

       /* A failed WSI allocation must reach the client before it requests a blob. */
       if (vtest_wsi || VN_PERF(NO_ASYNC_MEM_ALLOC)) {
          return vn_call_vkAllocateMemory(dev->primary_ring, dev_handle,
                                          alloc_info, NULL, &mem_handle);
       }"""
    assert s.count(old) == 1
    p.write_text(s.replace(old, new))
    PY

    # A missing mappable feedback buffer need not prevent vtest from creating
    # a semaphore or fence. Venus can poll the corresponding Vulkan objects.
    python3 - <<'PY'
    from pathlib import Path

    p = Path('src/virtio/vulkan/vn_queue.c')
    s = p.read_text()
    for kind in ('FENCE', 'SEMAPHORE'):
        start = s.index('vn_feedback_pool_alloc(&dev->feedback_pool, VN_FEEDBACK_TYPE_' + kind + ')')
        old = 'if (!slot)\n      return VK_ERROR_OUT_OF_HOST_MEMORY;'
        pos = s.index(old, start)
        s = s[:pos] + s[pos:].replace(
            old, 'if (!slot)\n      return VN_DEBUG(VTEST) ? VK_SUCCESS : VK_ERROR_OUT_OF_HOST_MEMORY;', 1
        )
    p.write_text(s)

    p = Path('src/virtio/vulkan/vn_feedback.c')
    s = p.read_text()
    old = """vn_feedback_buffer_create(pool->dev, pool->size, pool->alloc, &fb_buf);
       if (result != VK_SUCCESS)
          return result;"""
    # Preserve the allocation/map result in VN_DEBUG=result before the
    # caller translates failure to a missing feedback slot.
    assert s.count(old) == 1
    p.write_text(s.replace(old, old.replace('return result;', 'return vn_error(pool->dev->instance, result);')))
    PY

    # null semaphore handles are reported and dropped before Venus dereferences them in WSI submits
    python3 - <<'PY'
    p = 'src/virtio/vulkan/vn_queue.c'
    s = open(p).read()
    s = s.replace('#include "vn_queue.h"', '#include "vn_queue.h"\n\n#include <stdio.h>')
    old = (
        "      struct vn_semaphore *sem = vn_semaphore_from_handle(\n"
        "         vn_get_signal_semaphore(submit, batch_index, i));\n"
        "      if (sem->feedback.slot && queue->can_feedback) {"
    )
    new = (
        "      VkSemaphore sem_handle =\n"
        "         vn_get_signal_semaphore(submit, batch_index, i);\n"
        "      if (sem_handle == VK_NULL_HANDLE) {\n"
        "         fprintf(stderr, \"Venus: null signal semaphore in submit type %u batch %u/%u signal %u/%u\\\\n\",\n"
        "                 submit->batch_type, batch_index, submit->batch_count,\n"
        "                 i, signal_count);\n"
        "         return VK_ERROR_INITIALIZATION_FAILED;\n"
        "      }\n"
        "      struct vn_semaphore *sem = vn_semaphore_from_handle(sem_handle);\n"
        "      if (sem->feedback.slot && queue->can_feedback) {"
    )
    assert s.count(old) == 1
    s = s.replace(old, new)
    open(p, 'w').write(s)
    PY

    # the generated entrypoint tables take weak references to every entrypoint, which mach-o can
    # only leave unresolved through dynamic lookup, installPhase checks nothing else is left
    substituteInPlace src/vulkan/meson.build \
      --replace-fail "vulkan_icd_link_args = []" \
                     "vulkan_icd_link_args = host_machine.system() == 'darwin' ? ['-Wl,-undefined,dynamic_lookup'] : []"
  '' + lib.optionalString withX11 ''
    # a server that answers QueryExtension for XFIXES but not its version request would crash every client
    substituteInPlace src/vulkan/wsi/wsi_common_x11.c \
      --replace-fail 'wsi_conn->has_xfixes = (ver_reply->major_version >= 2);' \
                     'wsi_conn->has_xfixes = ver_reply != NULL && (ver_reply->major_version >= 2);'
  '' + lib.optionalString (withX11 || withWayland) ''
    # no dma-buf export, dri3 or linux-dmabuf here: the cpu image path is the only way to present, and a
    # wayland surface on a device wsi takes as hardware finds no zwp_linux_dmabuf_v1 and reports itself lost
    substituteInPlace src/virtio/vulkan/vn_wsi.c \
      --replace-fail 'const bool use_sw_device =' 'const bool use_sw_device = true ||'
  '';

  configurePhase = ''
    runHook preConfigure
    export PATH="${nativeMesonTools}/bin:$PATH"
    export PKG_CONFIG_PATH="${libdrmVirtgpu}/lib/pkgconfig:${lib.getDev zlib}/lib/pkgconfig${xPkgConfigPath}"
    export PKG_CONFIG_LIBDIR="$PKG_CONFIG_PATH"
  '' + lib.optionalString withWayland ''
    # wayland-scanner is a native dependency, found through the build machine's pkg-config
    export PKG_CONFIG_PATH_FOR_BUILD="${waylandScanner}/lib/pkgconfig"
    export PKG_CONFIG_LIBDIR_FOR_BUILD="${waylandScanner}/lib/pkgconfig"
  '' + ''

    cat > puredarwin-cross.ini <<EOF
[binaries]
c = '${darwinCrossToolchain}/bin/${targetTriple}-clang'
cpp = '${darwinCrossToolchain}/bin/${targetTriple}-clang++'
objc = '${darwinCrossToolchain}/bin/${targetTriple}-clang'
ar = '${darwinCrossToolchain}/bin/${targetTriple}-ar'
strip = '${darwinCrossToolchain}/bin/${targetTriple}-strip'
pkg-config = '${pkg-config}/bin/pkg-config'
install_name_tool = '${darwinCrossToolchain}/bin/${targetTriple}-install_name_tool'

[built-in options]
c_args = [${list commonArgs}]
cpp_args = [${list commonArgs}, '-nostdinc++', '-I${libcxxDylib}/usr/include/c++/v1']
objc_args = [${list commonArgs}]
c_link_args = [${list linkArgs}, '-lSystem']
objc_link_args = [${list linkArgs}, '-lSystem']
cpp_link_args = [${list linkArgs}, '-L${libcxxDylib}/usr/lib', '-L${libcxxabiDylib}/usr/lib', '-lc++', '-lc++abi', '-lSystem']

[host_machine]
system = 'darwin'
subsystem = 'macos'
cpu_family = '${targetInfo.mesonCpuFamily}'
cpu = '${targetInfo.mesonCpu}'
endian = '${targetInfo.mesonEndian}'

[properties]
needs_exe_wrapper = true
EOF
    sed -i "s|@COMPAT@|$PWD/compat|g" puredarwin-cross.ini

    meson setup build \
      --cross-file puredarwin-cross.ini \
      --prefix=$out/usr \
      --libdir=lib \
      --buildtype=release \
      -Ddefault_library=shared \
      -Dvulkan-drivers=virtio \
      -Dgallium-drivers= \
      -Dplatforms=${wsiPlatforms} ${lib.optionalString withX11 "-Dxlib-lease=disabled"} \
      -Dopengl=false \
      -Dgles1=disabled \
      -Dgles2=disabled \
      -Degl=disabled \
      -Dglx=disabled \
      -Dgbm=disabled \
      -Dglvnd=disabled \
      -Dllvm=disabled \
      -Dshader-cache=disabled \
      -Dxmlconfig=disabled \
      -Dvalgrind=disabled \
      -Dlibunwind=disabled \
      -Dlmsensors=disabled \
      -Dzstd=disabled \
      -Ddisplay-info=disabled \
      -Dbuild-tests=false

    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    ninja -C build
    runHook postBuild
  '';

  # install names go to the image's /usr/lib, and the icd manifest names the dylib there
  installPhase = ''
    runHook preInstall
    ninja -C build install

    INSTALL_NAME_TOOL="${nativeMesonTools}/bin/install_name_tool"
    for dylib in $(find "$out/usr/lib" -maxdepth 1 -name "*.dylib" -not -type l); do
      "$INSTALL_NAME_TOOL" -id "/usr/lib/$(basename "$dylib")" "$dylib"
    done
    lookups=$(${darwinCrossToolchain}/bin/${targetTriple}-nm -m "$out"/usr/lib/libvulkan_virtio.dylib \
      | grep "dynamically looked up" | grep -v "weak external" || true)
    if [ -n "$lookups" ]; then
      echo "non-weak symbols left to dynamic lookup:"
      echo "$lookups"
      exit 1
    fi
    for icd in "$out"/usr/share/vulkan/icd.d/*.json; do
      sed -i "s|\"library_path\": \".*/\([^/]*\.dylib\)\"|\"library_path\": \"/usr/lib/\1\"|" "$icd"
    done
    # libwayland-client is @rpath-named and lives at /lib on the image
    ${lib.optionalString withWayland ''
    for dylib in ${wayland}/lib/*.dylib; do
      "$INSTALL_NAME_TOOL" -change "@rpath/$(basename $dylib)" "/lib/$(basename $dylib)" "$out"/usr/lib/libvulkan_virtio.dylib 2>/dev/null || true
    done
    ''}
    ${lib.optionalString directDrm ''
    "$INSTALL_NAME_TOOL" -change @rpath/libdrm.2.dylib /usr/lib/libdrm.2.dylib "$out"/usr/lib/libvulkan_virtio.dylib
    ''}
    # the shim travels with the driver, the stock libdrm is in the image already
    ${lib.optionalString (!directDrm) "cp ${libdrmVirtgpu}/usr/lib/libdrm_virtgpu.dylib $out/usr/lib/"}
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "Mesa's venus (virtio-gpu) Vulkan driver over IOVirtIOGPU, cross-built for PureDarwin";
    license = licenses.mit;
    platforms = platforms.unix;
  };
}
