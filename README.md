# nikel — GKI-favoured Treble on the Redmi Note 4 (MT6797)

Bring-up of the Xiaomi Redmi Note 4 (`nikel`, MediaTek MT6797 / Helio X20)
as a **GKI-favoured Treble** device: Android Common Kernel 6.6.144 with a
board config, DT + loadable modules, and an unmodified stock **LineageOS
22.2 arm64 GSI** (Android 15). This is **not** a certified GKI/KMI build and
**no GKI KMI support is claimed**. This repository also contains the Skyward
recovery source code. Their code are redistributed in its own License.

## Compatibility

| Attribute | Value |
|---|---|
| Device | Xiaomi Redmi Note 4 (`nikel`), MediaTek MT6797 / Helio X20 |
| Kernel | Android Common Kernel **6.6.144**, branch `android15-6.6`, base commit `aa8f225d`, clang r510928 |
| GSI | **Android 15 arm64 GSI (API 35)**, framework matrix 202404 |
| Tested GSI | LineageOS 22.2, build `lineage-22.2-20250621-UNOFFICIAL-gsi_arm64_vN`, sha256 `e62cd06f66e4643ecc69848ddfa31c6d259a2aaba2cb49ae113e0d6f03ec0d0c` |
| GSI mount | read-only at `/dev/mmcblk0p27` (`/system_raw`), byte-identical |
| VINTF | device manifest 8.0, target-level 7 |

Other Android 15 arm64 GSIs that implement the same framework matrix should work, provided
they are flashed unmodified and mounted read-only.
Current built kernel includes KernelSU shims. KernelSU loadable as LKM.

| Area | State |
|---|---|
| Sensors: BMI160 accel/gyro, YAS537 magnetometer, LTR579 ALS/PS | working |
| Fuel gauge: CW2015 | working |
| Charger: BQ24296 | working |
| KeyMint | partial (Software) |
| Buttons  | working |
| Flashlight | working |
| Vibrator | working |
| IR blaster | working |
| GPU | working |
| Touch | working |
| Graphics | working |
| Audio | working|
| Bluetooth HCI | working |
| Wi-Fi | working |
| Camera | working |
| USB | partial (Host mode untested) |
| SDCard | working (untested) | 
| SELinux | enforcing |

Notice: SELinux policy file may need manually compilation if runtime compiler did not work!

## Binary inputs

The tree is source-only. Three inputs are needed to build the image, and all
are produced locally by `scripts/prepare-vendor-ramdisk.sh` (or by the GKI
checkout):

1. **GKI 6.6 source** — checkout `android15-6.6` at `aa8f225d` into `gki/`
   and apply `gk` (the file list is
   `modified-files.list`).
2. **AOSP emulator vendor HALs** — the pure-software KeyMint, gatekeeper,
   health, power, power.stats, vibrator, dumpstate and Bluetooth HCI HALs
   plus their libraries, extracted from the Android 15 arm64 emulator
   `vendor.img` (Apache-2.0).
3. **SELinux precompiled policy** — compiled from the GSI's platform CIL
   with the host `secilc`; the script writes `precompiled_sepolicy` and the
   three hash files into `device/nikel/vendor-ramdisk/etc/selinux`.
4. **The official ROM** — You may need to extract the hardware video decodec library if you want hardware video decodec.
5. **A usable TWRP image** — That is only required by building skyward recovery.

Environment variables (defaults in parentheses):

```
ANDROID_SDK_ROOT   (~/Android/Sdk; uses system-images/android-35/default/arm64-v8a/vendor.img)
GSI_IMG            (./lineage-22.2-20250621-UNOFFICIAL-gsi_arm64_vN.img)
```

## Build

```sh
export PATH=$HOME/toolchain/clang-prebuilt/clang-r510928/bin:$PATH
export GSI_IMG=/path/to/lineage-22.2-20250621-UNOFFICIAL-gsi_arm64_vN.img
export ANDROID_SDK_ROOT=$HOME/Android/Sdk

scripts/prepare-vendor-ramdisk.sh   # HALs + SELinux policy
./build.sh                          # kernel + modules + boot image
```

Result: `out/boot-ramlog-mmc.img` (with the MSDC fix) and
`out/boot-ramlog.img`. The image must stay below 16 MiB (p21).

## Flash

```sh
scripts/flash-boot.sh out/boot-ramlog-mmc.img   # waits for TWRP over adb
```

The phone must be in TWRP (Power ~10 s, then Vol Up + Power). The script
writes p21 and reboots. `/data` must keep its ext4 `verity` ro-compat bit
(`0x807b`); `scripts/set-data-verity.sh` and `docs/` cover the recovery

## AI contribution

This project is a human–AI collaboration. The AI assistant wrote the
first-stage init, the device-tree changes, the kernel drivers, the HAL
packaging and most of the documentation, and operated the build/flash/test
loop; the human owned the hardware, constraints, priorities and review.
The exact scope, model and per-file list are in `AI-ATTRIBUTION.md`.

## Licensing

Original code is GPL-2.0 (to match the kernel); the full text is in
`LICENSE`. Third-party components and references are listed in
`NOTICE.md`. No proprietary vendor blobs, no Google/LineageOS images and no
build artifacts are redistributed here.

## Related Projects and Account
- [Ruben1863/android_kernel_xiaomi_nikel](https://github.com/Ruben1863/android_kernel_xiaomi_nikel)
- [SHIFTPHONES/android_kernel_shift_mt6797](https://github.com/SHIFTPHONES/android_kernel_shift_mt6797)
- [xzyylx00/android_kernel_xiaomi_nikel](https://github.com/xzyylx00/android_kernel_xiaomi_nikel)
- [TechGigant/nikel](https://github.com/TechGigant/nikel)
- [TechGigant/linux-nikel](https://github.com/TechGigant/linux-nikel)
- [ixoo/gemini-pda-mainline](https://github.com/ixoo/gemini-pda-mainline)
- [lineage-geminipda/android_kernel_planet_mt6797](https://github.com/lineage-geminipda/android_kernel_planet_mt6797)
- [mirsys/mt6797](https://github.com/mirsys/mt6797)
- [georgewhewell/nixos-gemini](https://github.com/georgewhewell/nixos-gemini)
- [CoreXGT/RedmiNote4-nikel-LineageOS15.1](https://github.com/CoreXGT/RedmiNote4-nikel-LineageOS15.1)
- [dguidipc/gemini-android-kernel-3.18](https://github.com/dguidipc/gemini-android-kernel-3.18)
- [burnutec/Redmi-Note-4-nikel-on-Lineage-Os-15.1](https://github.com/burnutec/Redmi-Note-4-nikel-on-Lineage-Os-15.1)
- [SustemFox/nikel-linux-build](https://github.com/SustemFox/nikel-linux-build)
- [RM4-Nikel](https://github.com/RM4-Nikel)
- [Liangxm2003](https://github.com/Liangxm2003)
- [kirklin/skyward](https://github.com/kirklin/skyward)
