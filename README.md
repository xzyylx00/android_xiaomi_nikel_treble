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
| Kernel | Android Common Kernel **6.6.165** |
| GSI | **Android 15 arm64 GSI (API 35)**, framework matrix 202404 |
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
| EROFS | working |

Notice: SELinux policy file may need manually compilation if runtime compiler did not work!

## Binary inputs

The tree is source-only. Three inputs are needed to build the image, and all
are produced locally by `scripts/prepare-vendor-ramdisk.sh` (or by the GKI
checkout):

1. **GKI 6.6 source**
2. **AOSP emulator vendor HALs**
3. **The official ROM** — You may need to extract the hardware video decodec library if you want hardware video decodec.
4. **A usable TWRP image** — That is only required by building skyward recovery.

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
