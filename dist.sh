# Puts what the two launchers install next to them (after wine/package.sh, wine/payload.sh, app/build.sh and tools/chrome-dist.sh)
set -e
cd "$(dirname "$0")"; D=../DESKTOP; T=/f/projects/pixel6y-build/nt.tar.gz
cp app/out/Arctic.apk launcher/* $D/
cmp -s $T $D/windows.tar.gz || cp $T $D/windows.tar.gz
cmp -s ${T%/*}/chrome.tar.gz $D/chrome.tar.gz || cp ${T%/*}/chrome.tar.gz $D/
echo "$(tar xzOf $T nt/build) $(sha256sum $D/Arctic.apk | cut -d' ' -f1)" > $D/windows.build
ls -la $D; cat $D/windows.build

# dist.sh release: the public one, with Chromium in the place of Chrome, which may not be handed on
[ "$1" = release ] || exit 0
V=$(sed -n 's/.*versionName="\([^"]*\)".*/\1/p' app/AndroidManifest.xml); R=/f/projects/pixel6y-build/release; P=$R/Arctic-for-Android
rm -rf $P $R/*.zip; mkdir -p $P; cp launcher/* app/out/Arctic.apk $D/windows.build LICENSE THIRD_PARTY_NOTICES.md $P/; cp $T $P/windows.tar.gz; cp ${T%/*}/chromium.tar.gz $P/; cp -r $D/scrcpy $P/
cp app/out/Arctic.apk $R/; cd $R; "/c/Program Files/7-Zip/7z.exe" a -tzip -mx1 Arctic-for-Android-$V.zip Arctic-for-Android >/dev/null; ls -la $R
