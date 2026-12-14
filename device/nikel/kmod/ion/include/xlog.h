/*
 * Stub <xlog.h> for the out-of-tree nikel_ion module.
 * Only used by mtk/ion_history.c, which is not built (ION_HISTORY_RECORD was
 * an engineering-build-only feature that depends on MTK xlog).
 */
#ifndef __NIKEL_ION_XLOG_STUB_H__
#define __NIKEL_ION_XLOG_STUB_H__

#define xlog_printk(...) do { } while (0)
#define xlog_switch(...) do { } while (0)

#endif
