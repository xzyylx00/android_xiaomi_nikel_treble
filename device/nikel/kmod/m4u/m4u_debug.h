/*
 * Copyright (C) 2015 MediaTek Inc.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 */

#ifndef __M4U_DEBUG_H__
#define __M4U_DEBUG_H__

/*
 * 6.6: the 3.18 display self-test hooks (ddp_mem_test/__ddp_mem_test) were
 * weak symbols.  AArch64 accesses weak data/code through the GOT, and this
 * kernel's module loader has no R_AARCH64_ADR_GOT_PAGE support, so the
 * references are removed.  The debugfs test entry points remain, but the
 * display-engine R/W self test is not available in this port.
 */

#ifdef M4U_TEE_SERVICE_ENABLE
extern int m4u_sec_init(void);
extern int m4u_config_port_tee(M4U_PORT_STRUCT *pM4uPort);
#endif
#endif
