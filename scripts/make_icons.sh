#!/bin/sh
# regenerates the png and macos icons from res/icon.svg; needs rsvg-convert (librsvg) and png2icns (icnsutils).
# res/app.ico for windows is kept by hand
set -e
cd "$(dirname "$0")/../res"
for size in 16 32 48 64 128 256 512; do
    rsvg-convert -w "$size" -h "$size" icon.svg -o "icons/$size.png"
done
png2icns app.icns icons/16.png icons/32.png icons/48.png icons/128.png icons/256.png icons/512.png
