# system.sh - the CA bundle, SystemVersion.plist and xorg.conf
# shellcheck shell=bash

if [ -n "$PD_TEST_AUDIO_FILE" ]; then
  cp "$PD_TEST_AUDIO_FILE" $staging/badapple.pcm
fi

mkdir -p $staging/etc/ssl
cp "$PD_CACERT/etc/ssl/certs/ca-bundle.crt" $staging/etc/ssl/cert.pem
chmod 644 $staging/etc/ssl/cert.pem

# Wine's crypt32 scans CRYPT_knownLocations for a root store and looks for
# this path, not cert.pem, so without it the fallback finds no trust anchors.
mkdir -p $staging/etc/ssl/certs
ln -sf ../cert.pem $staging/etc/ssl/certs/ca-certificates.crt

mkdir -p $staging/System/Library/CoreServices
cat > $staging/System/Library/CoreServices/SystemVersion.plist <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>ProductBuildVersion</key>
	<string>$PD_BUILD</string>
	<key>ProductCopyright</key>
	<string>1983-2026 PureDarwin. All rights reserved.</string>
	<key>ProductName</key>
	<string>PureDarwin</string>
	<key>ProductUserVisibleVersion</key>
	<string>$PD_RELEASE</string>
	<key>ProductVersion</key>
	<string>$PD_VERSION</string>
</dict>
</plist>
EOF
chmod 644 $staging/System/Library/CoreServices/SystemVersion.plist

# Xorg config selecting the PureDarwin GOP framebuffer driver. No input
# autodetection (no udev/hal on PD), the driver reads its geometry live
# from IOGOPFramebuffer, so no Modeline/resolution is needed here.
mkdir -p $staging/etc/X11
cat > $staging/etc/X11/xorg.conf <<'EOF'
Section "ServerFlags"
    Option "AutoAddDevices" "false"
    Option "AutoAddGPU"     "false"
    Option "AutoEnableDevices" "false"
    Option "DontVTSwitch"   "true"
    Option "AllowEmptyInput" "true"
EndSection

Section "Device"
    Identifier "GOP0"
    Driver     "puredarwingop"
EndSection

Section "Monitor"
    Identifier "Monitor0"
EndSection

Section "Screen"
    Identifier "Screen0"
    Device     "GOP0"
    Monitor    "Monitor0"
    DefaultDepth 24
EndSection

Section "InputDevice"
    Identifier "Mouse0"
    Driver     "puredarwininput"
    Option     "PDType" "mouse"
    Option     "Device" "/dev/usb_hid_mouse"
EndSection

Section "InputDevice"
    Identifier "Keyboard0"
    Driver     "puredarwininput"
    Option     "PDType" "keyboard"
    Option     "Device" "/dev/usb_hid_kbd"
EndSection

Section "ServerLayout"
    Identifier "Layout0"
    Screen     "Screen0"
    InputDevice "Mouse0" "CorePointer"
    InputDevice "Keyboard0" "CoreKeyboard"
EndSection
EOF
chmod 644 $staging/etc/X11/xorg.conf
