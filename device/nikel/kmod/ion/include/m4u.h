/*
 * <m4u.h> for the out-of-tree nikel_ion module.
 *
 * The 3.18 MT6797 kernel provided MediaTek's M4U (multimedia MMU) driver and
 * its m4u_alloc_mva_sg()/m4u_dealloc_mva_sg() API.  The 6.6 tree this module
 * is built against has CONFIG_MTK_IOMMU=n, but nikel_m4u_codec.ko now
 * provides that API (codec-only: LARB1/VDEC and LARB3/VENC).  ION can hand
 * multimedia buffer MVA allocation to it, which is what the 32-bit MTK OMX
 * decoder needs for ION_SYS_GET_PHYS.
 *
 * nikel_m4u_codec.ko must be loaded before nikel_ion.ko because ION now
 * resolves these symbols at load time.
 */
#ifndef __NIKEL_ION_M4U_STUB_H__
#define __NIKEL_ION_M4U_STUB_H__

#include <linux/types.h>

#define NIKEL_ION_HAVE_M4U 1

struct sg_table;

int m4u_alloc_mva_sg(int eModuleID, struct sg_table *sg, unsigned int size,
		     unsigned int security, unsigned int coherent,
		     unsigned int *mva);
int m4u_dealloc_mva_sg(int eModuleID, struct sg_table *sg, unsigned int size,
		       unsigned int mva);

#endif /* __NIKEL_ION_M4U_STUB_H__ */
