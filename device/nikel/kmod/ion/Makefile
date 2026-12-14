#
# nikel_ion - MediaTek ION (3.18) ported to the 6.6 GKI kernel
#
# The 3.18 vendor tree had no single ion module: the generic ION core lived in
# drivers/staging/android/ion (CONFIG_ION) and the MediaTek parts in
# drivers/staging/android/ion/mtk (CONFIG_MTK_ION, built into the same
# ion.o/ion.ko object set).  For an out-of-tree 6.6 module all of it is linked
# into one .ko so the /dev/ion ABI is provided by a single module.
#
# ion_history.o is intentionally NOT built: it is only enabled with
# ION_HISTORY_RECORD on MT_ENG builds and depends on MTK xlog/mmprofile.
# ion_test.o is likewise excluded (drivers/staging/android/uapi/ion_test.h
# based debug driver, not needed for the userspace ABI).
#
obj-m += nikel_ion.o

nikel_ion-y := ion.o \
               ion_heap.o \
               ion_page_pool.o \
               ion_system_heap.o \
               ion_carveout_heap.o \
               ion_chunk_heap.o \
               ion_cma_heap.o \
               ion_profile.o \
               mtk/ion_drv.o \
               mtk/ion_mm_heap.o \
               mtk/ion_fb_heap.o

ifeq ($(CONFIG_COMPAT),y)
nikel_ion-y += compat_ion.o
endif

ccflags-y += -I$(src) \
             -I$(src)/include \
             -I$(src)/mtk

# The 3.18 Makefile set these from CONFIG_MT_ENG_BUILD / CONFIG_MTK_ION.
ccflags-y += -DCONFIG_MTK_ION=1
ccflags-y += -DION_RUNTIME_DEBUGGER=0

# The 3.18 vendor tree was built without -Werror; the ported code has a long
# tail of harmless warnings (printk formats, unused mmprofile hooks).
ccflags-y += -Wno-error
