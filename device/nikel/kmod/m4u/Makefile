# SPDX-License-Identifier: GPL-2.0
#
# Copyright (C) 2015 MediaTek Inc.
# Copyright (C) 2026 The nikel-gki project
#
# Codec-only, display-safe 6.6 port of the MT6797 M4U 2.0 driver.
# LARB1 (VDEC) / LARB3 (VENC) only; LARB0/LARB5 (display) are hard-denied,
# the fault IRQ is masked, and the legacy infracfg/MDP init is opt-in.
#

obj-m += nikel_m4u_codec.o

nikel_m4u_codec-y := m4u.o \
                     m4u_mva.o \
                     m4u_pgtable.o \
                     m4u_debug.o \
                     m4u_hw.o

ccflags-y += -I$(src)
ccflags-y += -DM4U_CODEC_ONLY=1

# vendor code is pre-6.6 style
ccflags-y += -Wno-error
