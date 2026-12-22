# clt.sh - the package receipt of the Command Line Tools, as installer writes it, when this image has them
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# shellcheck shell=bash

clt=Library/Developer/CommandLineTools
if [ -e "$staging/$clt/SDKs/MacOSX.sdk/SDKSettings.json" ] && [ -L "$staging/$clt/usr/bin/clang" ] &&
   [ -e "$staging/usr/bin/clang" ] && [ -e "$staging/usr/bin/ld" ] && [ -e "$staging/usr/bin/make" ]; then
  receipt="$staging/var/db/receipts/com.apple.pkg.CLTools_Executables"
  mkdir -p "$staging/var/db/receipts"
  # the version is PureDarwin's own, these are not Apple's tools. The date is the one every file here has
  cat > "$receipt.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>InstallDate</key>
	<date>1970-01-01T00:00:00Z</date>
	<key>InstallPrefixPath</key>
	<string></string>
	<key>InstallProcessName</key>
	<string>PureDarwin image</string>
	<key>PackageIdentifier</key>
	<string>com.apple.pkg.CLTools_Executables</string>
	<key>PackageVersion</key>
	<string>$PD_RELEASE</string>
</dict>
</plist>
EOF
  # the folders and the links whose tool is in this image, the SDK is a package of its own on macOS
  (cd "$staging" && find "$clt" -path "$clt/SDKs" -prune -o -print | sort | while read -r f; do
    if [ ! -L "$f" ] || [ -e "$staging$(readlink "$f")" ]; then echo "$f"; fi
  done) > "$receipt.files"
fi
