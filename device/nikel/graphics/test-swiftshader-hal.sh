#!/bin/sh
# Deploy and test SwiftShader through the hwvulkan HAL on a rooted Android
# device (GSI).  Run from the host with the phone in Android + adb root.
#
#   ./device/nikel/graphics/test-swiftshader-hal.sh
#
# Requires the bundle from build-swiftshader.sh (libvk_swiftshader.so +
# vulkan.mt6797.so) and a gles-offscreen binary.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
BUNDLE=${BUNDLE:-"$ROOT/build-gpu/swiftshader-bundle"}
TESTBIN=${TESTBIN:-"$ROOT/build-gpu/swrast-bundle/bin/gles-offscreen"}
DEV=/data/local/tmp/swiftshader
ANGLE=/data/local/tmp/angle

adb root >/dev/null 2>&1 || true
sleep 1
adb wait-for-device

adb shell "rm -rf $DEV; mkdir -p $DEV"
adb push "$BUNDLE/." "$DEV/" >/dev/null
adb push "$TESTBIN" /data/local/tmp/gles-offscreen >/dev/null 2>&1 || true
adb shell "chmod 755 /data/local/tmp/gles-offscreen 2>/dev/null || true"

adb shell "
set -e
mkdir -p /vendor/lib64/hw $ANGLE
cp $DEV/libvk_swiftshader.so /vendor/lib64/
cp $DEV/vulkan.mt6797.so /vendor/lib64/hw/
setprop ro.hardware.vulkan mt6797 2>/dev/null || true
ln -sf /system/lib64/libEGL_angle.so $ANGLE/libEGL.so.1
ln -sf /system/lib64/libEGL_angle.so $ANGLE/libEGL.so
ln -sf /system/lib64/libGLESv2_angle.so $ANGLE/libGLESv2.so.2
ln -sf /system/lib64/libGLESv2_angle.so $ANGLE/libGLESv2.so
echo '--- running ---'
cd /data/local/tmp
LD_LIBRARY_PATH=$ANGLE ./gles-offscreen --size 64
"
