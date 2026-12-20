# shared-cache.sh - the dyld shared cache over the staged system libraries
# shellcheck shell=bash

# dyld maps it from /System/Library/dyld, the dylibs it holds stay on disk too
"$PD_CACHE_BUILDER/bin/pd-cache-builder" -root "$staging" -output "$staging"
"$PD_CACHE_BUILDER/bin/dyld_shared_cache_util" -info "$staging/System/Library/dyld/dyld_shared_cache_x86_64" >/dev/null
