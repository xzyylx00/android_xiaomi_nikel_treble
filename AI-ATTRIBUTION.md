# AI contribution attribution

This project is a human–AI collaboration. This file records the AI
contribution explicitly, the human contribution, and which files the AI
wrote, so the provenance of the code is unambiguous.

## AI assistant

- **Model:** DeepSeek V4.1 Flash 1017
- **Provider / model ID:** `opencode-go` / `deepseek-v4.1-flash`
- **Harness:** OpenCode (Code Mode: shell, file editing, search)
- **Period:** the November 2026 bring-up sessions

## Files written by the AI

All files in `device/nikel/` except `mt6797-nikel-full.dts` (vendor
reference) and `live-hybrid-mmc.dts` (vendor DT that the AI edited), all of
`gki/` (AI edits to the kernel), `scripts/` and `tools/` (AI-written), `build.sh`, `README.md`, and this file. `LICENSE` and `COPYING` are the standard GPL-2.0 texts;
`NOTICE.md` lists the third-party inputs.

Third-party code that was **not** written by the AI: the Linux/GKI kernel
(GPL-2.0), the AOSP/emulator HAL binaries extracted at build-input time
(Apache-2.0), and the vendor MediaTek/Xiaomi sources that were read for
reference and are not copied here.

## Verification and disclaimer

AI-generated code can contain mistakes. Every change shipped here was built
and exercised on the device (boot, adb, touch, sensors, charger, KeyMint,
keystore, HAL registration, buttons, LEDs, torch, vibration), but no
warranty is given. Kernel-derived code is GPL-2.0 (see `LICENSE`).
