# dylib-from-static.nix - a /usr/lib dylib at the install name macOS apps link against, from a library's static archive
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ stdenv
, lib
, darwinCrossToolchain
, nativeLd
, libSystem
, appleSdk
, targetTriple ? "x86_64-apple-darwin20.4"
, pname
, version
, static
# archive: the .a inside static/lib, installName: what dependents record
, archive
, installName
, compatVersion ? "1.0.0"
, currentVersion ? "1.0.0"
# links: further names in /usr/lib to leave as symlinks to it
, links ? [ ]
# needs: dylibs the result itself links, as { dir; name; }
, needs ? [ ]
# exported: symbol globs to export when the archive pulls in static dependencies whose symbols must stay private
, exported ? [ ]
# aliasSuffix: also export every symbol of the archive under its name plus this suffix, as ncurses 6.0 builds do with $NCURSES60
, aliasSuffix ? null
}:

stdenv.mkDerivation {
  inherit pname version;
  dontUnpack = true;
  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    ${lib.optionalString (exported != [ ]) "printf '%s\\n' ${lib.escapeShellArgs exported} > exports.txt"}
    cc="${darwinCrossToolchain}/bin/${targetTriple}-clang"
    aliases=""
    ${lib.optionalString (aliasSuffix != null) ''
      sfx='${aliasSuffix}'
      for s in $(${darwinCrossToolchain}/bin/${targetTriple}-nm -g ${static}/lib/${archive} 2>/dev/null | awk 'NF==3 && $2 ~ /^[TDBSC]$/ {print $3}' | sort -u); do
        aliases="$aliases -Wl,-alias,$s,$s$sfx"
      done
    ''}
    $cc -dynamiclib \
      -isysroot "${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk" \
      -fuse-ld=${nativeLd}/bin/ld \
      -nostdlib \
      -L${libSystem}/usr/lib \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-platform_version,macos,26.5,26.5 \
      -install_name ${installName} \
      -compatibility_version ${compatVersion} \
      -current_version ${currentVersion} \
      -Wl,-force_load,${static}/lib/${archive} \
      ${lib.concatMapStringsSep " " (n: "-L${n.dir} -l${n.name}") needs} \
      ${lib.optionalString (exported != [ ]) "-Wl,-exported_symbols_list,exports.txt"} \
      $aliases \
      -lSystem \
      -o out.dylib
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    mkdir -p $out/usr/lib
    cp out.dylib $out/usr/lib/${baseNameOf installName}
    ${lib.concatMapStringsSep "\n" (l: "ln -sf ${baseNameOf installName} $out/usr/lib/${l}") links}
    runHook postInstall
  '';

  dontFixup = true;

  # the licence is the static archive's
  passthru.licenceComponents = [ static ];
  meta.platforms = lib.platforms.unix;
}
