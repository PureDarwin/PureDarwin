# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ runCommand
, lib
, linuxPkgs
, closureInfo
, glibc
, pdnvvk
, vulkan-tools
, virglrenderer
, vulkan-loader
, libx11
, libxext
, libxcb
, libxau
, libxdmcp
}:

# the Linux side of the NVIDIA image: a glibc where NVIDIA's programs look for it, the Vulkan programs with
# their Nix closure at its store paths, and commands that run each under elftrans
let
  nv = "/usr/lib/x86_64-linux-gnu/nvidia";
  # NVIDIA's GLX driver dlopens the X client libraries by soname
  x = map lib.getLib [ libx11 libxext libxcb libxau libxdmcp ];
  xlibs = lib.concatMapStringsSep ":" (p: "${p}/lib") x;
  # the packages that closure is made of, by name
  listed = linuxPkgs.callPackage ./nvidia-linux-root-closure.nix { inherit pdnvvk virglrenderer vulkan-loader vulkan-tools; };
  closure = closureInfo { rootPaths = [ glibc pdnvvk vulkan-tools virglrenderer vulkan-loader ] ++ x; };
  vkenv = "LD_LIBRARY_PATH=${nv}:${xlibs} VK_DRIVER_FILES=/usr/share/vulkan/icd.d/nvidia_icd.json";
  wrap = name: env: prog: ''
    cat > $out/usr/local/bin/${name} <<EOF
    #!/bin/sh
    ${env} exec /usr/bin/elftrans ${prog} "\$@"
    EOF
    chmod 755 $out/usr/local/bin/${name}
  '';
in
runCommand "puredarwin-nvidia-linux-root" {
  # PureDarwin's wrappers and plist, and the programs and libraries copied in, each under its own licence
  meta.license = [ lib.licenses.mpl20 lib.licenses.bsd2 ];
  passthru.licenceComponents = lib.unique (map (l: l.pkg) listed);
} ''
  # every store path copied in belongs to a listed package
  for p in $(cat ${closure}/store-paths); do
    n=''${p#/nix/store/*-}
    case " ${lib.concatMapStringsSep " " (l: l.name) listed} " in
      *" $n "*) ;;
      *) ok=; for l in ${lib.concatMapStringsSep " " (l: l.name) listed}; do
           case "$n" in "$l"-bin|"$l"-dev|"$l"-lib|"$l"-libgcc|"$l"-out) ok=1 ;; esac
         done
         [ -n "$ok" ] || { echo "nvidia-linux-root: $n is in the closure but not in nvidia-linux-root-closure.nix" >&2; exit 1; } ;;
    esac
  done
  mkdir -p $out/nix/store $out/lib64 $out/lib/x86_64-linux-gnu $out/usr/local/bin
  for p in $(cat ${closure}/store-paths); do
    cp -a $p $out/nix/store/
  done
  install -m755 ${glibc}/lib/ld-linux-x86-64.so.2 $out/lib64/ld-linux-x86-64.so.2
  for f in libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1; do
    install -m755 ${glibc}/lib/$f $out/lib/x86_64-linux-gnu/$f
  done

  ${wrap "nvidia-smi" "LD_LIBRARY_PATH=/lib/x86_64-linux-gnu:${nv}" "${nv}/nvidia-smi"}
  ${wrap "vulkaninfo" vkenv "${vulkan-tools}/bin/vulkaninfo"}
  ${wrap "pdvkhead" vkenv "${pdnvvk}/bin/pdvkhead"}
  # pdvktri itself is the darwin triangle the venus image runs
  ${wrap "pdvktri-linux" vkenv "${pdnvvk}/bin/pdvktri"}
  ${wrap "pdvkfill" vkenv "${pdnvvk}/bin/pdvkfill"}
  # the CUDA driver API on NVIDIA's libcuda: needs PDNVUVM's /dev/nvidia-uvm
  ${wrap "pdcuda" "LD_LIBRARY_PATH=/lib/x86_64-linux-gnu:${nv}" "${pdnvvk}/bin/pdcuda"}
  # NVDEC hardware video decode check and daemon over /var/run/pdvideod.sock
  ${wrap "pdnvdec" "LD_LIBRARY_PATH=/lib/x86_64-linux-gnu:${nv}" "${pdnvvk}/bin/pdnvdec"}
  # direct nvidia egl/gl compositor daemon over /var/run/pdnvgl.sock
  ${wrap "pdnvgl" "LD_LIBRARY_PATH=/lib/x86_64-linux-gnu:${nv}" "${pdnvvk}/bin/pdnvgl"}
  # the vtest server PD's venus driver reaches with VN_DEBUG=vtest: vulkan for darwin programs on NVIDIA's driver
  ${wrap "virgl_test_server" "${vkenv} LD_LIBRARY_PATH=${vulkan-loader}/lib:${nv}:${xlibs}" "${virglrenderer}/bin/virgl_test_server"}

  # launchd starts the vtest server at boot and restarts it if it dies, so the desktop finds Venus without a
  # manual start
  mkdir -p $out/System/Library/LaunchDaemons
  cat > $out/System/Library/LaunchDaemons/org.puredarwin.venus-vtest.plist <<EOF
  <?xml version="1.0" encoding="UTF-8"?>
  <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
  <plist version="1.0">
  <dict>
  	<key>Label</key>
  	<string>org.puredarwin.venus-vtest</string>
  	<key>ProgramArguments</key>
  	<array>
  		<string>/usr/local/bin/virgl_test_server</string>
  		<string>--venus</string>
  		<string>--no-virgl</string>
  	</array>
  	<key>RunAtLoad</key>
  	<true/>
  	<key>KeepAlive</key>
  	<true/>
  	<key>ThrottleInterval</key>
  	<integer>5</integer>
  	<key>StandardErrorPath</key>
  	<string>/var/log/venus-vtest.log</string>
  	<key>StandardOutPath</key>
  	<string>/var/log/venus-vtest.log</string>
  </dict>
  </plist>
  EOF

  cat > $out/System/Library/LaunchDaemons/org.puredarwin.pdnvgl.plist <<EOF
  <?xml version="1.0" encoding="UTF-8"?>
  <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
  <plist version="1.0">
  <dict>
  	<key>Label</key>
  	<string>org.puredarwin.pdnvgl</string>
  	<key>ProgramArguments</key>
  	<array>
  		<string>/usr/local/bin/pdnvgl</string>
  		<string>--daemon</string>
  	</array>
  	<key>RunAtLoad</key>
  	<true/>
  	<key>KeepAlive</key>
  	<true/>
  	<key>ThrottleInterval</key>
  	<integer>5</integer>
  	<key>StandardErrorPath</key>
  	<string>/var/log/pdnvgl.log</string>
  	<key>StandardOutPath</key>
  	<string>/var/log/pdnvgl.log</string>
  </dict>
  </plist>
  EOF

  cat > $out/System/Library/LaunchDaemons/org.puredarwin.nvdec.plist <<EOF
  <?xml version="1.0" encoding="UTF-8"?>
  <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
  <plist version="1.0">
  <dict>
  	<key>Label</key>
  	<string>org.puredarwin.nvdec</string>
  	<key>ProgramArguments</key>
  	<array>
  		<string>/usr/local/bin/pdnvdec</string>
  		<string>--daemon</string>
  	</array>
  	<key>RunAtLoad</key>
  	<true/>
  	<key>KeepAlive</key>
  	<true/>
  	<key>ThrottleInterval</key>
  	<integer>5</integer>
  	<key>StandardErrorPath</key>
  	<string>/var/log/nvdec.log</string>
  	<key>StandardOutPath</key>
  	<string>/var/log/nvdec.log</string>
  </dict>
  </plist>
  EOF
''
