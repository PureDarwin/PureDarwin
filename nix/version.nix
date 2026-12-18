# version.nix - PureDarwin's versions, in release file names and the system's SystemVersion.plist
#
# release: PureDarwin's own version, the year and month it ships (a hotfix is 2026.12.1), the one people see
# version: the macOS version the system is compatible with, the one applications check
# build:   the macOS build that goes with it
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{
  release = "2026.12.1";
  version = "26.5";
  build = "25F74";
}
