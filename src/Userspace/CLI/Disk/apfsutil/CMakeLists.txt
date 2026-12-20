# apfs.util and the filesystem bundle that points diskarbitrationd at it

add_darwin_executable(apfs_util MACOSX_VERSION_MIN 26.5)
set_target_properties(apfs_util PROPERTIES OUTPUT_NAME apfs.util)

get_target_property(_apfsutil_opts apfs_util COMPILE_OPTIONS)
if(_apfsutil_opts)
    list(REMOVE_ITEM _apfsutil_opts -nostdinc)
    set_target_properties(apfs_util PROPERTIES COMPILE_OPTIONS "${_apfsutil_opts}")
endif()

target_sources(apfs_util PRIVATE apfs.util.c)

# keeps the SDK headers off the $UNIX2003 symbols libSystem does not export
target_compile_definitions(apfs_util PRIVATE __DARWIN_ONLY_UNIX_CONFORMANCE=1)

target_compile_options(apfs_util PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -fno-builtin
    -fno-stack-protector
)

target_include_directories(apfs_util PRIVATE
    ${CMAKE_SOURCE_DIR}/src/Kernel/xnu/bsd            # sys/loadable_fs.h
)

target_link_options(apfs_util PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem
)

add_dependencies(apfs_util libSystem_B_stub dyld)

# diskarbitrationd finds FSProbeExecutable in the bundle's Resources
install(TARGETS apfs_util
    DESTINATION System/Library/Filesystems/apfs.fs/Contents/Resources
    COMPONENT BaseSystem)
install(FILES apfs.fs/Contents/Info.plist
    DESTINATION System/Library/Filesystems/apfs.fs/Contents
    COMPONENT BaseSystem)
