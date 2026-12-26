#!/bin/sh
# mac.sh <Tern.app> <out.dmg>: puts Qt inside a copy of the app and makes a disk image.
# Signed without an Apple certificate, so macOS asks before the first launch.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/dmg"
cp -R "$1" "$work/dmg/Tern.app"
macdeployqt "$work/dmg/Tern.app" -always-overwrite
codesign --force --deep --sign - "$work/dmg/Tern.app"
codesign --verify --deep --strict "$work/dmg/Tern.app"
if otool -L "$work/dmg/Tern.app/Contents/MacOS/Tern" | grep -E '/(opt|usr/local|Users)/'; then
  echo "Tern still depends on files outside the app" >&2; exit 1
fi
# It must start without Qt from this computer.
env -i HOME="$work" PATH=/usr/bin:/bin QT_QPA_PLATFORM=cocoa "$work/dmg/Tern.app/Contents/MacOS/Tern" & pid=$!
sleep 4
kill $pid || { echo "Tern did not stay open" >&2; exit 1; }
wait $pid 2>/dev/null || true
cp "$here/../LICENSE" "$work/dmg/LICENSE.txt"
ln -s /Applications "$work/dmg/Applications"
hdiutil create -quiet -volname Tern -srcfolder "$work/dmg" -format UDZO -ov "$2"
