# hfs.util and the filesystem bundle that points diskarbitrationd at it

add_darwin_executable(hfs_util MACOSX_VERSION_MIN 26.5)
set_target_properties(hfs_util PROPERTIES OUTPUT_NAME hfs.util)

get_target_property(_hfsutil_opts hfs_util COMPILE_OPTIONS)
if(_hfsutil_opts)
    list(REMOVE_ITEM _hfsutil_opts -nostdinc)
    set_target_properties(hfs_util PROPERTIES COMPILE_OPTIONS "${_hfsutil_opts}")
endif()

target_sources(hfs_util PRIVATE hfs.util.c)

# keeps the SDK headers off the $UNIX2003 symbols libSystem does not export
target_compile_definitions(hfs_util PRIVATE __DARWIN_ONLY_UNIX_CONFORMANCE=1)

target_compile_options(hfs_util PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -fno-builtin
    -fno-stack-protector
)

target_include_directories(hfs_util PRIVATE
    ${CMAKE_SOURCE_DIR}/src/Kernel/xnu/bsd            # sys/loadable_fs.h
)

target_link_options(hfs_util PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem
)

add_dependencies(hfs_util libSystem_B_stub dyld)

# diskarbitrationd finds FSProbeExecutable in the bundle's Resources
install(TARGETS hfs_util
    DESTINATION System/Library/Filesystems/hfs.fs/Contents/Resources
    COMPONENT BaseSystem)
install(FILES hfs.fs/Contents/Info.plist
    DESTINATION System/Library/Filesystems/hfs.fs/Contents
    COMPONENT BaseSystem)
