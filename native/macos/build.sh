#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export MACOSX_DEPLOYMENT_TARGET=12.0
app=build/native/PtrRelay.app
mkdir -p "$app/Contents/"{MacOS,Resources} build/native/cache
# Never carry the previous input server into an incremental Mac build.
if [[ -f "$app/Contents/Resources/synergy-server" ]]; then
  unlink "$app/Contents/Resources/synergy-server"
fi
for file in PtrRelay.jar; do
  if [[ -f "runtime/$file" ]]; then
    cp "runtime/$file" "$app/Contents/Resources/"
  else
    echo "Missing optional $file (see README.md)"
    if [[ -f "$app/Contents/Resources/$file" ]]; then
      echo "Stale component in build output, use a clean build directory" >&2
      exit 1
    fi
  fi
done
cat > "$app/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleName</key><string>PtrRelay</string>
<key>CFBundleIdentifier</key><string>io.github.whlsxl.ptrrelay</string>
<key>CFBundleExecutable</key><string>PtrRelay</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleVersion</key><string>1</string>
<key>CFBundleShortVersionString</key><string>0.1.0</string>
<key>LSMinimumSystemVersion</key><string>12.0</string>
<key>NSLocalNetworkUsageDescription</key><string>在局域网中临时发布主机，供平板核对验证码并同步屏幕尺寸。</string>
<key>NSBonjourServices</key><array><string>_ptrrelay._tcp</string></array>
<key>NSBluetoothAlwaysUsageDescription</key><string>向已配对设备发送键盘和鼠标输入。</string>
</dict></plist>
PLIST
clang++ -std=c++17 -Wall -O2 -c native/core/hub.cpp $(pkg-config --cflags libusb-1.0 libuv) -o build/native/hub.o
swiftc -swift-version 5 -parse-as-library -module-cache-path build/native/cache -import-objc-header native/core/hub.h native/macos/Hub.swift native/macos/SetupHost.swift native/macos/AutoRoutes.swift native/macos/Radio.swift native/macos/PadProof.swift native/macos/AndroidLink.swift native/macos/HIDControl.swift native/macos/HIDService.swift native/macos/NativeInput.swift native/macos/ScreenFit.swift native/macos/ReportQueue.swift native/macos/ClipboardRelay.swift build/native/hub.o "$(pkg-config --variable=libdir libuv)/libuv.a" "$(pkg-config --variable=libdir libusb-1.0)/libusb-1.0.a" -lc++ -framework IOKit -framework Security -framework CoreFoundation -framework SystemConfiguration -o "$app/Contents/MacOS/PtrRelay"
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
