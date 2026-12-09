# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, fetchFromGitHub
, cmake
, ninja
, python3
, mingwAarch64Cc
, mingwAarch64Pthreads
, mingwArm64ecSysroot
, fexVersion ? "2604"
}:

stdenv.mkDerivation (finalAttrs: {
  pname = "puredarwin-fex-wow64";
  version = fexVersion;

  src = fetchFromGitHub {
    owner = "FEX-Emu";
    repo = "FEX";
    tag = "FEX-${finalAttrs.version}";
    hash = "sha256-E1AQUYu4hmpDAIWuHSPM4kjPSRlSffHp2gQ8Za8mH0s=";
    fetchSubmodules = true;
  };

  postPatch = ''
    substituteInPlace FEXHeaderUtils/FEXHeaderUtils/Syscalls.h \
      --replace-fail '#include <sched.h>' \
        '#ifndef _WIN32
#include <sched.h>
#endif'
    # FEX's Windows allocator and stats code issue raw Linux system calls (svc #0 with a Linux number),
    # which are an illegal instruction on Darwin. The two allocator hooks only name and advise memory, and
    # the pid can come from Windows
python3 - <<'PY'
import re
p = 'Source/Windows/Common/Allocator.cpp'
s = open(p).read()
s = s.replace('auto Result = prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, Ptr, Size, Name);', 'auto Result = (Name, Ptr, Size, 1);')
s = re.sub(r'\n    madvise\(Ptr, Size, Control[^\n]*\n', '\n    (void)Ptr; (void)Size; (void)Control;\n', s)
open(p, 'w').write(s)
p = 'Source/Windows/ARM64EC/Module.S'
s = open(p).read()
old = '  ldr w11, [x17, x16, lsl #2]\n  add x11, x11, x9\nend:\n  ret\n'
s = s.replace('  subs x16, x11, x9\n  b.lo end\n', '  subs x16, x11, x9\n  b.lo fallback\n')
s = s.replace('  cmp x16, x17\n  b.hi end\n', '  cmp x16, x17\n  b.hi fallback\n')
new = ('  ldr w17, [x17, x16, lsl #2]\n  cbz w17, fallback\n  add x11, x17, x9\nend:\n  ret\n'
       '  // targets outside ntdll or without a redirection there (FEX also calls ucrtbase, Wine exports x64 stubs): leave them to the OS call checker\n'
       'fallback:\n  adrp x16, OriginalCallChecker\n  ldr x16, [x16, #:lo12:OriginalCallChecker]\n  cbz x16, end\n  br x16\n')
assert old in s
s = s.replace(old, new)
open(p, 'w').write(s)
p = 'Source/Windows/ARM64EC/Module.cpp'
s = open(p).read()
old = 'uint32_t NtDllRedirectionLUTSize;\n'
assert old in s
s = s.replace(old, old + '// The call checker the loader installed in this module, used for targets the LUT does not know\nuintptr_t OriginalCallChecker;\n', 1)
old = '  WriteModuleRVA(Module, CHPEMetadata->__os_arm64x_dispatch_call, &CheckCall);'
assert old in s
s = s.replace(old, '  if (CHPEMetadata->__os_arm64x_dispatch_call) {\n    OriginalCallChecker = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(Module) + CHPEMetadata->__os_arm64x_dispatch_call);\n  }\n' + old, 1)
open(p, 'w').write(s)
p = 'Source/Windows/Common/SHMStats.cpp'
s = open(p).read()
s = re.sub(r'__attribute__\(\(naked\)\) uint64_t linux_getpid\(\) \{.*?\n\}\n', 'uint64_t linux_getpid() { return GetCurrentProcessId(); }\n', s, flags=re.S)
open(p, 'w').write(s)
PY
    ! grep -q 'svc #0' Source/Windows/Common/SHMStats.cpp
    grep -q 'auto Result = (Name, Ptr, Size, 1);' Source/Windows/Common/Allocator.cpp
  '';

  nativeBuildInputs = [
    cmake
    ninja
    (python3.withPackages (ps: [ ps.setuptools ]))
    mingwAarch64Cc
  ];

  configurePhase = ''
    runHook preConfigure
    export PATH="${mingwAarch64Cc}/bin:$PATH"

    # FEX uses pthreads for thread management (FEXCore/Source/Utils/Threads.cpp).
    # On mingw those live in winpthreads, which nixpkgs builds but does not put
    # on the compiler's default include/library path.
    export CFLAGS="-I${mingwAarch64Pthreads}/include $CFLAGS"
    export CXXFLAGS="-I${mingwAarch64Pthreads}/include $CXXFLAGS"
    export LDFLAGS="-L${mingwAarch64Pthreads}/lib $LDFLAGS"

    fexcmake() { cmake -S . -B "$1" -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=$PWD/Data/CMake/toolchain_mingw.cmake \
      -DMINGW_TRIPLE="$2" \
      -DENABLE_LTO=False \
      `# required for mac host builds since /proc/cpuinfo doesn't exist (Scripts/aarch64_fit_native.py)` \
      `# fallback on x86-64 linux is cortex-a57, which is mostly fine, but on an armv8.1+ linux host` \
      `# this could emit instructions that trap on PD's oldest hardware (ref: toolchain.nix)` \
      -DTUNE_CPU=apple-a10 \
      -DBUILD_TESTING=False \
      -DBUILD_TESTS=False \
      -DBUILD_THUNKS=False \
      -DENABLE_ASSERTIONS=False \
      -DOVERRIDE_VERSION=${finalAttrs.version} \
      `# GIT_HASH is split into a 20-byte array; the default "Unknown" is not` \
      `# 40 hex chars so it expands to 0xUn,0xkn,... and fails to compile.` \
      `# There is no .git in a nix source, so give it a valid placeholder.` \
      -DOVERRIDE_HASH=0000000000000000000000000000000000000000 \
      -DCMAKE_INSTALL_PREFIX=$out
    }
    fexcmake build aarch64-w64-mingw32
    # the ARM64EC half: x86_64 programs, through the sysroot's own clang and C++ runtimes
    (
      export PATH="${mingwArm64ecSysroot}/bin-fex:$PATH"
      unset CFLAGS CXXFLAGS LDFLAGS
      fexcmake build-ec arm64ec-w64-mingw32
    )
    runHook postConfigure
  '';

  buildPhase = ''
    runHook preBuild
    # Only the WoW64 backend; the rest of FEX targets Linux.
    ninja -C build wow64fex
    PATH="${mingwArm64ecSysroot}/bin-fex:$PATH" ninja -C build-ec arm64ecfex
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    dll=$(find build -name 'libwow64fex.dll' | head -1)
    if [ -z "$dll" ]; then
      echo "fex-wow64: libwow64fex.dll was not produced" >&2
      find build -name '*.dll' >&2
      exit 1
    fi
    # Wine looks for the WoW64 CPU backend alongside its own PE modules.
    mkdir -p $out/usr/lib/wine/aarch64-windows
    cp "$dll" $out/usr/lib/wine/aarch64-windows/
    ecdll=$(find build-ec -name libarm64ecfex.dll | head -1)
    [ -n "$ecdll" ] || { echo "fex-wow64: libarm64ecfex.dll was not produced" >&2; exit 1; }
    cp "$ecdll" $out/usr/lib/wine/aarch64-windows/
    echo "fex-wow64: installed $dll"
    runHook postInstall
  '';

  dontFixup = true;

  meta = with lib; {
    description = "FEX x86-to-ARM64 translator as libwow64fex.dll, the CPU backend for Wine's new WoW64";
    platforms = platforms.unix;
  };
})
