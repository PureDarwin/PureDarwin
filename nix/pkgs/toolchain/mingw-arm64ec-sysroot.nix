{ stdenv
, lib
, cmake
, ninja
, python3
, gnumake
, bash
, llvmPackages
, mingwHeaders
, mingwSrc
}:

# A mingw-w64 sysroot for the arm64ec-w64-windows-gnu target, in the manner of llvm-mingw: the CRT and
# import libraries, compiler-rt builtins, winpthreads and the LLVM C++ runtimes, all built for ARM64EC
# with LLVM's own clang and lld. The nixpkgs mingw cross set has no arm64ec triple.
stdenv.mkDerivation {
  pname = "mingw-w64-arm64ec-sysroot";
  version = "13.0.0";

  src = mingwSrc;
  dontConfigure = true;
  dontFixup = true;

  nativeBuildInputs = [ cmake ninja python3 gnumake bash ];

  buildPhase = ''
    runHook preBuild
    CL=${llvmPackages.clang-unwrapped}
    LLD=${llvmPackages.lld}
    LLVM=${llvmPackages.llvm}
    MONO=${llvmPackages.libllvm.monorepoSrc}
    S=$out
    mkdir -p $S/lib $S/include $S/bin
    cp -r ${mingwHeaders}/include/. $S/include/
    chmod -R u+w $S

    # compiler and binutils under the triple's names. The libraries appended at the end are the ones
    # a program linked with this sysroot needs, the compile-only steps below never see them
    for t in clang cc; do cat > $S/bin/arm64ec-w64-mingw32-$t <<EOF
    #!/bin/sh
    exec $CL/bin/clang --target=arm64ec-w64-windows-gnu --sysroot=$S -fuse-ld=$LLD/bin/ld.lld -isystem $S/include -L$S/lib -Qunused-arguments "\$@"
    EOF
    done
    for t in clang++ c++; do cat > $S/bin/arm64ec-w64-mingw32-$t <<EOF
    #!/bin/sh
    exec $CL/bin/clang++ --target=arm64ec-w64-windows-gnu --sysroot=$S -fuse-ld=$LLD/bin/ld.lld -stdlib=libc++ -nostdinc++ -isystem $S/include/c++/v1 -isystem $S/include -L$S/lib -Qunused-arguments "\$@"
    EOF
    done
    cp $S/bin/arm64ec-w64-mingw32-clang $S/bin/clang
    # callers that ask for -fuse-ld=lld find it next to the compilers
    ln -s $LLD/bin/ld.lld $S/bin/ld.lld
    for t in ar ranlib strip objcopy nm objdump dlltool windres; do
      ln -s $LLVM/bin/llvm-$t $S/bin/arm64ec-w64-mingw32-$t
    done
    chmod +x $S/bin/arm64ec-w64-mingw32-clang* $S/bin/arm64ec-w64-mingw32-c++ $S/bin/arm64ec-w64-mingw32-cc $S/bin/clang
    # the same wrappers for FEX's build, which links against these libraries by default
    mkdir -p $S/bin-fex
    for f in $S/bin/arm64ec-w64-mingw32-clang $S/bin/arm64ec-w64-mingw32-cc $S/bin/arm64ec-w64-mingw32-clang++ $S/bin/arm64ec-w64-mingw32-c++ $S/bin/clang; do
      extra="-lwinpthread -lmingwex -lucrt -lkernel32"
      case $f in *++) extra="$extra -Wl,--allow-multiple-definition";; *c++) extra="$extra -Wl,--allow-multiple-definition";; esac
      sed "s|\"\$@\"\$|\"\$@\" $extra|" $f > $S/bin-fex/$(basename $f)
      chmod +x $S/bin-fex/$(basename $f)
    done
    ln -s $LLD/bin/ld.lld $S/bin-fex/ld.lld
    for t in ar ranlib strip objcopy nm objdump dlltool windres; do
      ln -s $LLVM/bin/llvm-$t $S/bin-fex/arm64ec-w64-mingw32-$t
    done
    export PATH=$S/bin:$PATH

    # the CRT and the import libraries. Its cfguard stub is x86_64 assembly, so that one file goes to the
    # plain clang
    mkdir crt-build; cd crt-build
    cat > cc-crt <<EOF
    #!/bin/sh
    case "\$*" in *x86_64-windows-gnu*) exec $CL/bin/clang "\$@";; esac
    exec $S/bin/arm64ec-w64-mingw32-clang "\$@"
    EOF
    chmod +x cc-crt
    ../mingw-w64-crt/configure --host=arm64ec-w64-mingw32 --prefix=$S --with-sysroot=$S \
      --disable-lib32 --disable-lib64 --disable-libarm32 --enable-libarm64 \
      CC=$PWD/cc-crt AR=arm64ec-w64-mingw32-ar RANLIB=arm64ec-w64-mingw32-ranlib DLLTOOL=arm64ec-w64-mingw32-dlltool \
      CFLAGS="-O2"
    make -j$NIX_BUILD_CORES
    make install
    cd ..

    # compiler-rt builtins, which the clang driver and libgcc.a both ask for
    # emupac.cpp wants x30 by name, which the arm64ec target refuses and nothing here needs
    mkdir -p mono/compiler-rt/lib/builtins
    for e in $MONO/*; do [ "$(basename $e)" = compiler-rt ] || ln -s $e mono/; done
    for e in $MONO/compiler-rt/*; do [ "$(basename $e)" = lib ] || ln -s $e mono/compiler-rt/; done
    for e in $MONO/compiler-rt/lib/*; do [ "$(basename $e)" = builtins ] || ln -s $e mono/compiler-rt/lib/; done
    for e in $MONO/compiler-rt/lib/builtins/*; do [ "$(basename $e)" = CMakeLists.txt ] || ln -s $e mono/compiler-rt/lib/builtins/; done
    sed /emupac/d $MONO/compiler-rt/lib/builtins/CMakeLists.txt > mono/compiler-rt/lib/builtins/CMakeLists.txt
    cmake -S mono/compiler-rt/lib/builtins -B builtins -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=$S/bin/arm64ec-w64-mingw32-clang -DCMAKE_ASM_COMPILER=$S/bin/arm64ec-w64-mingw32-clang \
      -DCMAKE_AR=$S/bin/arm64ec-w64-mingw32-ar -DCMAKE_RANLIB=$S/bin/arm64ec-w64-mingw32-ranlib \
      -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCOMPILER_RT_DEFAULT_TARGET_ONLY=ON \
      -DCMAKE_C_COMPILER_TARGET=arm64ec-w64-windows-gnu -DCMAKE_ASM_COMPILER_TARGET=arm64ec-w64-windows-gnu \
      -DLLVM_CMAKE_DIR=$MONO/llvm/cmake/modules
    ninja -C builtins
    cp builtins/lib/windows/libclang_rt.builtins-arm64ec.a $S/lib/
    ln -s libclang_rt.builtins-arm64ec.a $S/lib/libgcc.a
    ln -s libclang_rt.builtins-arm64ec.a $S/lib/libclang_rt.builtins.a

    # winpthreads. strsafe's inline copy is not emitted at the optimization level it builds with, so the
    # one call in thread.c is spelled out
    cp -r mingw-w64-libraries/winpthreads wp-src
    chmod -R u+w wp-src
    sed -i 's/result = StringCchCopyNA (name, len, tv->thread_name, len - 1);/strncpy (name, tv->thread_name, len - 1); name[len - 1] = 0; result = 0;/' wp-src/src/thread.c
    mkdir wp-build; cd wp-build
    ../wp-src/configure --host=arm64ec-w64-mingw32 --prefix=$S --disable-shared --enable-static \
      CC=arm64ec-w64-mingw32-clang CFLAGS=-O2 AR=arm64ec-w64-mingw32-ar RANLIB=arm64ec-w64-mingw32-ranlib \
      DLLTOOL=arm64ec-w64-mingw32-dlltool RC="arm64ec-w64-mingw32-windres -I$S/include"
    make -j$NIX_BUILD_CORES
    make install
    cd ..
    ln -s libunwind.a $S/lib/libgcc_eh.a || true

    # libunwind, libc++abi and libc++
    FL="--sysroot=$S -isystem $S/include -D_WIN32_WINNT=0x0f00"
    cmake -S $MONO/runtimes -B runtimes -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$S \
      -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=$S/bin/arm64ec-w64-mingw32-clang -DCMAKE_CXX_COMPILER=$S/bin/arm64ec-w64-mingw32-clang++ \
      -DCMAKE_AR=$S/bin/arm64ec-w64-mingw32-ar -DCMAKE_RANLIB=$S/bin/arm64ec-w64-mingw32-ranlib \
      -DCMAKE_C_FLAGS="$FL" -DCMAKE_CXX_FLAGS="$FL" -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
      -DLLVM_ENABLE_RUNTIMES="libunwind;libcxxabi;libcxx" -DLLVM_CMAKE_DIR=$MONO/llvm/cmake/modules \
      -DLIBUNWIND_USE_COMPILER_RT=ON -DLIBUNWIND_ENABLE_SHARED=OFF -DLIBUNWIND_ENABLE_STATIC=ON \
      -DLIBCXXABI_USE_COMPILER_RT=ON -DLIBCXXABI_ENABLE_SHARED=OFF -DLIBCXXABI_USE_LLVM_UNWINDER=ON -DLIBCXXABI_ENABLE_STATIC_UNWINDER=ON \
      -DLIBCXX_USE_COMPILER_RT=ON -DLIBCXX_ENABLE_SHARED=OFF -DLIBCXX_ENABLE_STATIC=ON -DLIBCXX_HAS_WIN32_THREAD_API=OFF -DLIBCXX_HAS_PTHREAD_API=ON \
      -DLIBCXX_ENABLE_FILESYSTEM=ON -DLIBCXX_INSTALL_MODULES=OFF -DLIBCXX_ENABLE_STATIC_ABI_LIBRARY=ON -DLIBCXX_CXX_ABI=libcxxabi \
      -DLIBCXX_ENABLE_NEW_DELETE_DEFINITIONS=ON -DLIBCXXABI_ENABLE_NEW_DELETE_DEFINITIONS=OFF
    ninja -C runtimes
    ninja -C runtimes install
    runHook postBuild
  '';

  installPhase = "true";

  meta = {
    description = "mingw-w64 CRT, compiler-rt, winpthreads and the LLVM C++ runtimes for arm64ec-w64-windows-gnu";
    license = with lib.licenses; [ zpl21 publicDomain isc asl20 llvm-exception ];
  };
}
