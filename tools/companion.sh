#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:?Set ANDROID_HOME}}"
bt="$sdk/build-tools/${BUILD_TOOLS:-37.0.0}"
api="$sdk/platforms/${ANDROID_PLATFORM:-android-37.2}/android.jar"
src=native/android/companion
mkdir -p build
tmp=$(mktemp -d build/companion.XXXXXXXX)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/classes"
javac --release 8 -encoding UTF-8 -cp "$api" -d "$tmp/classes" "$src"/*.java
"$bt/d8" --min-api 28 --lib "$api" --output "$tmp" "$tmp"/classes/io/github/whlsxl/ptrrelay/*.class
"$bt/aapt2" link -I "$api" --manifest "$src/AndroidManifest.xml" -o "$tmp/app.apk"
(cd "$tmp" && zip -q app.apk classes.dex)
"$bt/zipalign" -f 4 "$tmp/app.apk" "$tmp/aligned.apk"
key=build/companion-debug.jks
if [[ ! -e "$key" ]]; then
  umask 077
  keytool -genkeypair -keystore "$key" -storepass android -keypass android \
    -alias debug -dname "CN=PtrRelay local debug" -keyalg RSA -validity 3650
fi
"$bt/apksigner" sign --ks "$key" --ks-pass pass:android --out build/PtrRelay-Pad.apk "$tmp/aligned.apk"
"$bt/apksigner" verify build/PtrRelay-Pad.apk
