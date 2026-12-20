include("${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/fbsdkpi.cmake")

# rtw88/ is FreeBSD's sys/contrib/dev/rtw88, see SOURCE.txt, pci chips only
set(PDFBSDRTW88_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/glue.c")
foreach(src
    main.c bf.c coex.c debug.c efuse.c fw.c mac.c mac80211.c
    phy.c ps.c regd.c rx.c sar.c sec.c tx.c util.c
    rtw8723x.c rtw8723d.c rtw8723d_table.c
    rtw8821c.c rtw8821c_table.c
    rtw8822b.c rtw8822b_table.c
    rtw8822c.c rtw8822c_table.c
    pci.c rtw8723de.c rtw8821ce.c rtw8822be.c rtw8822ce.c)
    list(APPEND PDFBSDRTW88_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/rtw88/${src}")
endforeach()

add_fbsdkpi_driver(PDFBSDrtw88
    SHARED
    CLASS PDFBSDrtw88
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDFBSDrtw88
    INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    LINUXKPI
    INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/rtw88"
    DEFINITIONS KBUILD_MODNAME=\"rtw88\" LINUXKPI_VERSION=70000
        CONFIG_RTW88_DEBUG
    SOURCES ${PDFBSDRTW88_SOURCES}
    XNU_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDFBSDEthernet.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../fbsdkpi/xnu/PDFBSDWlan.cpp"
)

# the iokit class is an IO80211Controller, so the apple80211 requests reach it
target_include_directories(PDFBSDrtw88.kext PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../IO80211Family")
target_compile_definitions(PDFBSDrtw88.kext PRIVATE PDFBSD_WLAN=1)
add_dependencies(PDFBSDrtw88.kext IO80211Family.kext)

# firmware comes from linux-firmware into /Library/Firmware/rtw88, see rtw88FirmwareBuild in nix/image-contents.nix
