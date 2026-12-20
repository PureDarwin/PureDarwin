# SPDX-License-Identifier: MIT
# freebsd aq (aquantia and marvell aqtion aqc100 to aqc116 10g) on the fbsdkpi iflib layer, laid out like PDFBSDix
include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

set(PDFBSDAQ_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c")
foreach(src
    aq_main.c aq_media.c aq_irq.c aq_ring.c aq_hw.c aq_hw_llh.c
    aq_fw.c aq_fw1x.c aq_fw2x.c aq2_fw.c aq_dbg.c)
    list(APPEND PDFBSDAQ_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/dev/aq/${src}")
endforeach()

add_fbsdkpi_driver(PDFBSDaq
    SHARED
    CLASS PDFBSDaq
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDaq
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    IFLIB
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/dev/aq"
    SOURCES ${PDFBSDAQ_SOURCES})

# the few freebsd calls the haiku layer lacks, kept local to this driver
target_compile_options(PDFBSDaq_driver PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/pd_aq_compat.h"
    -Werror=implicit-function-declaration)
