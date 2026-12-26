#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
if ! command -v xcrun >/dev/null 2>&1; then
  echo 'ERROR: iOS build requires macOS and Xcode 16.4. Use the included GitHub Actions workflow.' >&2
  exit 2
fi
if [[ "$(xcodebuild -version | head -n 1)" != 'Xcode 16.4' ]]; then
  echo 'ERROR: expected Xcode 16.4; set DEVELOPER_DIR=/Applications/Xcode_16.4.app/Contents/Developer' >&2
  exit 2
fi
python3 tools/generate_target.py --check
sdk="$(xcrun --sdk iphoneos --show-sdk-path)"
if [[ "$(xcrun --sdk iphoneos --show-sdk-version)" != '18.5' ]]; then
  echo 'ERROR: expected iOS SDK 18.5 from Xcode 16.4' >&2
  exit 2
fi
mkdir -p build
xcrun --sdk iphoneos clang++ -std=c++20 -arch arm64 -isysroot "$sdk" \
  -miphoneos-version-min=15.0 -fobjc-arc -fblocks -fvisibility=hidden -fvisibility-inlines-hidden \
  -O2 -Wall -Wextra -Iinclude -dynamiclib \
  -install_name '@rpath/AeroSO2.dylib' \
  -framework UIKit -framework Foundation -framework QuartzCore -framework CoreGraphics \
  src/Il2Cpp.cpp src/Game.cpp src/Visuals.cpp src/Overlay.mm -o build/AeroSO2.dylib
python3 tools/check_dylib.py build/AeroSO2.dylib
cp targets/0.27.2.json README.md build/
echo 'Built build/AeroSO2.dylib (not an installable or signed game IPA).'
