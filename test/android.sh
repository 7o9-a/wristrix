#!/bin/sh
# Starts an Android emulator next to "run.sh demo" and links the app to the demo world. Confirm the questions with adb:
#   docker exec wristrix-test-android adb shell input tap X Y
# A pretend Pebble app logs when the watch app would open. What its watch does (none, face, other, ours):
#   docker exec wristrix-test-android adb shell am broadcast -n org.wristrix.fake/.Control --es watch face
#   docker exec wristrix-test-android adb logcat -s wristrix fakepebble
set -eu
cd "$(dirname "$0")"
box=wristrix-test-android
FAKE_PEBBLE=1 ../android/build.sh
docker build -q -t wristrix-android-emulator -f android.Dockerfile . >/dev/null
docker rm -f $box >/dev/null 2>&1 || true
accel="-accel off"; device=
if [ -e /dev/kvm ]; then accel=; device="--device /dev/kvm"; fi
docker run -d --name $box $device -e ANDROID_I_WANT_MY_TCG=yes --network wristrix-test wristrix-android-emulator \
	emulator -avd test -no-window -no-audio -no-snapshot $accel -gpu swiftshader_indirect -memory 3072 -cores 4 -no-boot-anim >/dev/null
echo "Waiting for Android. Without /dev/kvm this takes about ten minutes."
until [ "$(docker exec $box adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ]; do sleep 5; done
adb() { docker exec $box adb "$@"; }
adb shell settings put global hide_error_dialogs 1
[ -e /dev/kvm ] || sleep 120
for app in debug fakepebble; do docker cp -q ../dist/$app.apk $box:/$app.apk; adb install -r -g /$app.apk; done
code=$(docker exec wristrix-test-proxy wget -qO- http://demo:8080/demo/claim)
adb shell "am start -a android.intent.action.VIEW -d 'wristrix://connect?server=http%3A%2F%2Fdemo%3A8080&code=$code'"
