/*
 * Stub <aee.h> for the out-of-tree nikel_ion module.
 * The 3.18 MTK tree had the AEE (Android Exception Engine) debug helper;
 * ION only used it for an optional fatal-warning print that is compiled out
 * in this port.
 */
#ifndef __NIKEL_ION_AEE_STUB_H__
#define __NIKEL_ION_AEE_STUB_H__

#define aee_kernel_warning(...) do { } while (0)
#define aee_kernel_exception(...) do { } while (0)

#endif
