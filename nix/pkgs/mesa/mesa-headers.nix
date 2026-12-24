# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ lib, runCommand, writeText, mesa }:

# The GL, GLES and EGL headers from Mesa's source, the same files the build installs, and tbd stubs of libGL and libGLU,
# which OpenGL.framework passes on. What only compiles and links against them takes these, so that a change to Mesa or
# LLVM does not rebuild it. link-stubs holds the libraries' exported names
let
  stub = name:
    writeText "${name}.1.tbd" ''
      --- !tapi-tbd
      tbd-version:     4
      targets:         [ x86_64-macos, arm64-macos ]
      install-name:    '/usr/lib/${name}.1.dylib'
      exports:
        - targets:         [ x86_64-macos, arm64-macos ]
          symbols:         [ ${lib.concatStringsSep ", " (lib.filter (s: s != "") (lib.splitString "\n" (builtins.readFile (./link-stubs + "/${name}.exports"))))} ]
      ...
    '';
in
runCommand "puredarwin-mesa-headers-${mesa.version}" { } ''
  mkdir -p src $out/usr/include $out/usr/lib
  tar -xf ${mesa.src} -C src --strip-components=1 --wildcards '*/include/*'
  cp ${stub "libGL"} $out/usr/lib/libGL.1.tbd
  cp ${stub "libGLU"} $out/usr/lib/libGLU.1.tbd
  cd src/include
  rm -f GL/glx.h GL/glxext.h GL/wglext.h GL/mesa_glinterop.h
  cp -r EGL GL GLES2 GLES3 KHR $out/usr/include/
''
