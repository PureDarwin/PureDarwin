{ stdenv
, lib
, fetchFromGitHub
, darwinCrossToolchain
, nativeLd
, targetTriple ? "x86_64-apple-darwin20.4"
, libSystem
, libobjc
, corefoundation
, foundation
, onyx2d
, coregraphics
, coretext
, quartzcore
, applicationservices
, coreservices
, carbon
, openglFramework
, windowserver
, freetype2
, fontconfig
, mesaHeaders
  # a static zlib for the target, for deflated asset catalog renditions
, zlib
, src
, appleSdk
  # renders the Trenta folder icons the file panels show, left out where there is no rasteriser
, librsvg ? null
}:

let
  installName = "/System/Library/Frameworks/AppKit.framework/Versions/A/AppKit";

  # the compiler line, also what the rebuild recipe swaps for its recorder
  ccLine = "cc=\"${darwinCrossToolchain}/bin/${targetTriple}-clang\"";

  # sources that are knowingly left out of the build when they do not compile, none today: any other failure fails the build
  allowedSkips = [ ];

  # CoreData_/  needs CoreData, which we don't have yet
  excludedDirs = [ "CoreData_" ];

  # Apple's LZFSE reference coder, BSD-3-Clause, for the compressed images in asset catalogs
  lzfseSrc = fetchFromGitHub {
    owner = "lzfse";
    repo = "lzfse";
    rev = "lzfse-1.0";
    sha256 = "1mfh6y6vpvxsdwmqmfbkqkwvxc0pz2dqqc72c6fk9sbsrxxaghd5";
  };
in
stdenv.mkDerivation {
  pname = "puredarwin-appkit";
  version = "0.1";

  inherit src;

  buildPhase = ''
    runHook preBuild

    export DARWIN_SDK_ROOT="${appleSdk}/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"

    # Sources #import <AppKit/X.h> for headers that live in subdirectories, so
    # stage every header flat under that one name.
    mkdir -p staged/AppKit cf-headers
    find . -name '*.h' -not -path './staged/*' -exec cp -n {} staged/AppKit/ \;
    ln -s ${corefoundation}/include cf-headers/CoreFoundation

    ${ccLine}
    cflags="
      -isysroot $DARWIN_SDK_ROOT
      -mmacosx-version-min=26.5
      -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0
      -fno-stack-protector
      -fobjc-exceptions -fblocks -fno-objc-arc
      -Wno-deprecated-objc-isa-usage -Wno-objc-root-class
      -Wno-nullability-completeness -Wno-int-conversion
      -I$PWD/staged
      -I$PWD/cf-headers
      -I${libSystem}/usr/include
      -I${libobjc}/usr/include
      -I${corefoundation}/include
      -I${foundation}/usr/include
      -I${onyx2d}/usr/include
      -I${coregraphics}/usr/include
      -I${coretext}/usr/include
      -I${quartzcore}/usr/include
      -I${applicationservices}/usr/include
      -I${coreservices}/usr/include
      -I${windowserver}/usr/include
      -I${freetype2}/include/freetype2
      -I${fontconfig}/include
      -I${fontconfig}/include/fontconfig
      -I${mesaHeaders}/usr/include
      -I${lzfseSrc}/src
      -I${zlib}/include
      -F${openglFramework}/System/Library/Frameworks
    "

    objects=""
    failed=""
    # a source that does not compile fails the build unless it is in allowedSkips, each job leaves its log and an ok mark beside its object
    compile_one() {
      local opt=
      # the solver takes more than twice as long unoptimised
      [ "$1" = NSLayoutSolver.m ] && opt=-O2
      if $cc $cflags $opt -c "$1" -o "$2" 2> "$2.log"; then
        touch "$2.ok"
      fi
    }
    source ${../../lib/pcc.sh}
    sources=""
    mkdir -p objs
    for source in $(find . -name '*.m' | sed 's|^\./||' | sort); do
      skip=
      for dir in ${lib.concatStringsSep " " excludedDirs}; do
        case "$source" in "$dir"/*) skip=1 ;; esac
      done
      [ -n "$skip" ] && continue

      object="objs/$(echo "$source" | tr '/' '_')"
      object="''${object%.m}.o"
      pcc compile_one "$source" "$object"
      sources="$sources $source"
    done
    # the LZFSE coder is linked in whole, its symbols kept out of AppKit's exports below
    for f in ${lzfseSrc}/src/lzfse_*.c ${lzfseSrc}/src/lzvn_*.c; do
      [ "$(basename $f)" = lzfse_main.c ] && continue
      $cc $cflags -Wno-unused-variable -c "$f" -o objs/lzfse-$(basename "$f" .c).o
    done
    pcc_wait
    for source in $sources; do
      object="objs/$(echo "$source" | tr '/' '_')"
      object="''${object%.m}.o"
      if [ -e "$object.ok" ]; then
        objects="$objects $object"
      else
        case " ${lib.concatStringsSep " " allowedSkips} " in
          *" $source "*) echo "  SKIP $source (allowed)" ;;
          *)
            echo "  FAILED $source"
            sed 's/^/      /' "$object.log" | grep -m4 "error:" || true
            failed="$failed $source"
            ;;
        esac
      fi
    done

    echo "AppKit: $(echo $objects | wc -w) objects, $(echo $failed | wc -w) failed"
    if [ -n "$failed" ]; then
      echo "AppKit: sources that do not compile:$failed" >&2
      exit 1
    fi

    # NSLayoutConstraint lives in Foundation, apps built for macOS bind it from AppKit too
    printf '%s\n' '_OBJC_CLASS_$_NSLayoutConstraint' '_OBJC_METACLASS_$_NSLayoutConstraint' > reexported.txt

    $cc \
      -isysroot "$DARWIN_SDK_ROOT" -dynamiclib \
      -fuse-ld=${nativeLd}/bin/ld -nostdlib \
      -Wl,-reexported_symbols_list,reexported.txt \
      -L${libSystem}/usr/lib \
      -L${libobjc}/usr/lib \
      -L${corefoundation}/usr/lib \
      -L${foundation}/usr/lib \
      -L${onyx2d}/usr/lib \
      -L${coregraphics}/usr/lib \
      -L${coretext}/usr/lib \
      -L${quartzcore}/usr/lib \
      -L${windowserver}/usr/lib \
      -L${freetype2}/lib \
      -L${fontconfig}/lib \
      -F${openglFramework}/System/Library/Frameworks \
      -F${coreservices}/System/Library/Frameworks \
      -F${carbon}/System/Library/Frameworks/Carbon.framework/Frameworks \
      -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${libSystem}/usr/lib/system/libdyld.dylib \
      -Wl,-dylib_file,/usr/lib/libGL.1.dylib:${mesaHeaders}/usr/lib/libGL.1.tbd \
      -Wl,-dylib_file,/usr/lib/libGLU.1.dylib:${mesaHeaders}/usr/lib/libGLU.1.tbd \
      -Wl,-platform_version,macos,26.5,26.5 \
      -Wl,-install_name,${installName} \
      -compatibility_version 45 -current_version 45 \
      $objects objs/lzfse-*.o \
      -Wl,-unexported_symbol,'_lzfse_*' -Wl,-unexported_symbol,'_lzvn_*' \
      -L${zlib}/lib -Wl,-hidden-lz \
      -framework OpenGL \
      -framework CoreServices \
      -framework HIToolbox \
      -lWindowServer -lQuartzCore -lCoreText -lCoreGraphics -lOnyx2D \
      -lFoundation -lCoreFoundation -lobjc -lSystem \
      -lfreetype -lfontconfig \
      -o AppKit

    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall

    frameworkDir="$out/System/Library/Frameworks/AppKit.framework"
    mkdir -p "$frameworkDir/Versions/A/Headers" "$frameworkDir/Versions/A/Resources"
    cp AppKit "$frameworkDir/Versions/A/AppKit"
    cp staged/AppKit/*.h "$frameworkDir/Versions/A/Headers/"
    cp Info.plist "$frameworkDir/Versions/A/Resources/" || true

    # The control artwork AppKit draws with is found through
    # -[NSBundle pathForImageResource:] against the framework bundle, so it has
    # to be installed alongside the binary or every +imageNamed: returns nil.
    find "$src" -name '*.tiff' -exec cp {} "$frameworkDir/Versions/A/Resources/" \; 2>/dev/null || true

    # the key bindings the text system turns keys into commands with, Esc, arrows and the rest
    # (+[NSKeyboardBindingManager defaultKeyBindingManager] finds them through the same bundle)
    cp "$src/NSKeyboardBinding/StandardKeyBindings.keyBindings" "$frameworkDir/Versions/A/Resources/"

    ${if librsvg != null then ''
    # the folder icons NSWorkspace answers with, Trenta artwork rasterised once here
    for icon in folder user-home user-desktop folder-documents folder-download; do
      ${librsvg}/bin/rsvg-convert -w 64 -h 64 ${../../../src/Userspace/Argon/Finder/Resources}/$icon.svg \
        -o "$frameworkDir/Versions/A/Resources/Trenta-$icon.png"
    done
    # the generic application icon and the caution badge NSAlert draws over it
    for icon in missing-app-icon splat-warning; do
      ${librsvg}/bin/rsvg-convert -w 128 -h 128 ${../../../src/Frameworks/AppKit/Trenta}/$icon.svg \
        -o "$frameworkDir/Versions/A/Resources/Trenta-$icon.png"
    done
    cp ${../../../src/Frameworks/AppKit/Trenta/TRENTA-LICENSE} "$frameworkDir/Versions/A/Resources/TRENTA-LICENSE"
    '' else ""}
    # the string tables, so menus and panels follow AppleLanguages
    for l in "$src"/*.lproj; do
      install -Dm644 -t "$frameworkDir/Versions/A/Resources/$(basename "$l")" "$l/Localizable.strings"
    done

    ln -s A "$frameworkDir/Versions/Current"
    ln -s Versions/Current/AppKit "$frameworkDir/AppKit"
    ln -s Versions/Current/Headers "$frameworkDir/Headers"
    # NSBundle finds a framework's resources through this link, as on macOS
    ln -s Versions/Current/Resources "$frameworkDir/Resources"

    # NSInterfaceTheme reads /System/Library/Themes/Default.plist when it is
    # present; with no theme file every control draws itself as before.
    if [ -d "$src/Themes" ]; then
      mkdir -p "$out/System/Library/Themes"
      cp "$src"/Themes/*.plist "$out/System/Library/Themes/"
    fi

    mkdir -p "$out/usr/lib" "$out/usr/include"
    ln -s ../../System/Library/Frameworks/AppKit.framework/Versions/A/AppKit \
      "$out/usr/lib/libAppKit.dylib"
    ln -s ../../System/Library/Frameworks/AppKit.framework/Versions/A/Headers \
      "$out/usr/include/AppKit"

    runHook postInstall
  '';

  dontFixup = true;
  dontStrip = true;

  passthru = { inherit ccLine; };

  meta = with lib; {
    description = "Cocotron/ravynOS AppKit for PureDarwin";
    platforms = platforms.unix;
  };
}
