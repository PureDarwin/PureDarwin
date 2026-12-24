# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# System.kext, the codeless bundles that name the kernel's own interfaces (com.apple.kpi.bsd and the rest), with the
# kernel's version filled in. Every kernel collection is built with them, on the build machine and by pd-rebuild-kc
{ runCommand }:
let
  version = "25.5.0";
  versionShort = "25.5";
in
runCommand "puredarwin-system-kext" { } ''
  cd ${../../src/Kernel/xnu/config/System.kext}
  find . -name Info.plist | while read -r p; do
    mkdir -p "$out/System/Library/Extensions/System.kext/$(dirname "$p")"
    sed -e 's/###KERNEL_VERSION_LONG###/${version}/g' -e 's/###KERNEL_VERSION_SHORT###/${versionShort}/g' \
      "$p" > "$out/System/Library/Extensions/System.kext/$p"
  done
''
