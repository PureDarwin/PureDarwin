# pd-cache-builder.nix - dyld-1335's shared cache builder and dyld_shared_cache_util, built for the Linux build host
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ lib
, llvmPackages
, cmake
, ninja
, openssl
, sqlite
, libblocksruntime
}:

let
  root = ../../..;
  # the builder tree, dyld-1335's sources and the few in-tree headers its forwarding headers name
  src = lib.fileset.toSource {
    inherit root;
    fileset = lib.fileset.unions [
      (root + "/tools/dyld-cache-builder")
      (root + "/src/Libraries/dyld4/upstream")
      (root + "/src/Libraries/dyld4/compat-include/PrebuiltLoader_version.h")
      (root + "/src/Kernel/xnu/EXTERNAL_HEADERS/mach-o")
      (root + "/src/Kernel/xnu/osfmk/mach/machine.h")
      (root + "/src/Libraries/libunwind/include/mach-o/compact_unwind_encoding.h")
      (root + "/src/Libraries/AvailabilityVersions/include/dyld/VersionMap.h")
      (root + "/tools/cctools/include")
    ];
  };
in
llvmPackages.libcxxStdenv.mkDerivation {
  pname = "pd-cache-builder";
  version = "1335";
  inherit src;
  sourceRoot = "${src.name}/tools/dyld-cache-builder";

  nativeBuildInputs = [ cmake ninja ];
  buildInputs = [ openssl sqlite libblocksruntime ];

  cmakeFlags = [ "-DCMAKE_BUILD_TYPE=Release" ];

  meta.mainProgram = "pd-cache-builder";
}
