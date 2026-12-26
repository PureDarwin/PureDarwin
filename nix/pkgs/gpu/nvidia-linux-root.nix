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

# The Linux side of the NVIDIA image. Keep the ELF files in the image's registered store so their
# interpreters, RUNPATHs and compiled-in helper paths work. The wrappers use the system's symlinks:
# strip-store-paths.pl rewrites regular files in the system tree and leaves symlink targets intact.
let
  nv = "/usr/lib/x86_64-linux-gnu/nvidia";
  linuxBin = "/usr/local/libexec/nvidia-linux";
  linuxLib = "/usr/local/lib/nvidia-linux";
  # NVIDIA's GLX driver dlopens the X client libraries by soname
  libraries = {
    drm = linuxPkgs.libdrm;
    vulkan = vulkan-loader;
    x11 = libx11;
    xext = libxext;
    xcb = libxcb;
    xau = libxau;
    xdmcp = libxdmcp;
  };
  programs = {
    pdcuda = "${pdnvvk}/bin/pdcuda";
    pdnvdec = "${pdnvvk}/bin/pdnvdec";
    pdnvgl = "${pdnvvk}/bin/pdnvgl";
    pdvkfill = "${pdnvvk}/bin/pdvkfill";
    pdvkhead = "${pdnvvk}/bin/pdvkhead";
    pdvktri = "${pdnvvk}/bin/pdvktri";
    virgl_test_server = "${virglrenderer}/bin/virgl_test_server";
    vulkaninfo = "${vulkan-tools}/bin/vulkaninfo";
  };
  # the packages that closure is made of, by name
  listed = linuxPkgs.callPackage ./nvidia-linux-root-closure.nix { inherit pdnvvk virglrenderer vulkan-loader vulkan-tools; };
  closure = closureInfo { rootPaths = [ glibc pdnvvk vulkan-tools virglrenderer ] ++ map lib.getLib (lib.attrValues libraries); };
  libraryPath = lib.concatMapStringsSep ":" (name: "${linuxLib}/${name}") (lib.attrNames libraries);
  linuxEnv = "LD_LIBRARY_PATH=/lib/x86_64-linux-gnu:${nv}:${libraryPath}";
  vkenv = "VK_DRIVER_FILES=/usr/share/vulkan/icd.d/nvidia_icd.json ${linuxEnv}";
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
  # every package brought in through these symlinks belongs to a listed licence component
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
  mkdir -p "$out${linuxBin}" "$out${linuxLib}" "$out/lib64" "$out/lib/x86_64-linux-gnu" "$out/usr/local/bin"
  ${lib.concatLines (lib.mapAttrsToList (name: prog: ''
    ln -s "${prog}" "$out${linuxBin}/${name}"
  '') programs)}
  ${lib.concatLines (lib.mapAttrsToList (name: pkg: ''
    ln -s "${lib.getLib pkg}/lib" "$out${linuxLib}/${name}"
  '') libraries)}
  ln -s ${glibc}/lib/ld-linux-x86-64.so.2 "$out/lib64/ld-linux-x86-64.so.2"
  for f in libc.so.6 libm.so.6 libdl.so.2 libpthread.so.0 librt.so.1; do
    ln -s "${glibc}/lib/$f" "$out/lib/x86_64-linux-gnu/$f"
  done

  ${wrap "nvidia-smi" linuxEnv "${nv}/nvidia-smi"}
  # leave vulkaninfo on PATH for the Mach-O build and its Venus ICD
  ${wrap "vulkaninfo-linux" vkenv "${linuxBin}/vulkaninfo"}
  ${wrap "pdvkhead" vkenv "${linuxBin}/pdvkhead"}
  # pdvktri itself is the darwin triangle the venus image runs
  ${wrap "pdvktri-linux" vkenv "${linuxBin}/pdvktri"}
  ${wrap "pdvkfill" vkenv "${linuxBin}/pdvkfill"}
  # the CUDA driver API on NVIDIA's libcuda: needs PDNVUVM's /dev/nvidia-uvm
  ${wrap "pdcuda" linuxEnv "${linuxBin}/pdcuda"}
  # NVDEC hardware video decode check and daemon over /var/run/pdvideod.sock
  ${wrap "pdnvdec" linuxEnv "${linuxBin}/pdnvdec"}
  # direct nvidia egl/gl compositor daemon over /var/run/pdnvgl.sock
  ${wrap "pdnvgl" vkenv "${linuxBin}/pdnvgl"}
  # The first client opens Vulkan. Wait for PDNVLoader before publishing the socket.
  cat > $out/usr/local/bin/virgl_test_server <<EOF
  #!/bin/sh
  while [ ! -c /dev/nvidiactl ] || [ ! -c /dev/nvidia0 ]; do
      sleep 1
  done
  umask 111
  # NVIDIA's Linux ICD can advertise dma-buf export even though PDNVLoader does
  # not provide its export ioctl. vtest can map a shared file imported by Vulkan.
  ${vkenv} VKR_DEBUG=shm exec /usr/bin/elftrans ${linuxBin}/virgl_test_server "\$@"
  EOF
  chmod 755 $out/usr/local/bin/virgl_test_server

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
      <string>--socket-path</string>
      <string>/tmp/.virgl_test</string>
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
