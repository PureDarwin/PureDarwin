# the system font set in /System/Library/Fonts, each family fetched from its upstream with its licence
{ lib
, stdenvNoCC
, runCommand
, fetchzip
, fetchurl
, source-code-pro
, gyre-fonts
, liberation_ttf
, courier-prime
, noto-fonts-monochrome-emoji
, noto-fonts-cjk-sans
}:

let
  inter = fetchzip {
    url = "https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip";
    sha256 = "115avnh5g43hjvrlpygrdxgl76c5knrsbpqaiax9hyf0y4m4mxz6";
    stripRoot = false;
  };
  # the GUST Font License the TeX Gyre fonts are under, nixpkgs ships the fonts without it
  gustLicense = fetchurl {
    url = "https://www.gust.org.pl/projects/e-foundry/licenses/GUST-FONT-LICENSE.txt";
    sha256 = "sha256-XrYbuDa7GEXvZocXyxWzgumXdIziYp5DiMxeTD+k5DM=";
  };
  lppl = fetchurl {
    url = "https://www.latex-project.org/lppl/lppl-1-3c.txt";
    sha256 = "sha256-wa5uF5ptKLvVxIP7rMdErMdeki1ZgoHcM5CqsmEm4WM=";
  };
  # nixpkgs' Source Code Pro is the font files alone, this is the OFL with Adobe's notice from the release tag
  sourceCodeProLicence = fetchurl {
    url = "https://raw.githubusercontent.com/adobe-fonts/source-code-pro/2.042R-u/1.062R-i/1.026R-vf/LICENSE.md";
    sha256 = "1zxqwk2ivcvaixdnd65sk44gwifsxl4f9w3chsx9p3iqlll0x53w";
  };
  # Symbols Nerd Font Mono, the icons alone, for Terminal's private-use glyphs
  nerdFontsVersion = "3.5.1";
  nerdFontsSymbols = fetchzip {
    url = "https://github.com/ryanoasis/nerd-fonts/releases/download/v${nerdFontsVersion}/NerdFontsSymbolsOnly.tar.xz";
    sha256 = "sha256-vMr9A7F3dXhU66Kdnd8JO1cL3wZ007wOTP3OHukhF78=";
    stripRoot = false;
  };
  # the licence of each glyph set in it, from the Nerd Fonts tree at the release tag or the set's upstream
  nerdGlyphs = "https://raw.githubusercontent.com/ryanoasis/nerd-fonts/v${nerdFontsVersion}/src/glyphs";
  nerdLicences = {
    codicons = { url = "${nerdGlyphs}/codicons/LICENSE.txt"; sha256 = "07r1l20lhvwnnwyman2ghn2ndzrlpqf43xvvn1jv8qc9j7x9l8yn"; };
    font-awesome = { url = "${nerdGlyphs}/font-awesome/LICENSE.txt"; sha256 = "0pfv7jp32mhm4my9wcxwrw9ggksik9p1v7fxh1grzm4nhj04ly6y"; };
    materialdesign = { url = "${nerdGlyphs}/materialdesign/LICENSE"; sha256 = "0ad8rcyff1c6l1zmds60n502sk038b1nb7wrkchi0vdaph2n7biv"; };
    octicons = { url = "${nerdGlyphs}/octicons/LICENSE"; sha256 = "0qwvk8xw220lrbsm5bwg6f5dwgqw06ncsjj8vpm9xng8z516d22g"; };
    pomicons = { url = "${nerdGlyphs}/pomicons/LICENSE"; sha256 = "1khhyvq09ia97adkan9d111yqs4xdrcxncw8qa3z50snfjlrfiyb"; };
    powerline-extra = { url = "${nerdGlyphs}/powerline-extra/LICENSE"; sha256 = "0snj0i1m9gba9jmnfv0fmqhjwgmmg0sirbxj8m0w49k8isjhfhsl"; };
    powerline-symbols = { url = "${nerdGlyphs}/powerline-symbols/LICENSE.txt"; sha256 = "1gikg54q4vw6ijk0mhry5ggw8b192q4hv8z4v0sq2iil8xg3bma6"; };
    weather-icons = { url = "${nerdGlyphs}/weather-icons/OFL.txt"; sha256 = "1437yaachdqpshdfqzkf38xyrq6cp7w5l12givb30ypmlk4fvkb9"; };
    devicons = { url = "https://raw.githubusercontent.com/devicons/devicon/32fe1d3b3f36ad11f90ab94f7db59738139c2bf6/LICENSE"; sha256 = "0r6n734dfwld6n9cf5v5h4grn7qjjpfxdzchb2gmp4aa3ms9848j"; };
    seti-ui = { url = "https://raw.githubusercontent.com/jesseweed/seti-ui/2d6c5e68b4ded73c92dac291845ee44e1182d511/LICENSE.md"; sha256 = "122vaxjb7g9k7cmh0dzrbvhb0fbmycy03mp2n2kj18m0qs4dilnl"; };
    font-awesome-extension = { url = "https://raw.githubusercontent.com/AndreLZGava/font-awesome-extension/09d80249058ee8018a45da30add4339289dbb466/LICENCE"; sha256 = "19abqqwp30dal5vm3d59rks6m38ng0xcmgk5zxspll64f7biayxl"; };
    font-logos = { url = "https://raw.githubusercontent.com/lukas-w/font-logos/d3bf5d299e54595db1b19681a0cc57ab10454857/LICENSE"; sha256 = "1kcv9khwca5zb2m6va64xmz2smrhc70h9jliqcg1k72pc3mv9nc8"; };
    extraglyphs-hack = { url = "https://raw.githubusercontent.com/source-foundry/Hack/a737c121cabb337fdfe655d8c7304729f351e30f/LICENSE.md"; sha256 = "08r646mq2cx77n64l290h16awhjfp4l4cc6zxjqb8n8cg5ybnq8z"; };
    power-symbols-iec = { url = "https://raw.githubusercontent.com/jloughry/Unicode/805536fb6f93604da985d80e0c6b099f98f8b4d9/LICENSE.txt"; sha256 = "0gdcwx8df6g3k30gaaq5014rvifcf145gqjpd0p853fmyb6z3bhi"; };
  };
  # one directory per glyph set, each with its LICENSE, so the image's licence bundle names them apart
  nerdLicenceSrcs = lib.mapAttrsToList (name: l: runCommand "nerd-fonts-${name}" { } ''
    mkdir -p $out
    cp ${fetchurl l} $out/LICENSE
  '') nerdLicences;
in
stdenvNoCC.mkDerivation {
  pname = "puredarwin-system-fonts";
  version = "2026-10-09";

  dontUnpack = true;

  installPhase = ''
    runHook preInstall
    fonts="$out/System/Library/Fonts"

    # static faces, the variable font and the collection are not used by AppKit's FreeType path
    mkdir -p "$fonts/Inter"
    for face in Thin ThinItalic ExtraLight ExtraLightItalic Light LightItalic Regular Italic Medium MediumItalic \
                SemiBold SemiBoldItalic Bold BoldItalic ExtraBold ExtraBoldItalic Black BlackItalic; do
      install -m644 "${inter}/extras/otf/Inter-$face.otf" "$fonts/Inter/"
    done
    install -m644 "${inter}/LICENSE.txt" "$fonts/Inter/LICENSE.txt"

    # TeX Gyre for the PostScript families no OFL font matches: Termes for Times,
    # Pagella, Schola, Adventor, Bonum and Chorus
    mkdir -p "$fonts/TeXGyre"
    for family in termes pagella schola adventor bonum chorus; do
      install -m644 ${gyre-fonts}/share/fonts/opentype/texgyre$family-*.otf "$fonts/TeXGyre/"
    done
    install -m644 ${gustLicense} "$fonts/TeXGyre/GUST-FONT-LICENSE.txt"
    install -m644 ${lppl} "$fonts/TeXGyre/LPPL.txt"

    # metric-compatible with Arial, Times New Roman and Courier New
    mkdir -p "$fonts/Liberation"
    install -m644 ${liberation_ttf}/share/fonts/truetype/Liberation{Sans,Serif,Mono}-*.ttf "$fonts/Liberation/"
    install -m644 ${liberation_ttf}/share/doc/liberation-fonts-${liberation_ttf.version}/LICENSE "$fonts/Liberation/OFL.txt"

    mkdir -p "$fonts/SourceCodePro"
    install -m644 ${source-code-pro}/share/fonts/opentype/*.otf "$fonts/SourceCodePro/"
    install -m644 ${sourceCodeProLicence} "$fonts/SourceCodePro/OFL.txt"

    # a Courier with the stroke weight macOS has, the thin Courier stand-in is too light for it
    mkdir -p "$fonts/CourierPrime"
    install -m644 ${courier-prime}/share/fonts/truetype/*.ttf "$fonts/CourierPrime/"
    install -m644 ${courier-prime.src}/OFL.txt "$fonts/CourierPrime/OFL.txt"

    # outline emoji, what the color emoji family resolves to
    mkdir -p "$fonts/NotoEmoji"
    install -m644 ${noto-fonts-monochrome-emoji}/share/fonts/noto/NotoEmoji.ttf "$fonts/NotoEmoji/"
    install -m644 ${noto-fonts-monochrome-emoji.src}/ofl/notoemoji/OFL.txt "$fonts/NotoEmoji/OFL.txt"

    # Chinese, Japanese and Korean, the variable collection, for web pages and file names in those scripts
    mkdir -p "$fonts/NotoSansCJK"
    install -m644 ${noto-fonts-cjk-sans}/share/fonts/opentype/noto-cjk/NotoSansCJK-VF.otf.ttc "$fonts/NotoSansCJK/"
    install -m644 ${noto-fonts-cjk-sans.src}/LICENSE "$fonts/NotoSansCJK/OFL.txt"

    # Nerd Fonts' icons for prompts and file listings, Terminal falls back to it for private-use characters.
    # The README lists each glyph set with its upstream and licence, the attribution CC BY 4.0 asks for
    mkdir -p "$fonts/SymbolsNerdFont"
    install -m644 ${nerdFontsSymbols}/SymbolsNerdFontMono-Regular.ttf ${nerdFontsSymbols}/LICENSE \
      ${nerdFontsSymbols}/README.md "$fonts/SymbolsNerdFont/"
    runHook postInstall
  '';

  passthru.licenceSrcs = nerdLicenceSrcs;

  meta = {
    description = "PureDarwin system fonts: Inter, Liberation, TeX Gyre, Source Code Pro, Courier Prime, Noto Emoji, Noto Sans CJK and Symbols Nerd Font Mono";
    # Symbols Nerd Font Mono is MIT, its glyph sets MIT, CC BY 4.0, Apache 2.0, OFL and the Unlicense
    license = with lib.licenses; [ ofl lppl13c mit cc-by-40 asl20 unlicense ];
    platforms = lib.platforms.all;
  };
}
