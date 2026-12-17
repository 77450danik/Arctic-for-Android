# The server of scrcpy 5.0.1 that hands its encoder to Arctic Windows (arctic.patch): DESKTOP/scrcpy/scrcpy-server-arctic
# scrcpy.exe is the stock one and takes it through SCRCPY_SERVER_PATH
set -e
cd "$(dirname "$0")"; HERE=$PWD; W=/f/projects/pixel6y-build/scrcpy-src; export JAVA_HOME="C:/Program Files/Eclipse Adoptium/jdk-21.0.13.9-hotspot"
BT=F:/android-sdk/build-tools/35.0.0; JAR=F:/android-sdk/platforms/android-35/android.jar
[ -d $W/scrcpy ] || { git clone -q --depth 1 --branch v5.0.1 https://github.com/Genymobile/scrcpy $W/scrcpy; git -C $W/scrcpy apply "$HERE/arctic.patch"; }
cd $W/scrcpy/server; O=F:/projects/pixel6y-build/scrcpy-src/out; rm -rf $O; mkdir -p $O/gen/com/genymobile/scrcpy $O/cls
echo 'package com.genymobile.scrcpy; public final class BuildConfig { public static final boolean DEBUG = false; public static final String VERSION_NAME = "5.0.1"; }' > $O/gen/com/genymobile/scrcpy/BuildConfig.java
cd src/main/aidl; A=$(cygpath -w "$PWD")  # aidl.exe wants backslashes
$BT/aidl.exe -o$O/gen "-I$A" "$A\\android\\content\\IOnPrimaryClipChangedListener.aidl"
$BT/aidl.exe -o$O/gen "-I$A" -pF:/android-sdk/platforms/android-35/framework.aidl "$A\\android\\view\\IDisplayWindowListener.aidl"
cd ../java; "$JAVA_HOME/bin/javac" -nowarn -encoding UTF-8 -source 8 -target 8 -bootclasspath $JAR -cp "$BT/core-lambda-stubs.jar;$O/gen" -d $O/cls $(find . $O/gen -name '*.java') 2>&1 | grep -a -v "affinity\|^warning\|^Note\|warnings\?$" || true
cd $O/cls; "$JAVA_HOME/bin/java" -cp $BT/lib/d8.jar com.android.tools.r8.D8 --min-api 21 --lib $JAR --output $O/server.zip $(find . -name '*.class') 2>&1 | grep -a -v affinity || true
cp $O/server.zip "$HERE/../../DESKTOP/scrcpy/scrcpy-server-arctic"; ls -la "$HERE/../../DESKTOP/scrcpy/scrcpy-server-arctic"
