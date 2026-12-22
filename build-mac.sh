#!/bin/bash
# Optional source build. Creates a separate, local copy in a new directory.
set -euo pipefail
cd "$(dirname "$0")"
date -u
printf 'Source directory %s\n' "$PWD"
ls -l Info.plist AppIcon.icns src/Studio.html src/main.m src/device.c src/protocol.c src/library.c
test "$(uname -s)" = Darwin || { printf 'This build requires macOS.\n'; exit 1; }
xcrun --find clang >/dev/null
out="$(mktemp -d "$PWD/build.XXXXXXXX")"
printf 'New build directory %s\n' "$out"
xcrun clang -O2 -Wall -Wextra tests/protocol_test.c -o "$out/protocol-test"
"$out/protocol-test"
xcrun clang -Itests -Wall -Wextra -Wno-unused-parameter tests/usb_test.c -o "$out/usb-test"
"$out/usb-test"
xcrun clang -O2 -Wall -Wextra tests/library_test.c src/library.c -o "$out/library-test"
mkdir "$out/test-home"
for testCase in create reload exchange corruption; do
    "$out/library-test" "$out/test-home" "$testCase"
done
app="$out/PDC005 Studio.app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp Info.plist "$app/Contents/Info.plist"
cp AppIcon.icns src/Studio.html "$app/Contents/Resources/"
archs=(-arch arm64 -arch x86_64 -mmacosx-version-min=12.0)
xcrun clang "${archs[@]}" -Os -Wall -Wextra -c src/protocol.c -o "$out/protocol.o"
xcrun clang "${archs[@]}" -Os -Wall -Wextra -c src/device.c -o "$out/device.o"
xcrun clang "${archs[@]}" -Os -Wall -Wextra -c src/library.c -o "$out/library.o"
xcrun clang "${archs[@]}" -Os -Wall -Wextra -fobjc-arc -fblocks -Wno-undeclared-selector \
    src/main.m "$out/library.o" "$out/device.o" "$out/protocol.o" \
    -framework Cocoa -framework UniformTypeIdentifiers -framework WebKit -framework IOKit -framework CoreFoundation \
    -o "$app/Contents/MacOS/PDC005Studio"
codesign --force --sign - "$app"
codesign --verify --strict --verbose=2 "$app"
date -u
printf 'Local build %s\n' "$app"
ls -l "$app/Contents/MacOS/PDC005Studio"
