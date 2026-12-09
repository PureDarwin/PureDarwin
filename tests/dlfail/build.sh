#!/bin/sh
# build.sh OUT - cross build dlfail and its test images into OUT, run "dlfail OUT" in the guest
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# CC and SDK name the cross clang and the SDK root, the ObjC images bind libobjc at run time
set -e
S=$(cd "$(dirname "$0")" && pwd)
O=${1:?out dir}
mkdir -p "$O"
C="${CC:?} -isysroot ${SDK:?} -mmacosx-version-min=26.5 -O1"
$C -dynamiclib "$S/dep.c" -install_name @loader_path/libdep.dylib -o "$O/libdep.dylib"
$C -dynamiclib "$S/bad.c" "$O/libdep.dylib" -Wl,-flat_namespace -Wl,-undefined,dynamic_lookup -install_name @loader_path/bad1.dylib -o "$O/bad1.dylib"
$C -bundle "$S/bad.c" "$O/libdep.dylib" -Wl,-undefined,dynamic_lookup -o "$O/bad2.bundle"
$C -bundle "$S/badobjc.m" -Wl,-undefined,dynamic_lookup -o "$O/badobjc1.bundle"
$C -bundle "$S/badobjc.m" -Wl,-undefined,dynamic_lookup -Wl,-flat_namespace -o "$O/badobjc2.bundle"
$C -dynamiclib "$S/depobjc.m" -Wl,-undefined,dynamic_lookup -install_name @loader_path/libdepobjc.dylib -o "$O/libdepobjc.dylib"
$C -bundle "$S/badobjc3.m" "$O/libdepobjc.dylib" -Wl,-undefined,dynamic_lookup -o "$O/badobjc3.bundle"
$C -dynamiclib "$S/good.c" -install_name @loader_path/good.dylib -o "$O/good.dylib"
$C "$S/dlfail.c" -o "$O/dlfail"
