# Apple's CDSA core from Security-55471.14.18 (apple-55471/), built as C++ objects
# folded into Security. Its security_utilities/ is the C++ library of that name, not
# the 59754 C one in the farm above, so these objects get a farm of their own that
# precedes it. Headers under Security/ are only added where the 59754 set lacks them.
include(${CMAKE_CURRENT_SOURCE_DIR}/compat/pd_dtrace_stub.cmake)
set(_c55 ${CMAKE_CURRENT_SOURCE_DIR}/apple-55471)
set(_c55_farm ${CMAKE_CURRENT_BINARY_DIR}/farm55471)
foreach(_pair
    security_utilities:libsecurity_utilities
    security_cdsa_utilities:libsecurity_cdsa_utilities
    security_cdsa_client:libsecurity_cdsa_client
    security_cdsa_plugin:libsecurity_cdsa_plugin
    security_cryptkit:libsecurity_cryptkit
    security_comcryption:libsecurity_comcryption
    security_filedb:libsecurity_filedb
    security_mds:libsecurity_mds
    security_apple_csp:libsecurity_apple_csp
    security_codesigning:libsecurity_codesigning)
    string(REPLACE ":" ";" _p ${_pair})
    list(GET _p 0 _inc)
    list(GET _p 1 _dir)
    file(GLOB _hs ${_c55}/${_dir}/lib/*.h)
    file(MAKE_DIRECTORY ${_c55_farm}/${_inc})
    foreach(_h ${_hs})
        get_filename_component(_hn ${_h} NAME)
        file(CREATE_LINK ${_h} ${_c55_farm}/${_inc}/${_hn} SYMBOLIC)
    endforeach()
endforeach()
# Security/ for these objects: the whole of Apple's 55471 CSSM set, which carries the macOS
# ACL, error and record definitions the 59754 headers leave out, and the code signing
# headers that go with Apple's engine
file(MAKE_DIRECTORY ${_c55_farm}/Security)
file(GLOB _hs ${_c55}/libsecurity_cssm/lib/*.h ${_c55}/libsecurity_mds/lib/mds*.h
    ${_c55}/libsecurity_codesigning/lib/CodeSigning.h
    ${_c55}/libsecurity_codesigning/lib/CSCommon.h
    ${_c55}/libsecurity_codesigning/lib/CSCommonPriv.h
    ${_c55}/libsecurity_codesigning/lib/SecCode*.h
    ${_c55}/libsecurity_codesigning/lib/SecStaticCode*.h
    ${_c55}/libsecurity_codesigning/lib/SecRequirement*.h
    ${_c55}/libsecurity_codesigning/lib/SecAssessment.h
    ${_c55}/libsecurity_codesigning/lib/SecIntegrity*.h)
foreach(_h ${_hs})
    get_filename_component(_hn ${_h} NAME)
    # cssmtype.h stays 59754's: it spells CSSM_DATA as SecAsn1Item, as the asn1 code built into
    # Security does
    if(_hn STREQUAL cssmtype.h)
        continue()
    endif()
    file(CREATE_LINK ${_h} ${_c55_farm}/Security/${_hn} SYMBOLIC)
endforeach()
file(MAKE_DIRECTORY ${_c55_farm}/mach ${_c55_farm}/mach-o)
file(CREATE_LINK ${CMAKE_CURRENT_SOURCE_DIR}/compat/cdsa-include/mach-o/arch.h
     ${_c55_farm}/mach-o/arch.h SYMBOLIC)
# csprocess.h asks for this one in CamelCase
file(CREATE_LINK ${_c55}/libsecurity_codesigning/lib/piddiskrep.h
     ${_c55_farm}/security_codesigning/PidDiskRep.h SYMBOLIC)
# xnu's whole EXTERNAL_HEADERS would shadow Availability.h, so only the one header
file(CREATE_LINK ${CMAKE_SOURCE_DIR}/src/Kernel/xnu/EXTERNAL_HEADERS/mach-o/fat.h
     ${_c55_farm}/mach-o/fat.h SYMBOLIC)
foreach(_h mach.h mach_error.h)
    file(CREATE_LINK ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libsystem_kernel/mach/mach/${_h}
         ${_c55_farm}/mach/${_h} SYMBOLIC)
endforeach()
pd_dtrace_stub(${_c55}/libsecurity_utilities/lib/security_utilities.d
    ${_c55_farm}/security_utilities/utilities_dtrace.h)
pd_dtrace_stub(${_c55}/libsecurity_codesigning/lib/security_codesigning.d
    ${_c55_farm}/security_codesigning/codesigning_dtrace.h)

# Apple's perl generators: the CSSM transition tables, the plugin session bases and the
# error name tables. cssm's also tries for an export list from the asn1 headers and gives
# up after the tables are written, which is all that is used.
find_program(PERL_EXECUTABLE perl REQUIRED)
set(_c55_gen ${CMAKE_CURRENT_BINARY_DIR}/gen55471)
file(MAKE_DIRECTORY ${_c55_gen}/derived_src/security_cdsa_plugin ${_c55_gen}/cdsa_utilities)
execute_process(COMMAND ${PERL_EXECUTABLE} lib/generator.pl lib lib/generator.cfg ${_c55_gen}/derived_src
    WORKING_DIRECTORY ${_c55}/libsecurity_cssm OUTPUT_QUIET ERROR_QUIET)
execute_process(COMMAND ${PERL_EXECUTABLE} lib/generator.pl ../libsecurity_cssm/lib lib/generator.cfg
        ${_c55_gen}/derived_src/security_cdsa_plugin ${_c55_gen}/derived_src/security_cdsa_plugin
    WORKING_DIRECTORY ${_c55}/libsecurity_cdsa_plugin RESULT_VARIABLE _r OUTPUT_QUIET)
if(_r)
    message(FATAL_ERROR "the cdsa_plugin generator failed")
endif()
execute_process(COMMAND ${PERL_EXECUTABLE} ./generator.pl ../../libsecurity_cssm/lib ${_c55_gen}/cdsa_utilities
    WORKING_DIRECTORY ${_c55}/libsecurity_cdsa_utilities/lib RESULT_VARIABLE _r OUTPUT_QUIET)
if(_r)
    message(FATAL_ERROR "the cdsa_utilities generator failed")
endif()
file(GLOB _c55_gen_src ${_c55_gen}/derived_src/security_cdsa_plugin/*.cpp)

set(_c55_src ${_c55_gen_src})
foreach(_dir libsecurity_utilities libsecurity_cdsa_utilities libsecurity_cdsa_client
        libsecurity_cdsa_plugin libsecurity_filedb libsecurity_cssm)
    file(GLOB _s ${_c55}/${_dir}/lib/*.cpp ${_c55}/${_dir}/lib/*.c)
    list(APPEND _c55_src ${_s})
endforeach()
# ccaudit is BSM auditing, pcsc++ and muscle++ are smartcards, iodevices and powerwatch are IOKit power
# and device watchers, vproc++ is launchd's transaction count, dlclientpriv talks to securityd and
# AuthorizationData needs the authorization plugin header, none of which PureDarwin has here
list(FILTER _c55_src EXCLUDE REGEX "/(ccaudit|pcsc\\+\\+|muscle\\+\\+|iodevices|powerwatch|vproc\\+\\+|dlclientpriv|AuthorizationData)\\.cpp$")

add_library(security_cdsa OBJECT ${_c55_src})
# libc++'s own wrapper headers (<stdlib.h> and friends) and libplatform's OSAtomic have to
# come before the libc staging directory the framework's include list starts with
target_include_directories(security_cdsa BEFORE PRIVATE
    ${PUREDARWIN_LIBCXX_PREFIX}/usr/include/c++/v1
    ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libplatform/include
    ${CMAKE_SOURCE_DIR}/src/Libraries/libcxxabi/include
    ${CMAKE_SOURCE_DIR}/src/Libraries/dyld/upstream/include
    ${CMAKE_SOURCE_DIR}/src/Libraries/libdarwin/pd-compat-include
    ${CMAKE_CURRENT_SOURCE_DIR}/compat/cdsa-include
    ${_c55_gen}
    ${_c55_gen}/derived_src
    ${_c55_gen}/cdsa_utilities
    ${CMAKE_SOURCE_DIR}/src/Libraries/libsandbox/include
    ${CMAKE_SOURCE_DIR}/src/Libraries/architecture/include
    ${_c55_farm})
target_include_directories(security_cdsa PRIVATE
    $<TARGET_PROPERTY:Security,INCLUDE_DIRECTORIES>)
target_compile_definitions(security_cdsa PRIVATE
    $<TARGET_PROPERTY:Security,COMPILE_DEFINITIONS>)
# C++03: the sources name a function alignof and use auto_ptr, both gone from later modes
target_compile_options(security_cdsa PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-std=gnu++03>
    $<$<COMPILE_LANGUAGE:CXX>:-nostdinc++>
    -Dmach_msg_overwrite=pd_mach_msg_overwrite -DSecTrustSetAnchorCertificates=pd_SecTrustSetAnchorCertificates -w -Wno-elaborated-enum-base -USEC_IOS_ON_OSX -nostdinc -fPIC -fexceptions -D__FP__
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/compat/pd_cdsa_prefix.h")
target_link_libraries(security_cdsa PRIVATE
    AvailabilityHeaders clang_bootstrap_headers libc_public_headers
    libc_features pthread_common_headers)
add_dependencies(security_cdsa libc_features)

# Symbol ownership: SecStaticCode, SecCode, SecRequirement and the kSecCodeInfo and kSecGuestAttribute keys come from
# this engine, so compat/pd_security_codesign.c is gone and only its keychain-side calls remain in
# compat/pd_security_codesign_misc.c. SecCertificateCopyFirstFieldValue and the other legacy certificate field calls the
# engine uses stay with compat/pd_security_macos_extras.c, and the 59754 asn1 code keeps the CSSMOID tables.
# reqparser.cpp loads its parser from a plug-in bundle, compat/pd_cdsa_reqparser.cpp calls the built-in one.
# Code signing: Apple's engine behind SecStaticCode, SecCode and SecRequirement. Left out are
# the pieces that need things PureDarwin does not have: xar and quarantine (Gatekeeper's
# package and download checks), the assessment and policy database (syspolicy), guest hosting
# through securityd (csprocess and csgeneric build against compat stubs of its client), and signing, which needs the CMS timestamp support. The ANTLR runtime the
# requirement language is parsed with is part of the same tree.
file(GLOB _cs_src ${_c55}/libsecurity_codesigning/lib/*.cpp
    ${_c55}/libsecurity_codesigning/antlr2/src/*.cpp)
list(APPEND _cs_src ${CMAKE_CURRENT_SOURCE_DIR}/compat/pd_cdsa_signing.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/compat/pd_cdsa_reqparser.cpp)
list(FILTER _cs_src EXCLUDE REGEX "/(xar\\+\\+|quarantine\\+\\+|SecAssessment|policyengine|policydb|opaquewhitelist|reqparser|SecCodeHost|signer|SecCodeSigner|CodeSigner|xpcengine|dll)\\.cpp$")
add_library(security_codesigning OBJECT ${_cs_src})
foreach(_prop INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS)
    set_property(TARGET security_codesigning PROPERTY ${_prop} $<TARGET_PROPERTY:security_cdsa,${_prop}>)
endforeach()
target_include_directories(security_codesigning BEFORE PRIVATE
    ${_c55_farm}/security_codesigning
    ${_c55}/libsecurity_codesigning/antlr2)
target_link_libraries(security_codesigning PRIVATE
    AvailabilityHeaders clang_bootstrap_headers libc_public_headers
    libc_features pthread_common_headers)
add_dependencies(security_codesigning libc_features)

target_sources(Security PRIVATE $<TARGET_OBJECTS:security_cdsa> $<TARGET_OBJECTS:security_codesigning>)
target_link_options(Security PRIVATE
    -Wl,-L,${PUREDARWIN_LIBCXX_PREFIX}/usr/lib
    -lc++)
