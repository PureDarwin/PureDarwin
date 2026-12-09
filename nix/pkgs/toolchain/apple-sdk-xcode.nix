# apple-sdk-xcode.nix - the PD SDK with riscv64-macos taken out of every tbd, for Xcode's own ld and tapi
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ runCommandLocal, python3, appleSdk }:

runCommandLocal "apple-sdk-xcode" {
  nativeBuildInputs = [ python3 ];
} ''
  cp -a ${appleSdk} $out
  chmod -R u+w $out
  find $out -type f -name '*.tbd' -print0 | xargs -0 python3 -I ${./strip-tbd-target.py} riscv64-macos
  # the SDK description the Swift driver and xcrun read for the version and deployment targets, PD's own values
  S=$out/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
  cat > $S/SDKSettings.json <<'EOF'
  {"CanonicalName":"macosx26.5","DisplayName":"PureDarwin 26.5","Version":"26.5","MaximumDeploymentTarget":"26.5.99","DefaultDeploymentTarget":"26.5","SupportedTargets":{"macosx":{"Archs":["x86_64","arm64"],"DefaultDeploymentTarget":"26.5","MinimumDeploymentTarget":"10.13","MaximumDeploymentTarget":"26.5.99","PlatformFamilyName":"macOS","LLVMTargetTripleSys":"macos","LLVMTargetTripleVendor":"apple"}}}
  EOF
  cat > $S/SDKSettings.plist <<'EOF'
  <?xml version="1.0" encoding="UTF-8"?>
  <!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
  <plist version="1.0">
  <dict>
  	<key>CanonicalName</key><string>macosx26.5</string>
  	<key>DisplayName</key><string>PureDarwin 26.5</string>
  	<key>Version</key><string>26.5</string>
  	<key>MaximumDeploymentTarget</key><string>26.5.99</string>
  	<key>DefaultDeploymentTarget</key><string>26.5</string>
  	<key>SupportedTargets</key>
  	<dict>
  		<key>macosx</key>
  		<dict>
  			<key>Archs</key><array><string>x86_64</string><string>arm64</string></array>
  			<key>DefaultDeploymentTarget</key><string>26.5</string>
  			<key>MinimumDeploymentTarget</key><string>10.13</string>
  			<key>MaximumDeploymentTarget</key><string>26.5.99</string>
  			<key>PlatformFamilyName</key><string>macOS</string>
  			<key>LLVMTargetTripleSys</key><string>macos</string>
  			<key>LLVMTargetTripleVendor</key><string>apple</string>
  		</dict>
  	</dict>
  </dict>
  </plist>
  EOF
''
