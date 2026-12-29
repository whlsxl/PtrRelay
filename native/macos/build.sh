#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
export MACOSX_DEPLOYMENT_TARGET=12.0
app=build/native/UniControlHub.app
mkdir -p "$app/Contents/"{MacOS,Resources} build/native/cache
for file in UniHubServer_0.2.jar synergy-server; do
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
<key>CFBundleName</key><string>UniControlHub</string>
<key>CFBundleIdentifier</key><string>app.unicontrolhub.native</string>
<key>CFBundleExecutable</key><string>UniControlHub</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleVersion</key><string>1</string>
<key>CFBundleShortVersionString</key><string>0.1.0</string>
<key>LSMinimumSystemVersion</key><string>12.0</string>
<key>NSBluetoothAlwaysUsageDescription</key><string>向已配对设备发送键盘和鼠标输入。</string>
</dict></plist>
PLIST
clang++ -std=c++17 -Wall -O2 -c native/core/hub.cpp $(pkg-config --cflags libusb-1.0 libuv) -o build/native/hub.o
swiftc -swift-version 5 -parse-as-library -module-cache-path build/native/cache -import-objc-header native/core/hub.h native/macos/Hub.swift build/native/hub.o "$(pkg-config --variable=libdir libuv)/libuv.a" "$(pkg-config --variable=libdir libusb-1.0)/libusb-1.0.a" -lc++ -framework IOKit -framework Security -framework CoreFoundation -framework SystemConfiguration -o "$app/Contents/MacOS/UniControlHub"
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
