#!/bin/zsh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# runs every framework test once at boot, results on the console between FWTEST markers
sleep 3
cd /tmp
echo "FWTEST BEGIN"
for t in cs as iokit hid media objc misc ffsyms tokenizer music ae shape gradient bitmap glyph vscode hitheme fnd fnddoc types url open_items invocation capi jrs fscat jsc bonjour; do
  /usr/local/libexec/fwtests/${t}_test
  echo "FWTEST $t exit=$?"
done
/usr/local/libexec/fwtests/audio_test 3
echo "FWTEST audio exit=$?"
echo "FWTEST END"
