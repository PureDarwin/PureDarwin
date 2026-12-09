# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, cmake
, ninja
}:

stdenv.mkDerivation {
  pname = "libapfsrw";
  version = "0.1";

  src = ../../../projects/libapfsrw;

  nativeBuildInputs = [ cmake ninja ];

  cmakeFlags = [
    "-DCMAKE_BUILD_TYPE=Release"
  ];

  meta = with lib; {
    description = "PureDarwin userspace APFS image read/write library and tool";
    platforms = platforms.unix;
  };
}
