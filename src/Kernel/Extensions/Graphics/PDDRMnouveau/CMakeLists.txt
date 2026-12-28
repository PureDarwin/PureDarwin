include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/drm/drm.cmake")

set(drmkmod "${PD_DRMKMOD_DIR}")
pd_drm_layout("${drmkmod}" drminc drmdefs drmopts)
pd_drm_core_includes("${drmkmod}" coreinc)
pd_drm_nouveau_includes("${drmkmod}" nvinc)

# the same linuxkpi directories add_fbsdkpi_driver gives its own objects
set(lkpiinc ${drminc}
    "${FBSDKPI_DIR}/pd/lkpi-override"
    "${FBSDKPI_DIR}/freebsd/linuxkpi/common/include"
    "${FBSDKPI_DIR}/freebsd/linuxkpi/dummy/include"
    "${FBSDKPI_DIR}/pd/fbsd-extra"
    "${FBSDKPI_DIR}/freebsd"
    "${FBSDKPI_DIR}/haiku/freebsd_iflib/compat")
set(lkpiopt "SHELL:-include ${FBSDKPI_DIR}/pd/fbsd-extra/pd_lkpi_pre.h"
    ${drmopts} -Werror=implicit-function-declaration)

set(core)
foreach(src IN LISTS PD_DRM_CORE_SOURCES)
    list(APPEND core "${drmkmod}/drivers/gpu/drm/${src}")
endforeach()
foreach(src IN LISTS PD_DRM_DMABUF_SOURCES)
    list(APPEND core "${drmkmod}/drivers/dma-buf/${src}")
endforeach()
foreach(src IN LISTS PD_DRM_VIDEO_SOURCES)
    list(APPEND core "${drmkmod}/drivers/video/${src}")
endforeach()
foreach(src IN LISTS PD_DRM_PD_SOURCES)
    list(APPEND core "${PD_DRM_DIR}/src/${src}")
endforeach()
# x86 links the drm core, linuxkpi and fbsdkpi from PDDRM and the libraries under it, arm64 still carries its own
set(shared)
set(names)
if(PUREDARWIN_ARCH STREQUAL "x86_64")
    set(shared SHARED)
    set(names ${FBSDKPI_NAMES} ${FBSDKPI_LKPI_NAMES} ${FBSDKPI_DRM_NAMES})
else()
    _fbsdkpi_objects(PDDRMnouveau_drm SOURCES ${core}
        INCLUDES ${lkpiinc} ${coreinc}
        DEFINITIONS FBSD_DRIVER=1 _XOPEN_SOURCE ${drmdefs}
            KBUILD_MODNAME=\"drm\" LINUXKPI_PARAM_PREFIX=drm_
        OPTIONS ${lkpiopt})
endif()

set(nv)
foreach(src IN LISTS PD_DRM_NOUVEAU_SOURCES)
    list(APPEND nv "${drmkmod}/drivers/gpu/drm/nouveau/${src}")
endforeach()
foreach(src IN LISTS PD_DRM_NOUVEAU_PD_SOURCES)
    list(APPEND nv "${PD_DRM_DIR}/src/${src}")
endforeach()
# arm64 brings nouveau up on tegra210 as a device tree platform device
set(nvplat)
set(nvobjs PDDRMnouveau_nouveau)
if(NOT shared)
    list(APPEND nvobjs PDDRMnouveau_drm)
endif()
set(nvxnu "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDDRMDevice.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDDRMFramebuffer.cpp")
if(NOT PUREDARWIN_ARM64)
    set(nvplat CONFIG_DRM_NOUVEAU_BACKLIGHT)
endif()
if(PUREDARWIN_ARM64)
    set(nvplat CONFIG_NOUVEAU_PLATFORM_DRIVER CONFIG_ARCH_TEGRA_210_SOC CONFIG_OF)
    set(nvxnu "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDDRMPlatformDevice.cpp")
    # FreeBSD's tegra210 car, pmc and efuse pieces, NetBSD's polled i2c, and PD's provider glue
    set(tegra "${FBSDKPI_DIR}/freebsd/arm64/nvidia/tegra210/tegra210_gpu.c"
        "${FBSDKPI_DIR}/netbsd/arch/arm/nvidia/tegra_i2c_poll.c")
    _fbsdkpi_objects(PDDRMnouveau_bsd SOURCES ${tegra}
        INCLUDES "${FBSDKPI_DIR}/freebsd" ${lkpiinc}
        DEFINITIONS FBSD_DRIVER=1 _XOPEN_SOURCE
        OPTIONS "SHELL:-include ${FBSDKPI_DIR}/pd/fbsd-extra/pd_lkpi_pre.h")
    _fbsdkpi_objects(PDDRMnouveau_tegra SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/pd_tegra210_gpu.c"
        INCLUDES "${FBSDKPI_DIR}/freebsd/arm64/nvidia/tegra210" "${FBSDKPI_DIR}/netbsd/arch/arm/nvidia"
            ${lkpiinc} ${coreinc}
        DEFINITIONS FBSD_DRIVER=1 _XOPEN_SOURCE ${drmdefs}
            KBUILD_MODNAME=\"nouveau\" LINUXKPI_PARAM_PREFIX=nouveau_
        OPTIONS ${lkpiopt})
    list(APPEND nvobjs PDDRMnouveau_bsd PDDRMnouveau_tegra)
endif()

if(shared)
    set(nvcursor PD_DRM_FB_CURSOR)
endif()

_fbsdkpi_objects(PDDRMnouveau_nouveau SOURCES ${nv}
    INCLUDES ${lkpiinc} ${coreinc} ${nvinc}
    DEFINITIONS FBSD_DRIVER=1 _XOPEN_SOURCE ${drmdefs} CONFIG_DRM_NOUVEAU PD_DRM_FB_DRIVER_BUFFERS ${nvplat} ${nvcursor}
        CONFIG_NOUVEAU_I2C_INTERNAL CONFIG_NOUVEAU_I2C_INTERNAL_DEFAULT
        KBUILD_MODNAME=\"nouveau\" LINUXKPI_PARAM_PREFIX=nouveau_
    OPTIONS ${names} ${lkpiopt} "SHELL:-include ${PD_DRM_DIR}/include/pd_nouveau_pre.h"
        -Wno-pointer-arith -Wno-format -Wno-cast-qual)

add_fbsdkpi_driver(PDDRMnouveau
    ${shared}
    CLASS PDDRMnouveau
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDDRMnouveau
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    LINUXKPI_DRM
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    LKPI_INCLUDES ${drminc}
    LKPI_DEFINITIONS ${drmdefs} KBUILD_MODNAME=\"linuxkpi\"
    LKPI_OPTIONS ${drmopts}
    OBJECTS ${nvobjs}
    XNU_SOURCES ${nvxnu} "${CMAKE_CURRENT_SOURCE_DIR}/pstate_sysctl.cpp"
)

# nouveau attaches only when asked to with the pdnouveau=1 boot-arg, to Turing (0x1e02) and later only with =2,
# apart from the GTX 16 cards
# its own framebuffer and presenter class names, so it shares the aux KC with amdgpu and i915
target_compile_definitions(PDDRMnouveau.kext PRIVATE PDDRM_OPT_IN_BOOTARG="pdnouveau"
    PDDRM_NV_TURING_FIRST_ID=0x1e00
    PDDRMFramebuffer=PDDRMFramebufferNV PDDRMPresenter=PDDRMPresenterNV PDDRMModeClient=PDDRMModeClientNV)
target_include_directories(PDDRMnouveau.kext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Platform/IOACPIFamily/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../IOGraphicsFamily"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Input/IOHIDFamily/IOHIDSystem"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/drm/include")
