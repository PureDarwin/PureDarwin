# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Ladybird.app in /Applications, the default browser of the desktop images
{ lib, pkgs, ladybird, ladybird-qtbase }:

pkgs.runCommand "puredarwin-ladybird-app" {
  meta.license = lib.licenses.bsd2;
  # Ladybird and the Qt, ANGLE and Skia it carries, for the image's licences and sources
  passthru.licenceComponents = [ ladybird ladybird-qtbase ];
} ''
  mkdir -p $out/Applications
  cp -a ${ladybird}/bundle/Ladybird.app $out/Applications/
  chmod -R u+w $out/Applications/Ladybird.app
  # the cross build makes an empty app_icon.icns without iconutil, the Dock and Finder take AppIcon.png first
  cp ${ladybird.src}/UI/Icons/macos/app_icon.iconset/icon_512x512.png $out/Applications/Ladybird.app/Contents/Resources/AppIcon.png
''
