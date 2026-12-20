# caches.sh - the GSettings schemas compiled and the gdk-pixbuf loader cache
# shellcheck shell=bash

schemaDir="$staging/share/glib-2.0/schemas"
mkdir -p "$schemaDir"
find "$staging/share/gsettings-schemas" -name '*.gschema.xml' -exec cp -t "$schemaDir" {} + 2>/dev/null || true
if [ -n "$(ls -A "$schemaDir" 2>/dev/null)" ]; then
  "$PD_GLIB_DEV/bin/glib-compile-schemas" "$schemaDir"
  echo "Compiled $(ls "$schemaDir"/*.gschema.xml 2>/dev/null | wc -l) GSettings schemas"
else
  echo "warning: no GSettings schemas found to compile" >&2
fi

loaderDir="$staging/lib/gdk-pixbuf-2.0/2.10.0/loaders"
if [ -e "$loaderDir/libpixbufloader-svg.so" ]; then
  cat > "$staging/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache" <<'LOADERS'
# GdkPixbuf Image Loader Modules file
# Automatically generated file, do not edit
#
"/lib/gdk-pixbuf-2.0/2.10.0/loaders/libpixbufloader-svg.so"
"svg" 6 "gdk-pixbuf" "Scalable Vector Graphics" "LGPL"
"image/svg+xml" "image/svg" "image/svg-xml" "image/vnd.adobe.svg+xml" "text/xml-svg" "image/svg+xml-compressed" ""
"svg" "svgz" "svg.gz" ""
" <svg" "*    " 100
" <!DOCTYPE svg" "*             " 100

LOADERS
  echo "Wrote gdk-pixbuf loaders.cache with the librsvg SVG loader"
else
  echo "warning: SVG pixbuf loader not staged; symbolic icons will not render" >&2
fi
