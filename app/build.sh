# Builds out/Arctic.apk, the one application with both desktops, natively on Windows
# TEST=1: out/ArcticTest.apk, com.arctic.wintest with its C: in /sdcard/windows-test: a first installation tried beside the user's own
set -e
cd "$(dirname "$0")"
export JAVA_HOME="C:/Program Files/Eclipse Adoptium/jdk-21.0.13.9-hotspot"
BT=F:/android-sdk/build-tools/35.0.0; JAR=F:/android-sdk/platforms/android-35/android.jar; LIB=libs/hiddenapibypass-6.1.jar
NDK=F:/android-sdk/ndk/29.0.14206865/toolchains/llvm/prebuilt/windows-x86_64/bin
APK=out/Arctic.apk; M=AndroidManifest.xml; ASSETS=assets; SRC=src; RENAME=
rm -rf out; mkdir -p out/cls out/lib/arm64-v8a out/gen
if [ -n "$TEST" ]; then
  APK=out/ArcticTest.apk; M=out/AndroidManifest.xml; ASSETS=out/assets; SRC=out/src; RENAME="--rename-manifest-package com.arctic.wintest"
  cp -r assets out/; mkdir -p out/src; cp -r src/com out/src/
  sed 's/com\.arctic\.windows\.output/com.arctic.wintest.output/; s/android:label="Arctic" android:icon/android:label="Arctic test" android:icon/' AndroidManifest.xml > $M
  sed -i 's,/sdcard/windows,/sdcard/windows-test,' $ASSETS/session.sh out/src/com/arctic/windows/SessionService.java
fi
$NDK/clang.exe --target=aarch64-linux-android30 -shared -fPIC -O2 -Wall -Wl,-z,max-page-size=16384 src/host.c src/encoder.c src/sound.c src/phone.c -o out/lib/arm64-v8a/libarctic_host.so -landroid -lnativewindow -lEGL -lGLESv2 -llog
$BT/aapt2.exe compile --dir res -o out/res.zip
$BT/aapt2.exe link -o out/base.apk -I $JAR --manifest $M $RENAME --java out/gen --extra-packages com.arctic.desktop -A $ASSETS out/res.zip
"$JAVA_HOME/bin/javac" -nowarn -encoding UTF-8 --release 11 -cp "$JAR;$LIB" -d out/cls out/gen/com/arctic/windows/R.java out/gen/com/arctic/desktop/R.java $SRC/com/arctic/windows/*.java $SRC/com/arctic/desktop/*.java
"$JAVA_HOME/bin/java" -cp $BT/lib/d8.jar com.android.tools.r8.D8 --min-api 30 --lib $JAR --output out $LIB $(find out/cls -name '*.class')
python -c "
import zipfile
z = zipfile.ZipFile('out/base.apk', 'a', zipfile.ZIP_DEFLATED)
z.write('out/classes.dex', 'classes.dex'); z.write('out/lib/arm64-v8a/libarctic_host.so', 'lib/arm64-v8a/libarctic_host.so'); z.close()"
$BT/zipalign.exe -f 4 out/base.apk out/aligned.apk
"$JAVA_HOME/bin/java" -jar $BT/lib/apksigner.jar sign --ks C:/Users/User/.android/debug.keystore --ks-pass pass:android --out $APK out/aligned.apk
rm -rf out/aligned.apk out/base.apk out/res.zip out/cls out/gen out/src out/assets out/AndroidManifest.xml out/classes.dex out/*.idsig
