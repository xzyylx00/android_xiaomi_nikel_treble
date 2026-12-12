obj-m += nikel_vproc.o
obj-m += nikel_cpufreq.o
# SD (msdc1) bring-up: VMCH rail + vendor-pinctrl cd-gpios shim
obj-m += nikel_sd_vmmc.o
obj-m += nikel_sd_gpio.o
obj-m += nikel_touch.o
obj-m += nikel_charger.o
obj-m += nikel_alsps.o
obj-m += nikel_keypad.o
obj-m += nikel_pwrkey.o
obj-m += nikel_leds.o
obj-m += nikel_backlight.o
obj-m += nikel_disp_probe.o
obj-m += nikel_flashlight.o
obj-m += nikel_vibrator.o
obj-m += nikel_consys.o

obj-m += nikel_consys_stp.o
obj-m += nikel_stpbt.o
nikel_stpbt-y := connectivity/mainline/misc/stpbt.o
nikel_consys_stp-y := connectivity/mainline/soc/mediatek/mt6797-consys.o \
                      connectivity/mainline/wifi_stub.o

obj-m += nikel_btif.o
nikel_btif-y := connectivity/btif/mtk_btif.o \
                connectivity/btif/mtk_btif_exp.o \
                connectivity/btif/btif_dma_plat.o \
                connectivity/btif/btif_plat.o \
                connectivity/shim/shim_mtk.o
ccflags-y += -I$(src)/connectivity/mainline/include \
             -I$(src)/connectivity/mainline/soc/mediatek \
             -I$(src)/connectivity/btif/inc \
             -I$(src)/connectivity/btif/plat_inc \
             -I$(src)/connectivity/shim \
             -include $(src)/connectivity/shim/compat.h

obj-m += nikel_wmt.o
nikel_wmt-y := connectivity/wmt/core/wmt_core.o \
               connectivity/wmt/core/wmt_ctrl.o \
               connectivity/wmt/core/wmt_func.o \
               connectivity/wmt/core/wmt_ic_soc.o \
               connectivity/wmt/core/wmt_lib.o \
               connectivity/wmt/core/wmt_conf.o \
               connectivity/wmt/core/btm_core.o \
               connectivity/wmt/core/dbg_core.o \
               connectivity/wmt/core/psm_core.o \
               connectivity/wmt/core/stp_core.o \
               connectivity/wmt/linux/pri/wmt_dev.o \
               connectivity/wmt/linux/pri/wmt_exp.o \
               connectivity/wmt/linux/pri/stp_btif.o \
               connectivity/wmt/linux/pri/stp_exp.o \
               connectivity/wmt/linux/pri/stp_dbg.o \
               connectivity/wmt/linux/pub/osal.o \
               connectivity/wmt/linux/pub/bgw_desense.o \
               connectivity/shim/wmt_plat_nikel.o
ccflags-y += -I$(src)/connectivity/wmt/core/include \
             -I$(src)/connectivity/wmt/include \
             -I$(src)/connectivity/wmt/linux/include \
             -I$(src)/connectivity/wmt/linux/pri/include \
             -I$(src)/connectivity/wmt/common_detect \
             -I$(src)/connectivity/wmt/mt6797/include
ccflags-y += -Wno-undef
ccflags-y += -Wno-error

obj-m += nikel_stp_bt.o
nikel_stp_bt-y := connectivity/wmt/linux/pub/stp_chrdev_bt.o
