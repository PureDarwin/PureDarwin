# swift-toolchain-baseline.nix - the swift.org toolchain with PureDarwin's arm64 instruction set as the default
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ lib
, runCommand
, runtimeShell
, swiftToolchain
}:

# swiftc and its clang compile for an M1 when the target is arm64 macOS, and the code then dies with SIGILL on the
# ThinkPad X13s and every other chip below ARMv8.4. The cross clang has the same default, see baselineCpu in toolchain.nix
let
  cpu = "apple-a10";
  wrapper = tool: flag: ''
    rm $out/bin/${tool}
    cat > $out/bin/${tool} <<'EOF'
    #!${runtimeShell}
    for a in "$@"; do
      case "$a" in
        arm64-apple-* | --target=arm64-apple-*) exec ${swiftToolchain}/bin/${tool} "$@" ${flag} ;;
      esac
    done
    exec ${swiftToolchain}/bin/${tool} "$@"
    EOF
    chmod +x $out/bin/${tool}
  '';
in
runCommand "swift-toolchain-baseline-${swiftToolchain.version}" {
  inherit (swiftToolchain) version;
  meta = removeAttrs swiftToolchain.meta [ "position" ] // {
    description = "${swiftToolchain.meta.description}, for every arm64 CPU PureDarwin runs on";
  };
} ''
  mkdir -p $out/bin
  for f in ${swiftToolchain}/*; do
    [ "''${f##*/}" = bin ] || ln -s "$f" $out/
  done
  ln -s ${swiftToolchain}/bin/* $out/bin/
  ${wrapper "clang" "-mcpu=${cpu}"}
  ${wrapper "clang++" "-mcpu=${cpu}"}
  ${wrapper "swiftc" "-target-cpu ${cpu}"}
''
