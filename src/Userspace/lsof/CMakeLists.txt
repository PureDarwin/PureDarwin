add_darwin_executable(lsof MACOSX_VERSION_MIN 26.5)

get_target_property(_lsof_opts lsof COMPILE_OPTIONS)
if(_lsof_opts)
    list(REMOVE_ITEM _lsof_opts -nostdinc)
    set_target_properties(lsof PROPERTIES COMPILE_OPTIONS "${_lsof_opts}")
endif()

target_sources(lsof PRIVATE lsof.c)
target_compile_options(lsof PRIVATE -isysroot ${PUREDARWIN_MACOSX_SDK})
target_link_options(lsof PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem)
add_dependencies(lsof libSystem_B_stub dyld)

install(TARGETS lsof DESTINATION usr/sbin COMPONENT BaseSystem)
