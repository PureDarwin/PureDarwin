function(add_text_cmd name)
    add_darwin_executable(${name} MACOSX_VERSION_MIN 26.5)

    get_target_property(_text_cmd_opts ${name} COMPILE_OPTIONS)
    if(_text_cmd_opts)
        list(REMOVE_ITEM _text_cmd_opts -nostdinc)
        set_target_properties(${name} PROPERTIES COMPILE_OPTIONS "${_text_cmd_opts}")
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

add_text_cmd(banner banner.c)
add_text_cmd(cat cat.c)
add_text_cmd(colrm colrm.c)
add_text_cmd(comm comm.c)
add_text_cmd(cut cut.c)
add_text_cmd(expand expand.c)
add_text_cmd(fold fold.c)
add_text_cmd(head head.c)
add_text_cmd(lam lam.c)
add_text_cmd(look look/look.c)
add_text_cmd(nl nl.c)
add_text_cmd(paste paste.c)
add_text_cmd(rev rev.c)
add_text_cmd(split split.c)
add_text_cmd(tail tail/tail.c tail/forward.c tail/misc.c tail/read.c tail/reverse.c)
add_text_cmd(tr tr/tr.c tr/cmap.c tr/cset.c tr/str.c)
add_text_cmd(unexpand unexpand.c)
add_text_cmd(uniq uniq.c)
add_text_cmd(wc wc.c)

target_include_directories(look PRIVATE look)
target_include_directories(tail PRIVATE tail)
target_include_directories(tr PRIVATE tr)

# md5 is the macOS command over toybox md5sum
install(PROGRAMS md5.sh DESTINATION bin RENAME md5 COMPONENT BaseSystem)

# BSD text tools macOS ships, from Apple's text_cmds. sed and sort take over from toybox's, scripts
# written for macOS pass them BSD flags (sed -i with a separate suffix, sort -h)
add_text_cmd(col col/col.c)
add_text_cmd(column column/column.c)
add_text_cmd(csplit csplit/csplit.c)
add_text_cmd(ed ed/buf.c ed/glbl.c ed/io.c ed/main.c ed/re.c ed/sub.c ed/undo.c ed/pd_setbuffer.c)
add_text_cmd(fmt fmt/fmt.c)
add_text_cmd(join join/join.c)
add_text_cmd(pr pr/pr.c pr/egetopt.c)
add_text_cmd(rs rs/rs.c)
add_text_cmd(sed sed/compile.c sed/main.c sed/misc.c sed/process.c)
# heapsort is not in PureDarwin libc yet, sort takes libc's own copy
add_text_cmd(sort sort/bwstring.c sort/coll.c sort/file.c sort/mem.c sort/radixsort.c sort/sort.c sort/vsort.c
    ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libc/stdlib/FreeBSD/heapsort.c)
# strsenvisx and friends are not in PureDarwin libc yet, vis takes libc's own vis.c
add_text_cmd(vis vis/vis.c vis/foldit.c ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libc/gen/FreeBSD/vis.c)
add_text_cmd(unvis unvis/unvis.c)
# the macOS base64 is bintrans, with -D, -i, -o and -b
add_text_cmd(base64 bintrans/bintrans.c bintrans/uuencode.c bintrans/uudecode.c bintrans/qp.c bintrans/apple_base64.c)

target_include_directories(ed PRIVATE ed)
target_include_directories(pr PRIVATE pr)
target_include_directories(sed PRIVATE sed)
target_include_directories(sort PRIVATE sort)
target_include_directories(vis PRIVATE vis)
target_include_directories(base64 PRIVATE bintrans)
target_compile_definitions(ed PRIVATE setbuffer=pd_setbuffer)
target_compile_definitions(sort PRIVATE SORT_VERSION="2.3" WITHOUT_NLS)
