#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# vm-run.sh COMMAND: type a command at the headless VM's serial root shell, output lands in vm-serial.log
base=${ARGON_VM_DIR:?set ARGON_VM_DIR to the directory nix run .#argon-vm-headless printed}
printf '%s\n' "$*" | socat - "unix:$base/vm-serial" > /dev/null
