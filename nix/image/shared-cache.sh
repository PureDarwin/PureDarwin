# shared-cache.sh - the dyld shared cache over a root's system libraries
# shellcheck shell=bash

# build_shared_cache ROOT OUT: the cache for the dylibs under ROOT, written to OUT/System/Library/dyld, where dyld
# maps it from. The dylibs it holds stay on disk too
build_shared_cache() {
  "$PD_CACHE_BUILDER/bin/pd-cache-builder" -root "$1" -output "$2"
  "$PD_CACHE_BUILDER/bin/dyld_shared_cache_util" -info "$2/System/Library/dyld/dyld_shared_cache_x86_64" >/dev/null
}
