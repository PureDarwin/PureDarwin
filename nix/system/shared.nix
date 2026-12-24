# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# shared.nix - what every system shares: the source filters, the source trees and the kext source slices.
# It is imported once by flake.nix, nothing here depends on the system, so nothing is evaluated per system
{ lib, corecrypto-src }:
let
  # source filter predicates run once per file of the repository, so they compare strings with primops:
  # lib.hasPrefix, lib.hasSuffix and lib.removePrefix go through warnIf and currying on every call
  startsWith = pre: s: builtins.substring 0 (builtins.stringLength pre) s == pre;
  endsWith = suf: s:
    let n = builtins.stringLength s; m = builtins.stringLength suf; in
    n >= m && builtins.substring (n - m) m s == suf;
  dropPrefix = pre: s:
    if startsWith pre s then builtins.substring (builtins.stringLength pre) (builtins.stringLength s) s else s;
  rootPrefix = "${toString ../..}/";
  # a path: input inside this repository is a subpath of the whole flake source, so any edit anywhere would
  # change its hash and rebuild everything built on it; a copy of the tree alone is hashed by its own files
  corecryptoSrc = builtins.path { path = corecrypto-src; name = "corecrypto-src"; };

  # everything below up to mkSystem is the same for every system, so it is evaluated once, not once per system
  # a path is kept when it is one of the prefixes or under one, found by walking its parents with dirOf through
  # an attrset, or when it is a directory above a prefix, so the cost per file is its depth, not the prefix count
  parentsOf = p: let d = dirOf p; in if d == "." then [ ] else [ d ] ++ parentsOf d;
  setOf = names: builtins.listToAttrs (map (name: { inherit name; value = true; }) names);
  sourceWithExtraFilter = name: prefixes: extraFilter:
    let
      prefixSet = setOf prefixes;
      aboveSet = setOf (builtins.concatMap parentsOf prefixes);
      underPrefix = r: prefixSet ? ${r} || (let d = dirOf r; in d != "." && underPrefix d);
    in
    lib.cleanSourceWith {
      src = ../..;
      filter = path: type:
        let
          rel = dropPrefix rootPrefix (toString path);
        in
          extraFilter rel type
          && (rel == "CMakeLists.txt"
          || rel == "src/CMakeLists.txt"
          || rel == "cmake"
          || startsWith "cmake/" rel
          || underPrefix rel
          || (type == "directory" && aboveSet ? ${rel}));
    };
  sourceWith = name: prefixes:
    sourceWithExtraFilter name prefixes (rel: type: true);
  # The top-level CMakeLists.txt globs *.h out of the CoreFoundation and
  # Foundation trees for a header search path, and nothing built from
  # libSystemSource compiles their sources. Dropping the implementation
  # files keeps a .m edit in either framework from invalidating
  # libSystem - and so from rebuilding LLVM, which depends on it.
  frameworkHeadersOnly = rel: type:
    !(type == "regular"
      && (startsWith "src/Frameworks/CoreFoundation/" rel
          || startsWith "src/Frameworks/Foundation/" rel)
      && !(endsWith ".h" rel));
  libSystemSourcePaths = [
    "src/Kernel/xnu/EXTERNAL_HEADERS"
    "src/Kernel/xnu/osfmk"
    "src/Kernel/xnu/libkern/libkern"
    "src/Kernel/xnu/libkern/libkern/arm"
    "src/Kernel/xnu/libkern/os"
    # os/log_private.h includes <firehose/tracepoint_private.h>
    "src/Kernel/xnu/libkern/firehose"
    "src/Kernel/xnu/bsd/arm"
    # machine/_types.h and friends pick bsd/riscv on a riscv64 build
    "src/Kernel/xnu/bsd/riscv"
    "src/Kernel/xnu/bsd/i386"
    "src/Kernel/xnu/bsd/bsm"
    "src/Kernel/xnu/bsd/machine"
    "src/Kernel/xnu/bsd/net"
    "src/Kernel/xnu/bsd/netinet"
    "src/Kernel/xnu/bsd/netinet6"
    "src/Kernel/xnu/bsd/pthread"
    "src/Kernel/xnu/bsd/sys"
    "src/Kernel/xnu/bsd/sys_private"
    "src/Kernel/xnu/bsd/uuid"
    "src/Kernel/xnu/bsd/kern/makesyscalls.sh"
    "src/Kernel/xnu/bsd/kern/syscalls.master"
    "src/Frameworks/CoreFoundation"
    "src/Frameworks/Foundation"
    "src/Libraries"
    "src/Libraries/libSystem/libmalloc/compat-include"
    "tools/mig"
    # libobjc needs the mach-o getsection helpers compiled into libSystem.
    "tools/cctools/libmacho/getsecbyname.c"
    # end(3)
    "tools/cctools/libmacho/get_end.c"
    # NXGetArchInfo* is part of libSystem on Darwin, same libmacho source.
    "tools/cctools/libmacho/arch.c"
    # mach-o/utils.h (macOS 13) arch-name helpers, over that same table.
    "tools/cctools/libmacho/utils.c"
    # getsectbynamefromheaderwithswap needs swap_section and friends
    "tools/cctools/libmacho/swap.c"
    "tools/cctools/include/mach-o/utils.h"
    "tools/cctools/include/mach-o/arch.h"
    "tools/cctools/include/stuff/openstep_mach.h"
    "tools/cctools/include/mach/machine.h"
  ];
  # the component source trees (see nix/sources.nix), filtered once and shared by every system
  sourceTrees = import ../sources.nix {
    inherit lib sourceWith sourceWithExtraFilter frameworkHeadersOnly libSystemSourcePaths;
  };
  # the kext and drm kext source slices, the same for every system
  inherit (sourceTrees) kextsOnlyFiles;
  # the kexts nix/lib/kexts.nix gives an arch, one derivation per kext directory,
  # each from that directory, the header dirs it includes and the kext-only root project
  kextList = import ../lib/kexts.nix;
  kextsFor = arch: builtins.filter (k: builtins.elem arch k.arches) kextList;
  kextGroups = import ../lib/kext-groups.nix;
  # a kext name, or a dir under one, to its path under src/Kernel/Extensions
  kextPath = d: let top = builtins.head (lib.splitString "/" d); in
    if kextGroups ? ${top} then "${kextGroups.${top}}/${d}" else d;
  kextExt = d: ../../src/Kernel/Extensions + "/${kextPath d}";
  # each header directory's fileset once, shared by every kext that includes it
  # a family with header targets brings its CMakeLists.txt, which stops after them
  kextHeaderFiles = lib.genAttrs (lib.unique (lib.concatMap (k: k.headers or [ ]) kextList)) (d: lib.fileset.unions ([
    (lib.fileset.fileFilter (f: f.hasExt "h" || f.hasExt "hpp" || f.hasExt "inc" || f.hasExt "def") (kextExt d))
  ] ++ lib.optional (builtins.any (k: k.dir == d && (k.headerTargets or false)) kextList)
    (kextExt "${d}/CMakeLists.txt")));
  kextDirSource = arch: dir:
    let
      fs = lib.fileset;
      ext = kextExt;
      own = builtins.filter (k: k.dir == dir) (kextsFor arch);
      # kext dirs nested in this one belong to their own derivations
      nested = lib.unique (builtins.filter (d: lib.hasPrefix "${dir}/" d) (map (k: k.dir) kextList));
      depsOf = d: lib.concatMap (k: k.headers or [ ]) (builtins.filter (k: k.dir == d) kextList);
      headerDirs = map (x: x.key) (builtins.genericClosure {
        startSet = map (d: { key = d; }) (lib.concatMap (k: k.headers or [ ]) own);
        operator = x: map (d: { key = d; }) (depsOf x.key);
      });
    in
    fs.toSource {
      root = ../..;
      fileset = fs.unions ([
        kextsOnlyFiles
        ../../src/Kernel/Extensions/CMakeLists.txt
        (if nested == [ ] then ext dir else fs.difference (ext dir) (fs.unions (map ext nested)))
      ] ++ map (d: kextHeaderFiles.${d}) (lib.subtractLists [ dir ] headerDirs)
        ++ map (x: ../.. + "/${x}") (lib.unique (lib.concatMap (k: k.extra or [ ]) own)));
    };
  # the slice configures only the dirs it has, and dirs that are not its own only define headers
  kextPostPatch = dir: ''
    cat - src/Kernel/Extensions/CMakeLists.txt > CMakeLists.kext <<'EOF'
    set(_pd_kext_dir "${kextPath dir}")
    macro(add_subdirectory _pd_dir)
        set(_pd_subdir "''${_pd_dir}")
        if(NOT IS_ABSOLUTE "''${_pd_subdir}")
            set(_pd_subdir "''${CMAKE_CURRENT_SOURCE_DIR}/''${_pd_subdir}")
        endif()
        if(EXISTS "''${_pd_subdir}/CMakeLists.txt")
            file(RELATIVE_PATH _pd_rel "''${CMAKE_SOURCE_DIR}/src/Kernel/Extensions" "''${_pd_subdir}")
            set(_pd_headers_only "''${PUREDARWIN_KEXT_HEADERS_ONLY}")
            if(_pd_rel MATCHES "^[.][.]/" OR _pd_rel STREQUAL _pd_kext_dir)
                set(PUREDARWIN_KEXT_HEADERS_ONLY OFF)
            else()
                set(PUREDARWIN_KEXT_HEADERS_ONLY ON)
            endif()
            _add_subdirectory(''${ARGV})
            set(PUREDARWIN_KEXT_HEADERS_ONLY "''${_pd_headers_only}")
        endif()
    endmacro()
    # drop ordering on kexts outside the slice
    macro(add_dependencies _pd_target)
        if(NOT "''${_pd_target}" STREQUAL "kexts")
            set(_pd_deps)
            foreach(_pd_dep ''${ARGN})
                if(TARGET "''${_pd_dep}" OR NOT CMAKE_CURRENT_SOURCE_DIR MATCHES "/src/Kernel/Extensions(/|$)")
                    list(APPEND _pd_deps "''${_pd_dep}")
                endif()
            endforeach()
            if(_pd_deps)
                _add_dependencies("''${_pd_target}" ''${_pd_deps})
            endif()
        endif()
    endmacro()
    EOF
    mv CMakeLists.kext src/Kernel/Extensions/CMakeLists.txt
  '';
  # a drm kext's own slice of the tree, so edits to other kexts leave it alone
  drmKextSource = kexts: drmKextSourceWith kexts [ ];
  # extra: header-only directories, which the root project then does not add as kexts
  drmKextHeaders = dir: lib.fileset.fileFilter (f: f.hasExt "h" || f.hasExt "hpp") (../.. + "/${dir}");
  # the part every drm kext slice shares, one fileset value
  drmKextCommonFiles = lib.fileset.unions [
    kextsOnlyFiles
    ../../src/Kernel/fbsdkpi
    ../../src/Kernel/Extensions/CMakeLists.txt
    (drmKextHeaders "src/Kernel/Extensions/Platform/IOACPIFamily/include")
    (drmKextHeaders "src/Kernel/Extensions/Graphics/IOGraphicsFamily")
    (drmKextHeaders "src/Kernel/Extensions/Input/IOHIDFamily/IOHIDSystem")
    (drmKextHeaders "src/Kernel/Extensions/Platform/IOPCIFamily/include")
    # fbsdkpi links its IOKit/network shim to these
    (drmKextHeaders "src/Kernel/Extensions/Network/IONetworkingFamily")
  ];
  drmKextSourceWith = kexts: extra:
    lib.fileset.toSource {
      root = ../..;
      fileset = lib.fileset.unions ([ drmKextCommonFiles ]
        ++ map (k: ../.. + "/src/Kernel/Extensions/${kextPath k}") kexts
        ++ map (d: drmKextHeaders "src/Kernel/Extensions/${kextPath d}") extra);
    };
  # the root project adds every kext, so skip the directories this slice leaves out
  drmKextPostPatch = ''
    cat - src/Kernel/Extensions/CMakeLists.txt > CMakeLists.drm <<'EOF'
    macro(add_subdirectory _pd_dir)
        set(_pd_subdir "''${_pd_dir}")
        if(NOT IS_ABSOLUTE "''${_pd_subdir}")
            set(_pd_subdir "''${CMAKE_CURRENT_SOURCE_DIR}/''${_pd_subdir}")
        endif()
        if(EXISTS "''${_pd_subdir}/CMakeLists.txt")
            _add_subdirectory(''${ARGV})
        endif()
    endmacro()
    # kexts outside the slice are already defined or absent, so drop the absent ones
    macro(add_dependencies _pd_target)
        if(NOT "''${_pd_target}" STREQUAL "kexts")
            set(_pd_deps)
            foreach(_pd_dep ''${ARGN})
                if(TARGET "''${_pd_dep}" OR NOT _pd_dep MATCHES "[.]kext$")
                    list(APPEND _pd_deps "''${_pd_dep}")
                endif()
            endforeach()
            if(_pd_deps)
                _add_dependencies("''${_pd_target}" ''${_pd_deps})
            endif()
        endif()
    endmacro()
    EOF
    mv CMakeLists.drm src/Kernel/Extensions/CMakeLists.txt
  '';
in
{ inherit corecryptoSrc drmKextCommonFiles drmKextHeaders drmKextPostPatch drmKextSource drmKextSourceWith dropPrefix
    endsWith frameworkHeadersOnly kextDirSource kextExt kextHeaderFiles kextList kextPostPatch kextsFor kextsOnlyFiles
    libSystemSourcePaths parentsOf rootPrefix setOf sourceTrees sourceWith sourceWithExtraFilter startsWith; }
