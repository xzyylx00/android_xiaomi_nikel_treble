/*
 * Stub <mmprofile.h> for the out-of-tree nikel_ion module.
 *
 * The 3.18 MTK kernel had the Meta MMProfile tracer.  The 6.6 GKI tree has no
 * mmprofile, and tracing ION allocations is not needed for the userspace ABI,
 * so every hook is compiled to a no-op.  The interface (types, macro names,
 * PROFILE_* event ids) is preserved so the ported MTK source stays as close to
 * the original as possible.
 */
#ifndef __NIKEL_ION_MMPROFILE_STUB_H__
#define __NIKEL_ION_MMPROFILE_STUB_H__

typedef int MMP_Event;

#define MMP_RootEvent 0
#define MMP_ION_DEBUG 0

#define MMProfileFlagStart 0
#define MMProfileFlagEnd 1
#define MMProfileFlagPulse 2

/* MMProfileEnable()/MMProfileStart() are real (no-op) functions, see
 * ion_profile.c; they cannot be macros because ion_profile.h re-declares
 * them as extern functions.
 */
void MMProfileEnable(int enable);
void MMProfileStart(int start);
#define MMProfileRegisterEvent(...) (0)
#define MMProfileEnableEvent(...) do { } while (0)
#define MMProfileLogEx(...) do { } while (0)
#define MMProfileLog(...) do { } while (0)
#define MMProfileLogMetaString(...) do { } while (0)
#define MMProfileLogMetaStringEx(...) do { } while (0)

#endif /* __NIKEL_ION_MMPROFILE_STUB_H__ */
