{ lib
, runCommand
, mkfontscale
, dejavu_fonts
}:

# the system fonts live where macOS keeps them, so sandbox profiles that allow /System/Library/Fonts
# (Chrome's renderer) can read them. /usr/share/fonts points there for X11 and fontconfig
runCommand "puredarwin-fonts" { nativeBuildInputs = [ mkfontscale ]; meta.license = dejavu_fonts.meta.license; } ''
  fonts="$out/System/Library/Fonts/Supplemental"
  mkdir -p "$fonts" "$out/usr/share"
  cp ${dejavu_fonts}/share/fonts/truetype/*.ttf "$fonts/"
  chmod u+w "$fonts"/*.ttf

  cd "$fonts"
  mkfontscale .
  mkfontdir .
  ln -s ../../System/Library/Fonts/Supplemental "$out/usr/share/fonts"
''
