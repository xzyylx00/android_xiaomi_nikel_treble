# Notices and third-party components

This tree contains original board-support code plus references to
third-party projects. No proprietary vendor blobs, no Google/LineageOS
system image and no build artifacts are redistributed here. Binary inputs
are produced locally by `scripts/prepare-vendor-ramdisk.sh`.

## Kernel and kernel deltas

- Linux kernel / Android GKI 6.6 — **GPL-2.0**. The full GPL-2.0 text is in
  `LICENSE`.
- The deltas are the plain files under `gki/`,
  listed in `modified-files.list`. They are provided under
  GPL-2.0.
- Board code in `device/nikel/` (first-stage init, device tree, drivers) is
  provided under GPL-2.0 to match the kernel.
- Skyward recovery code is AGPL-3.0

## Userspace / system image

- The LineageOS 22.2 arm64 GSI running on the device is **not** part of this
  repository and is not redistributed. It is used unmodified and mounted
  read-only; its license is the one shipped with the image (LineageOS /
  AOSP, Apache-2.0 for AOSP components).
- Android, AOSP, the Android robot and the Android logo are trademarks of
  Google LLC. LineageOS is a project of the LineageOS community.
- The pure-software HALs (KeyMint, gatekeeper, health, power, power.stats,
  vibrator, dumpstate, Bluetooth HCI) and their shared libraries are AOSP
  components from
  the Google Android 15 (API 35) arm64 emulator **vendor** image, under
  **Apache-2.0**. They are not committed; the preparation script extracts
  them from a local SDK image into the ramdisk tree.

## Hardware / driver references

The following sources were consulted:

- MediaTek MT6797 BSP (display, I2C, PMIC, keys, LEDs, vibrator, sensors,
  charger), distributed by MediaTek/Xiaomi under GPL-2.0 in the reference
  3.18 tree.
- FocalTech FT5346 touch driver (vendor tree).
- Bosch BMI160, Yamaha YAS537, Lite-On LTR579, Cellwise CW2015, TI BQ24296
  and TI LM3643 driver references (vendor tree and upstream Linux).
- The MT6797 keypad, MT6351 PMIC and MT6351 vibrator register definitions
  (vendor tree).
- ARM Mali GPU userspace/driver references (not used; no Mali userspace or
  kernel driver is included).

## Tools

- OpenCode | Deepseek Harness — the agent harness used for this work.
- DeepSeek V4.1 Flash 1214 — the model used (see `AI-ATTRIBUTION.md`).
- Clang/LLVM prebuilt, `dtc`, `cpio`, e2fsprogs `debugfs`, `secilc`,
  Python 3.
- Rust toolchain — to build skyward recovery.

## No warranty

Everything is provided “as is”, without warranty of any kind. Flashing a
boot image can brick a device; you are responsible for your hardware.
