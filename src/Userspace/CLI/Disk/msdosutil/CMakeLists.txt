# msdos.util and the filesystem bundle that points diskarbitrationd at it

add_darwin_executable(msdos_util MACOSX_VERSION_MIN 26.5)
set_target_properties(msdos_util PROPERTIES OUTPUT_NAME msdos.util)

get_target_property(_msdosutil_opts msdos_util COMPILE_OPTIONS)
if(_msdosutil_opts)
    list(REMOVE_ITEM _msdosutil_opts -nostdinc)
    set_target_properties(msdos_util PROPERTIES COMPILE_OPTIONS "${_msdosutil_opts}")
endif()

target_sources(msdos_util PRIVATE msdos.util.c)

# keeps the SDK headers off the $UNIX2003 symbols libSystem does not export
target_compile_definitions(msdos_util PRIVATE __DARWIN_ONLY_UNIX_CONFORMANCE=1)

target_compile_options(msdos_util PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -fno-builtin
    -fno-stack-protector
)

target_include_directories(msdos_util PRIVATE
    ${CMAKE_SOURCE_DIR}/src/Kernel/xnu/bsd            # sys/loadable_fs.h
)

target_link_options(msdos_util PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem
)

add_dependencies(msdos_util libSystem_B_stub dyld)

# diskarbitrationd finds FSProbeExecutable in the bundle's Resources
install(TARGETS msdos_util
    DESTINATION System/Library/Filesystems/msdos.fs/Contents/Resources
    COMPONENT BaseSystem)
install(FILES msdos.fs/Contents/Info.plist
    DESTINATION System/Library/Filesystems/msdos.fs/Contents
    COMPONENT BaseSystem)
