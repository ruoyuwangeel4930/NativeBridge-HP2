#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
root=$(cd ../.. && pwd)
sdl="$root/out/deps/SDL-release-3.4.10/android-project/app/src/main/java/org/libsdl/app"
if [[ -z "${JAVA_HOME:-}" && -x /opt/homebrew/opt/openjdk@17/bin/java ]]; then
  export JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home
fi
export PATH="${JAVA_HOME:?Set JAVA_HOME to JDK 17}/bin:$PATH"
sdk="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
tools="$sdk/build-tools/35.0.0"
api="$sdk/platforms/android-35/android.jar"
mkdir -p "$root/out/mobile/uicheck"
work=$(mktemp -d "$root/out/mobile/uicheck/check.XXXXXX")
mkdir -p "$work"/{java,dex,tests}
echo "$work"
"$tools/aapt2" compile --dir res -o "$work/res.zip"
"$tools/aapt2" link -I "$api" --manifest AndroidManifest.xml -o "$work/base.apk" "$work/res.zip"
javac -source 8 -target 8 -encoding UTF-8 -bootclasspath "$tools/core-lambda-stubs.jar:$api" -d "$work/java" "$sdl"/*.java src/dev/nativebridge/racer/*.java
javap -s -private -classpath "$work/java" dev.nativebridge.racer.MainActivity | grep -A1 -E 'uiState\(|resolutionChanged\(|graphicsClosed\(|controls\(|frameRate\(|frameTick\(|frameStatus\(|frameHistory\(|reportError\(|gameReady\(|gameFinished\('
"$tools/d8" --min-api 28 --release --lib "$api" --output "$work/dex" "$work"/java/dev/nativebridge/racer/*.class "$work"/java/org/libsdl/app/*.class
test -s "$work/dex/classes.dex"
"$tools/aapt" dump badging "$work/base.apk" | grep -E "package:|launchable-activity:|targetSdkVersion:|sdkVersion:"
javac --release 8 -d "$work/tests" src/dev/nativebridge/racer/Pad.java tests/PadTest.java
java -ea -cp "$work/tests" dev.nativebridge.racer.PadTest
