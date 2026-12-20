# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
# freebsd if_awg (allwinner emac) on the fbsdkpi network layer, attached to a device-tree node
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

set(PDFBSDAWG_MII "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/haiku/freebsd_network")
set(PDFBSDAWG_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    # if_awg.c through the file that adds the phy address 0 filter and the pdawg_debug dump
    "${CMAKE_CURRENT_SOURCE_DIR}/pd_awg_debug.c"
    # the layer leaves mii out, if_awg needs miibus and the generic phy driver
    "${PDFBSDAWG_MII}/miibus.c"
    "${PDFBSDAWG_MII}/dev/mii/mii.c"
    "${PDFBSDAWG_MII}/dev/mii/mii_physubr.c"
    "${PDFBSDAWG_MII}/dev/mii/ukphy.c"
    "${PDFBSDAWG_MII}/dev/mii/ukphy_subr.c")

# the layer is linked in whole, the sun50i collection carries no PDFreeBSDKPI
add_fbsdkpi_driver(PDFBSDawg
    CLASS PDFBSDawg
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDawg
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/compat"
        "${PDFBSDAWG_MII}/dev/mii"
    SOURCES ${PDFBSDAWG_SOURCES})

# an undeclared call links to nothing and panics on first use, so it fails the build
target_compile_options(PDFBSDawg_driver PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/pd_awg_compat.h"
    -Werror=implicit-function-declaration -Werror=int-conversion -Werror=incompatible-pointer-types)
# the iokit class sits on a device-tree nub instead of a pci device
target_compile_definitions(PDFBSDawg.kext PRIVATE PDFBSD_FDT=1)
