include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/drm/drm.cmake")

set(drmkmod "${PD_DRMKMOD_DIR}")
pd_drm_layout("${drmkmod}" drminc drmdefs drmopts)
pd_drm_core_includes("${drmkmod}" coreinc)
pd_drm_amdgpu_includes("${drmkmod}" amdinc)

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
set(drmobj)
if(PUREDARWIN_ARCH STREQUAL "x86_64")
    set(shared SHARED)
    set(names ${FBSDKPI_NAMES} ${FBSDKPI_LKPI_NAMES} ${FBSDKPI_DRM_NAMES})
else()
    _fbsdkpi_objects(PDDRMamdgpu_drm SOURCES ${core}
        INCLUDES ${lkpiinc} ${coreinc}
        DEFINITIONS FBSD_DRIVER=1 _XOPEN_SOURCE ${drmdefs}
            KBUILD_MODNAME=\"drm\" LINUXKPI_PARAM_PREFIX=drm_
        OPTIONS ${lkpiopt})
    set(drmobj PDDRMamdgpu_drm)
endif()

set(amd)
set(amdfp)
foreach(src IN LISTS PD_DRM_AMDGPU_SOURCES)
    get_filename_component(base "${src}" NAME)
    if(base IN_LIST PD_DRM_AMDGPU_FP_SOURCES)
        list(APPEND amdfp "${drmkmod}/drivers/gpu/drm/${src}")
    else()
        list(APPEND amd "${drmkmod}/drivers/gpu/drm/${src}")
    endif()
endforeach()
foreach(src IN LISTS PD_DRM_AMDGPU_PD_SOURCES)
    list(APPEND amd "${PD_DRM_DIR}/src/${src}")
endforeach()
set(amddefs FBSD_DRIVER=1 _XOPEN_SOURCE ${drmdefs}
    KBUILD_MODNAME=\"amdgpu\" LINUXKPI_PARAM_PREFIX=amdgpu_)
# x86 maps the vram aperture write-combined through ioremap_wc, so amdgpu may ask for write-combined gtt too
if(NOT PUREDARWIN_ARM64)
    list(APPEND amddefs CONFIG_X86_PAT)
endif()
_fbsdkpi_objects(PDDRMamdgpu_amd SOURCES ${amd}
    INCLUDES ${lkpiinc} ${coreinc} ${amdinc}
    DEFINITIONS ${amddefs}
    OPTIONS ${names} ${lkpiopt})
# unoptimized, calculate_bandwidth in dce_calcs.c keeps every fixed-point temporary in its own stack slot:
# a 17 KB frame, larger than a RELEASE kernel's 16 KB stack. dc runs it to validate modes on dce 11 and 12 gpus.
# optimized, clang may zero and copy those temporaries in sse registers, which xnu does not save for kernel code
# outside kernel_fpu_begin, so -mno-implicit-float keeps it to general registers
set_source_files_properties("${drmkmod}/drivers/gpu/drm/amd/display/dc/basics/dce_calcs.c"
    PROPERTIES COMPILE_OPTIONS "-O2;-mno-implicit-float")
# dc's display mode library computes in floating point between kernel_fpu_begin
# and kernel_fpu_end
# linux's cc_stack_align4 is 2^4 bytes, the fp code calls into dc code that keeps sse values on the stack
_fbsdkpi_objects(PDDRMamdgpu_amdfp SOURCES ${amdfp}
    INCLUDES ${lkpiinc} ${coreinc} ${amdinc}
    DEFINITIONS ${amddefs}
    OPTIONS ${names} ${lkpiopt} -msse -msse2 -mstack-alignment=16)

add_fbsdkpi_driver(PDDRMamdgpu
    ${shared}
    CLASS PDDRMamdgpu
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDDRMamdgpu
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    LINUXKPI_DRM
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    LKPI_INCLUDES ${drminc}
    LKPI_DEFINITIONS ${drmdefs} KBUILD_MODNAME=\"linuxkpi\"
    LKPI_OPTIONS ${drmopts}
    OBJECTS ${drmobj} PDDRMamdgpu_amd PDDRMamdgpu_amdfp
    XNU_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDDRMDevice.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDDRMFramebuffer.cpp"
)

# amdgpu attaches by default, pdamdgpu=0 leaves the gpu to the GOP framebuffer for debugging
# an unclean stop leaves amdgpu's psp ring behind, the device start clears it first
target_compile_definitions(PDDRMamdgpu.kext PRIVATE PDDRM_OPT_OUT_BOOTARG="pdamdgpu" PDDRM_AMD_PSP)

# the vbios comes out of the VFCT table the acpi platform expert hands out
target_include_directories(PDDRMamdgpu.kext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Platform/IOACPIFamily/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../IOGraphicsFamily"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Input/IOHIDFamily/IOHIDSystem"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/drm/include")
