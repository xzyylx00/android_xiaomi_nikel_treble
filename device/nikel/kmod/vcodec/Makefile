#
# Copyright (C) 2015 MediaTek Inc.
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License version 2 as
# published by the Free Software Foundation.
#
# Out-of-tree 6.6 port of the MT6797 vendor video codec kernel driver.
# The 3.18 tree built videocodec_kernel.o separately and the platform driver
# as vcodec_kernel_driver.o; here they are linked into one module so the
# /dev/Vcodec ABI comes from a single .ko.
#

obj-m += nikel_vcodec.o
nikel_vcodec-y := videocodec_kernel.o \
                  videocodec_kernel_driver.o \
                  common/val/src/val.o \
                  common/drv/src/drv_base.o

ccflags-y += -I$(src)/include \
             -I$(src)/common/drv/inc

