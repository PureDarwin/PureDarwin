# CMakeLists.txt - the virtio-gpu drm driver, the virtgpu uapi over IOVirtIOGPU on /dev/dri
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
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

# the drm core, linuxkpi and fbsdkpi come from PDDRM
set(names ${FBSDKPI_NAMES} ${FBSDKPI_LKPI_NAMES} ${FBSDKPI_DRM_NAMES})

_fbsdkpi_objects(PDDRMvirtio_virtio SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/pd_virtio_drv.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/pd_virtio_kms.c"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${drmkmod}/include/uapi/drm" ${lkpiinc} ${coreinc}
    DEFINITIONS FBSD_DRIVER=1 _XOPEN_SOURCE ${drmdefs}
        KBUILD_MODNAME=\"virtio_gpu\" LINUXKPI_PARAM_PREFIX=virtio_gpu_
    OPTIONS ${names} ${lkpiopt})

add_fbsdkpi_driver(PDDRMvirtio
    SHARED
    CLASS PDDRMvirtio
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDDRMvirtio
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    LINUXKPI_DRM
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    LKPI_INCLUDES ${drminc}
    LKPI_DEFINITIONS ${drmdefs} KBUILD_MODNAME=\"linuxkpi\"
    LKPI_OPTIONS ${drmopts}
    OBJECTS PDDRMvirtio_virtio
    XNU_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/PDDRMvirtio.cpp"
)

target_include_directories(PDDRMvirtio.kext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../VirtIO/IOVirtIOGPU"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../VirtIO/IOVirtIOFamily"
    "${CMAKE_CURRENT_SOURCE_DIR}/../IOGraphicsFamily"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Input/IOHIDFamily/IOHIDSystem"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Platform/IOPCIFamily/include")
