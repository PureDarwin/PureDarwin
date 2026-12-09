# x86_64 and arm64 build libSystem as Apple does, an umbrella over /usr/lib/system,
# the other targets still link it as one dylib
if(PUREDARWIN_ARM32 OR PUREDARWIN_RISCV64)
    include(monolith.cmake)
else()
    include(umbrella.cmake)
endif()
