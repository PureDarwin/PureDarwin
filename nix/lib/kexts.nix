# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# every kext a nix build produces, the KC lists and per-kext derivations come from here
# kc entries come first, in x86_64 KC link order
#   name: bundle, dir: under src/Kernel/Extensions, shared dirs share a derivation
#   target: cmake target if not the bundle name, headers: kext dirs it includes (transitive)
#   extra: other source paths from the repo root, arches: builds that produce it
#   kc: arches whose boot KC lists it, plistOnly: arches that only configure it
#   headerTargets: its CMakeLists.txt defines header targets, then stops for dependents
let
  x86 = [ "x86_64" ];
  arm = [ "arm64" ];
  x86arm = [ "x86_64" "arm64" ];
  all = [ "x86_64" "arm64" "riscv64" ];
  x86riscv = [ "x86_64" "riscv64" ];
  armriscv = [ "arm64" "riscv64" ];
  fbsdkpi = [ "src/Kernel/fbsdkpi/fbsdkpi.cmake" "src/Kernel/fbsdkpi/freebsd" "src/Kernel/fbsdkpi/haiku"
    "src/Kernel/fbsdkpi/pd" "src/Kernel/fbsdkpi/xnu" "src/Kernel/fbsdkpi/drm" "src/Kernel/fbsdkpi/pd_dri_cdev.h"
    "src/Kernel/fbsdkpi/pd_fbsd_os.h" ];
in
[
  { name = "corecrypto.kext"; dir = "corecrypto"; arches = all; kc = x86; }
  { name = "pthread.kext"; dir = "pthread"; arches = all; kc = x86; }
  { name = "amfi.kext"; dir = "amfi"; arches = all; kc = x86; }
  { name = "Sandbox.kext"; dir = "Sandbox"; extra = [ "src/Libraries/libsandbox" ]; arches = all; kc = x86; }
  { name = "IOACPIFamily.kext"; dir = "IOACPIFamily"; headerTargets = true; target = "IOACPIFamily"; arches = x86; kc = x86; }
  { name = "PDACPIPlatform.kext"; dir = "PDACPIPlatform"; target = "PDACPIPlatform";
    headers = [ "IOACPIFamily" "AppleAPIC" "PDSPIFamily" ]; arches = x86; kc = x86; }
  { name = "IOPCIFamily.kext"; dir = "IOPCIFamily"; headerTargets = true; target = "IOPCIFamily";
    headers = [ "IOACPIFamily" ]; arches = all; kc = x86; }
  { name = "AppleAPIC.kext"; dir = "AppleAPIC"; target = "AppleAPIC"; arches = x86; kc = x86; }
  # left out of the KC
  { name = "AppleI386GenericPlatform.kext"; dir = "AppleI386GenericPlatform"; target = "AppleI386GenericPlatform";
    headers = [ "AppleAPIC" ]; arches = x86; }
  { name = "AppleI386PCI.kext"; dir = "AppleI386PCI"; target = "AppleI386PCI";
    headers = [ "IOPCIFamily" ]; arches = x86; kc = x86; }
  { name = "IOStorageFamily.kext"; dir = "IOStorageFamily"; headerTargets = true; target = "IOStorageFamily"; arches = all; kc = x86; }
  { name = "IONVMEFamily.kext"; dir = "IONVMEFamily"; headers = [ "IOPCIFamily" "IOStorageFamily" ];
    arches = x86arm; kc = x86; }
  { name = "IOATAFamily.kext"; dir = "IOATAFamily"; headerTargets = true; target = "IOATAFamily";
    headers = [ "IOStorageFamily" ]; arches = x86; kc = x86; }
  { name = "AppleIntelPIIXATA.kext"; dir = "AppleIntelPIIXATA"; target = "AppleIntelPIIXATA";
    headers = [ "IOACPIFamily" "IOATAFamily" "IOPCIFamily" "IOStorageFamily" ]; arches = x86; kc = x86; }
  { name = "IOATABlockStorage.kext"; dir = "IOATABlockStorage"; headers = [ "IOStorageFamily" "IOATAFamily" ];
    arches = x86; kc = x86; }
  { name = "ext4.kext"; dir = "ext4"; arches = all; kc = x86; }
  { name = "msdosfs.kext"; dir = "msdosfs"; arches = all; kc = x86; }
  { name = "cd9660.kext"; dir = "cd9660"; arches = x86; kc = x86; }
  { name = "apfs.kext"; dir = "apfs"; extra = [ "projects/libapfsrw" ]; arches = all; kc = x86; }
  { name = "HFSEncodings.kext"; dir = "HFSEncodings"; headers = [ "hfs" ]; arches = all; kc = x86; }
  { name = "hfs.kext"; dir = "hfs"; headers = [ "corecrypto" "IOStorageFamily" ]; arches = all; kc = x86; }
  { name = "AppleFileSystemDriver.kext"; dir = "AppleFileSystemDriver"; headers = [ "IOStorageFamily" ];
    arches = all; kc = x86; }
  { name = "Ext4FileSystemDriver.kext"; dir = "Ext4FileSystemDriver"; headers = [ "IOStorageFamily" ];
    arches = all; kc = x86; }
  { name = "ApfsFileSystemDriver.kext"; dir = "ApfsFileSystemDriver"; headers = [ "IOStorageFamily" "apfs" ];
    extra = [ "projects/libapfsrw/include" ]; arches = all; kc = x86; }
  { name = "IOHIDFamily.kext"; dir = "IOHIDFamily"; arches = all; kc = x86; }
  { name = "PDI2CFamily.kext"; dir = "PDI2CFamily"; headerTargets = true; arches = x86arm; kc = x86; }
  { name = "PDDesignWareI2C.kext"; dir = "PDDesignWareI2C"; headers = [ "PDI2CFamily" ]; arches = x86; kc = x86; }
  { name = "PDI2CHID.kext"; dir = "PDI2CHID"; headers = [ "PDI2CFamily" "IOHIDFamily" ]; arches = x86arm; kc = x86; }
  { name = "PDPrecisionTouchpad.kext"; dir = "PDPrecisionTouchpad"; headers = [ "IOHIDFamily" ]; arches = x86arm; kc = x86; }
  { name = "PDSPIFamily.kext"; dir = "PDSPIFamily"; headerTargets = true; arches = x86; kc = x86; }
  { name = "PDIntelLPSSSPI.kext"; dir = "PDIntelLPSSSPI"; headers = [ "IOPCIFamily" "PDSPIFamily" ]; arches = x86; kc = x86; }
  { name = "PDAppleSPITopcase.kext"; dir = "PDAppleSPITopcase"; headers = [ "PDSPIFamily" "IOHIDFamily" ]; arches = x86; kc = x86; }
  { name = "ApplePS2Controller.kext"; dir = "ApplePS2Controller"; target = "ApplePS2Controller";
    headers = [ "IOHIDFamily" ]; arches = x86; kc = x86; }
  { name = "IOUSBFamily.kext"; dir = "IOUSBFamily"; headerTargets = true; target = "IOUSBFamily";
    headers = [ "IOStorageFamily" "IOPCIFamily" ]; arches = all; kc = x86; }
  { name = "IOUSBCompositeDriver.kext"; dir = "IOUSBFamily/IOUSBCompositeDriver"; headers = [ "IOUSBFamily" ];
    arches = all; kc = x86; }
  { name = "AppleUSBMergeNub.kext"; dir = "IOUSBFamily/AppleUSBMergeNub"; headers = [ "IOUSBFamily" ];
    arches = all; kc = x86; }
  { name = "IOUSBHIDDriver.kext"; dir = "IOUSBFamily/IOUSBHIDDriver"; headers = [ "IOUSBFamily" "IOHIDFamily" ];
    arches = all; kc = x86; }
  { name = "AppleUSBEHCI.kext"; dir = "IOUSBFamily"; arches = x86arm; kc = x86; }
  { name = "AppleUSBOHCI.kext"; dir = "IOUSBFamily"; arches = x86arm; kc = x86; }
  { name = "AppleUSBUHCI.kext"; dir = "IOUSBFamily"; arches = x86; kc = x86; }
  { name = "RavynAHCIPort.kext"; dir = "RavynAHCIPort"; headers = [ "IOPCIFamily" "IOStorageFamily" ];
    arches = x86arm; kc = x86; }
  { name = "RavynXHCIPort.kext"; dir = "RavynXHCIPort";
    headers = [ "IOUSBFamily" "IOHIDFamily" "IOPCIFamily" "IOStorageFamily" ]; arches = x86arm; kc = x86; }
  { name = "IOGraphicsFamily.kext"; dir = "IOGraphicsFamily";
    headers = [ "GMetric" "GTrace" "IOACPIFamily" "IOHIDFamily" "IONDRVSupport" "IOPCIFamily" ];
    extra = [ "src/Kernel/Extensions/Core/GMetric" "src/Kernel/Extensions/Core/GTrace" ]; arches = all; kc = x86; }
  { name = "IOGOPFramebuffer.kext"; dir = "IOGOPFramebuffer"; headers = [ "IOGraphicsFamily" "IOHIDFamily" "IOPCIFamily" ];
    arches = x86arm; kc = x86; }
  # /dev/dri for the drm kexts in the aux KC
  { name = "PDDRMDri.kext"; dir = "PDDRMDri"; headers = [ "IOGraphicsFamily" ]; extra = [ "src/Kernel/fbsdkpi/pd_dri_cdev.h" "src/Kernel/fbsdkpi/pd_fbsd_os.h" ];
    arches = x86; kc = x86; }
  { name = "IONetworkingFamily.kext"; dir = "IONetworkingFamily"; arches = all; kc = x86; }
  { name = "IOVirtIOFamily.kext"; dir = "IOVirtIOFamily"; headers = [ "IOPCIFamily" ]; arches = all; kc = x86; }
  { name = "IOVirtIOGPU.kext"; dir = "IOVirtIOGPU"; headers = [ "IOGraphicsFamily" "IOHIDFamily" "IOPCIFamily" "IOVirtIOFamily" ];
    extra = [ "src/Libraries/PDSurface/include" ]; arches = all; kc = x86; }
  { name = "IOVirtIONet.kext"; dir = "IOVirtIONet"; headers = [ "IONetworkingFamily" "IOPCIFamily" "IOVirtIOFamily" ];
    arches = all; kc = x86; }
  { name = "IOVirtIOBlock.kext"; dir = "IOVirtIOBlock"; headers = [ "IOPCIFamily" "IOStorageFamily" "IOVirtIOFamily" ];
    arches = all; kc = x86; }
  { name = "IOVirtIOInput.kext"; dir = "IOVirtIOInput"; headers = [ "IOHIDFamily" "IOPCIFamily" "IOVirtIOFamily" ];
    arches = x86arm; kc = x86; }
  { name = "PDHyperV.kext"; dir = "PDHyperV"; headers = [ "IONetworkingFamily" "IOStorageFamily" ]; arches = x86; kc = x86; }
  { name = "PDE1000.kext"; dir = "PDE1000"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; arches = x86arm; kc = x86; }
  { name = "PDFreeBSDKPI.kext"; dir = "PDFreeBSDKPI"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86arm; kc = x86; }
  { name = "PDFreeBSDKPIUSB.kext"; dir = "PDFreeBSDKPIUSB"; headers = [ "IONetworkingFamily" "IOPCIFamily" "IOUSBFamily" ];
    extra = fbsdkpi; arches = x86; kc = x86; }
  { name = "PDDRM.kext"; dir = "PDDRM"; headers = [ "IONetworkingFamily" "IOPCIFamily" "IOGraphicsFamily" "PDDRMDri" ];
    extra = fbsdkpi; arches = x86; }
  { name = "PDLinuxKPI.kext"; dir = "PDLinuxKPI"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86; kc = x86; }
  { name = "PDFBSDem.kext"; dir = "PDFBSDem"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86arm; kc = x86; }
  { name = "PDFBSDigc.kext"; dir = "PDFBSDigc"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86arm; kc = x86; }
  # freebsd ix for the intel 10g nics, loaded from the gpu images' aux KC like rtwn
  # freebsd aq for the aquantia and marvell aqtion 10g nics, loaded from the gpu images' aux KC like ix
  { name = "PDFBSDaq.kext"; dir = "PDFBSDaq"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86; kc = [ ]; }
  { name = "PDFBSDix.kext"; dir = "PDFBSDix"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86; kc = [ ]; }
  { name = "PDFBSDrge.kext"; dir = "PDFBSDrge"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86arm; kc = x86; }
  { name = "PDFBSDre.kext"; dir = "PDFBSDre"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86arm; kc = x86; }
  { name = "IO80211Family.kext"; dir = "IO80211Family"; headerTargets = true; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; arches = x86arm; kc = x86; }
  # links against IO80211Family, so it must come after it
  { name = "PDFBSDrtw89.kext"; dir = "PDFBSDrtw89"; headers = [ "IO80211Family" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86; kc = x86; }
  { name = "PDFBSDrtw88.kext"; dir = "PDFBSDrtw88"; headers = [ "IO80211Family" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86; kc = [ ]; }
  { name = "PDFBSDiwlwifi.kext"; dir = "PDFBSDiwlwifi"; headers = [ "IO80211Family" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86; kc = [ ]; }
  # loaded from the gpu images' aux KC, with net80211 and linuxkpi it would push the boot KC past the loader's limit
  { name = "PDFBSDrtwn.kext"; dir = "PDFBSDrtwn"; headers = [ "IO80211Family" "IOPCIFamily" "IOUSBFamily" ]; extra = fbsdkpi;
    arches = x86; kc = [ ]; }
  # freebsd iwn for the intel 1000 to 6000 series iwlwifi only drives with dvm, aux KC like rtwn
  { name = "PDFBSDiwn.kext"; dir = "PDFBSDiwn"; headers = [ "IO80211Family" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = x86; kc = [ ]; }
  # freebsd run for the ralink usb dongles, aux KC like rtwn
  { name = "PDFBSDrun.kext"; dir = "PDFBSDrun"; headers = [ "IO80211Family" "IOPCIFamily" "IOUSBFamily" ]; extra = fbsdkpi;
    arches = x86; kc = [ ]; }
  { name = "PDQwx.kext"; dir = "PDQwx"; headers = [ "IO80211Family" "IOPCIFamily" ]; arches = x86arm; kc = x86; }
  { name = "PDBwfm.kext"; dir = "PDBwfm"; headers = [ "IO80211Family" "IOPCIFamily" ]; arches = x86; kc = x86; }
  { name = "PDUSBNCM.kext"; dir = "PDUSBNCM"; headers = [ "IONetworkingFamily" "IOUSBFamily" ]; arches = x86arm; kc = x86; }
  # in no boot KC: the desktop images' aux KC carries it, loaded when the adapter is plugged in
  { name = "PDMS9133.kext"; dir = "PDMS9133"; headers = [ "IOGraphicsFamily" "IOHIDFamily" "IOUSBFamily" ]; arches = x86arm; }
  { name = "PDUSBBluetooth.kext"; dir = "PDUSBBluetooth"; headers = [ "IOUSBFamily" ]; arches = x86; kc = x86; }
  { name = "PDControlVault.kext"; dir = "PDControlVault"; headers = [ "IOUSBFamily" ]; arches = x86; kc = x86; }
  { name = "IOAudioFamily.kext"; dir = "IOAudioFamily"; arches = x86; kc = x86; }
  { name = "RavynHDAudio.kext"; dir = "RavynHDAudio"; headers = [ "IOAudioFamily" "IOPCIFamily" ]; arches = x86arm; kc = x86; }
  { name = "PDUSBAudio.kext"; dir = "PDUSBAudio"; headers = [ "IOAudioFamily" "IOUSBFamily" ]; arches = x86; kc = x86; }
  { name = "PDUSBVideo.kext"; dir = "PDUSBVideo"; headers = [ "IOUSBFamily" ]; arches = x86; kc = x86; }

  # built but left out of the boot KC
  { name = "ApplePIODMA.kext"; dir = "IOPCIFamily/ApplePIODMA"; target = "ApplePIODMA"; headers = [ "IOPCIFamily" ];
    arches = x86; }
  { name = "IOCDStorageFamily.kext"; dir = "IOCDStorageFamily"; headers = [ "IOStorageFamily" ]; arches = all; }
  { name = "IODVDStorageFamily.kext"; dir = "IODVDStorageFamily"; headers = [ "IOCDStorageFamily" "IOStorageFamily" ];
    arches = all; }
  { name = "IOBDStorageFamily.kext"; dir = "IOBDStorageFamily";
    headers = [ "IOCDStorageFamily" "IODVDStorageFamily" "IOStorageFamily" ]; arches = all; }
  { name = "PDAuxHello.kext"; dir = "PDAuxHello"; arches = x86; }
  { name = "PDWatchdog.kext"; dir = "PDWatchdog"; arches = all; }
  { name = "PDNVLoader.kext"; dir = "PDNVLoader"; headers = [ "IOPCIFamily" ]; arches = x86; }
  { name = "PDDiskImages2.kext"; dir = "PDDiskImages2"; headers = [ "IOStorageFamily" ]; arches = x86arm; }
  { name = "PDLifs.kext"; dir = "PDLifs"; arches = x86arm; }
  { name = "PDSerialHID.kext"; dir = "PDSerialHID"; headers = [ "IOHIDFamily" ]; arches = x86arm; }
  { name = "PDKeyStore.kext"; dir = "PDKeyStore"; arches = x86arm; }
  { name = "PDEventFD.kext"; dir = "PDEventFD"; arches = x86arm; kc = x86; }
  { name = "PDIOSurface.kext"; dir = "PDIOSurface"; headers = [ "IOGraphicsFamily" "PDSun60iDisplay" ];
    arches = all; plistOnly = x86; }
  { name = "PDVirtualFramebuffer.kext"; dir = "PDVirtualFramebuffer"; headers = [ "IOGraphicsFamily" "IOHIDFamily" ];
    arches = x86arm; plistOnly = x86; }

  # arm64 and riscv64 only
  { name = "PDArmPlatformExpert.kext"; dir = "PDArmPlatformExpert"; target = "PDArmPlatformExpert"; arches = arm; }
  { name = "PDArmPCI.kext"; dir = "PDArmPCI"; target = "PDArmPCI"; headers = [ "IOPCIFamily" ]; arches = arm; }
  { name = "PDEcamPCI.kext"; dir = "PDEcamPCI"; target = "PDEcamPCI"; headers = [ "IOPCIFamily" ]; arches = armriscv; }
  { name = "PDRiscvPlatformExpert.kext"; dir = "PDRiscvPlatformExpert"; target = "PDRiscvPlatformExpert";
    arches = [ "riscv64" ]; }
  { name = "PDTegraSDMMC.kext"; dir = "PDTegraSDMMC"; headers = [ "IOStorageFamily" ]; arches = arm; }
  { name = "PDSun50iSD.kext"; dir = "PDSun50iSD"; headers = [ "IOStorageFamily" ]; arches = arm; }
  # freebsd if_awg on the sun50i emac, the fbsdkpi layer linked in, in the sun50i collection only
  { name = "PDFBSDawg.kext"; dir = "PDFBSDawg"; headers = [ "IONetworkingFamily" "IOPCIFamily" ]; extra = fbsdkpi;
    arches = arm; kc = [ ]; }
  { name = "PDQcomTLMM.kext"; dir = "PDQcomTLMM"; arches = arm; }
  { name = "PDQcomGeniI2C.kext"; dir = "PDQcomGeniI2C"; headers = [ "PDI2CFamily" ]; arches = arm; }
  { name = "PDGadgetFamily.kext"; dir = "PDGadgetFamily"; arches = arm; }
  { name = "PDQcomUSB.kext"; dir = "PDQcomUSB"; headers = [ "PDGadgetFamily" ]; arches = arm; }
  { name = "PDTegraUSB.kext"; dir = "PDTegraUSB"; headers = [ "PDGadgetFamily" ]; arches = arm; }
  # the msm8916 uz801 stick: emmc, status leds, adreno, pronto (wcnss) and wcn36xx on the fbsdkpi layer,
  # in the msm8916 collection only
  { name = "PDQcomSDHCI.kext"; dir = "PDQcomSDHCI"; headers = [ "IOStorageFamily" ]; arches = arm; kc = [ ]; }
  { name = "PDUZ801LED.kext"; dir = "PDUZ801LED"; arches = arm; kc = [ ]; }
  { name = "PDAdreno.kext"; dir = "PDAdreno"; arches = arm; kc = [ ]; }
  { name = "PDQcomWCNSS.kext"; dir = "PDQcomWCNSS"; arches = arm; kc = [ ]; }
  # the x13s's video decoder (H.264, HEVC and VP9 for pdirisdec and VideoToolbox), in the sc8280xp collection only
  { name = "PDQcomIris.kext"; dir = "PDQcomIris"; arches = arm; kc = [ ]; }
  { name = "PDFBSDwcn36xx.kext"; dir = "PDFBSDwcn36xx"; headers = [ "IO80211Family" "IONetworkingFamily" "IOPCIFamily" ];
    extra = fbsdkpi; arches = arm; kc = [ ]; }
  { name = "PDPowerVR.kext"; dir = "PDPowerVR"; headers = [ "PDSun60iDisplay" ]; arches = arm; }
  { name = "PDSun60iDisplay.kext"; dir = "PDSun60iDisplay"; arches = arm; }
  { name = "PDTegraDisplay.kext"; dir = "PDTegraDisplay"; headers = [ "IOGraphicsFamily" "IOHIDFamily" ];
    extra = [ "src/Kernel/fbsdkpi/freebsd" "src/Kernel/fbsdkpi/netbsd" ]; arches = arm; }
  { name = "PDTegraXUSB.kext"; dir = "PDTegraXUSB"; headers = [ "PDTegraDisplay" ];
    extra = [ "src/Kernel/fbsdkpi/freebsd" ]; arches = arm; }
]
