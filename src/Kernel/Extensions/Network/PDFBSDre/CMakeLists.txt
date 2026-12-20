# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
# freebsd re (rtl8111/8168/8411, 8169, 810x, 8139C+) on the fbsdkpi network layer, plain ifnet
# without iflib, phys through miibus
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

set(PDFBSDRE_NET "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/haiku/freebsd_network")
set(PDFBSDRE_PHY "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/freebsd/dev/mii")
set(PDFBSDRE_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/glue.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/dev/re/if_re.c"
    # the shared layer leaves mii out, each mii driver links miibus and its phys as PDFBSDawg does
    "${PDFBSDRE_NET}/miibus.c"
    "${PDFBSDRE_NET}/dev/mii/mii.c"
    "${PDFBSDRE_NET}/dev/mii/mii_physubr.c"
    "${PDFBSDRE_NET}/dev/mii/ukphy.c"
    "${PDFBSDRE_NET}/dev/mii/ukphy_subr.c"
    "${PDFBSDRE_PHY}/rgephy.c"
    "${PDFBSDRE_PHY}/rlphy.c")

add_fbsdkpi_driver(PDFBSDre
    SHARED
    CLASS PDFBSDre
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDre
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/freebsd"
        "${PDFBSDRE_NET}/dev/mii"
    SOURCES ${PDFBSDRE_SOURCES})

# the few freebsd calls the haiku layer lacks, kept local to this driver.
# an undeclared call links to nothing and panics on first use, so it fails the build
target_compile_options(PDFBSDre_driver PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/pd_re_compat.h"
    -Werror=implicit-function-declaration -Werror=int-conversion -Werror=incompatible-pointer-types)
