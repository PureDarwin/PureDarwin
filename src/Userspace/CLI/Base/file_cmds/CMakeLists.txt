function(add_file_cmd name)
    add_darwin_executable(${name} MACOSX_VERSION_MIN 26.5)

    get_target_property(_file_cmd_opts ${name} COMPILE_OPTIONS)
    if(_file_cmd_opts)
        list(REMOVE_ITEM _file_cmd_opts -nostdinc)
        set_target_properties(${name} PROPERTIES COMPILE_OPTIONS "${_file_cmd_opts}")
    endif()

    target_sources(${name} PRIVATE ${ARGN})
    target_compile_options(${name} PRIVATE
        -isysroot ${PUREDARWIN_MACOSX_SDK}
        -fno-builtin
        -fno-stack-protector
    )
    target_link_options(${name} PRIVATE
        -nostdlib
        -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
        -Wl,-dylinker_install_name,/usr/lib/dyld
        -Wl,-platform_version,macos,26.5,26.5
        -lSystem
    )
    add_dependencies(${name} libSystem_B_stub dyld)
    install(TARGETS ${name} DESTINATION bin COMPONENT BaseSystem)
endfunction()

# from Apple's file_cmds. stat takes over from toybox's for the BSD format flags (stat -f %z)
add_file_cmd(stat stat/stat.c)
add_file_cmd(chflags chflags/chflags.c)
add_file_cmd(mkfifo mkfifo/mkfifo.c)
add_file_cmd(xattr xattr/xattr.c)
# strnvis and setgroupent are not in PureDarwin libc yet, pax takes libc's vis.c and a setgrent wrapper
add_file_cmd(pax pax/ar_io.c pax/ar_subs.c pax/buf_subs.c pax/cache.c pax/cpio.c pax/file_subs.c pax/ftree.c
    pax/gen_subs.c pax/getoldopt.c pax/options.c pax/pat_rep.c pax/pax.c pax/pax_format.c pax/sel_subs.c
    pax/tables.c pax/tar.c pax/tty_subs.c pax/pd_setgroupent.c
    ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libc/gen/FreeBSD/vis.c)
target_include_directories(pax PRIVATE pax)
target_compile_definitions(pax PRIVATE COPYFILE_DISABLE_VAR="COPYFILE_DISABLE")
