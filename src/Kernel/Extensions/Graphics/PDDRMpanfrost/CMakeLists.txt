# CMakeLists.txt - the clean-room mali bifrost driver over the panfrost uapi
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/drm/drm.cmake")

set(drmkmod "${PD_DRMKMOD_DIR}")
pd_drm_layout("${drmkmod}" drminc drmdefs drmopts)
pd_drm_core_includes("${drmkmod}" coreinc)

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
_fbsdkpi_objects(PDDRMpanfrost_drm SOURCES ${core}
    INCLUDES ${lkpiinc} ${coreinc}
    DEFINITIONS FBSD_DRIVER=1 _XOPEN_SOURCE ${drmdefs}
        KBUILD_MODNAME=\"drm\" LINUXKPI_PARAM_PREFIX=drm_
    OPTIONS ${lkpiopt})

# the driver itself, clean room from spec/README.md
set(pansrc pd_pan_drv.c pd_pan_bo.c pd_pan_gpu.c pd_pan_job.c pd_pan_mmu.c pd_pan_soc_h616.c)
list(TRANSFORM pansrc PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
_fbsdkpi_objects(PDDRMpanfrost_pan SOURCES ${pansrc}
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/include/uapi" "${drmkmod}/include/uapi/drm" ${lkpiinc} ${coreinc}
    DEFINITIONS FBSD_DRIVER=1 _XOPEN_SOURCE ${drmdefs}
        KBUILD_MODNAME=\"panfrost\" LINUXKPI_PARAM_PREFIX=panfrost_
    OPTIONS ${lkpiopt})

add_fbsdkpi_driver(PDDRMpanfrost
    CLASS PDDRMpanfrost
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDDRMpanfrost
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    LINUXKPI_DRM
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    LKPI_INCLUDES ${drminc}
    LKPI_DEFINITIONS ${drmdefs} KBUILD_MODNAME=\"linuxkpi\"
    LKPI_OPTIONS ${drmopts}
    OBJECTS PDDRMpanfrost_drm PDDRMpanfrost_pan
    XNU_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDDRMPlatformDevice.cpp"
)

# the mali attaches only when asked to with the pdpanfrost=1 boot-arg
target_compile_definitions(PDDRMpanfrost.kext PRIVATE PDDRM_OPT_IN_BOOTARG="pdpanfrost"
    PDDRMFramebuffer=PDDRMFramebufferPanfrost PDDRMPresenter=PDDRMPresenterPanfrost PDDRMModeClient=PDDRMModeClientPanfrost)
target_include_directories(PDDRMpanfrost.kext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../IOGraphicsFamily"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/drm/include")
