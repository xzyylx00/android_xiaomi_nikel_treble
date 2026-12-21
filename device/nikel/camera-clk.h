/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * CLK_CAM_* ids for the MT6797 camsys gate driver.  6.6's
 * dt-bindings/clock/mt6797-clk.h does not have them; the 7.4 reference adds
 * them together with drivers/clk/mediatek/clk-mt6797-cam.c.  Guarded so this
 * file can be dropped once the binding is upstream in our tree.
 */
#ifndef NIKEL_CAMERA_CLK_H
#define NIKEL_CAMERA_CLK_H

#include <dt-bindings/clock/mt6797-clk.h>

#ifndef CLK_CAM_LARB2
#define CLK_CAM_LARB2	0
#define CLK_CAM_CAMSYS	1
#define CLK_CAM_CAMTG	2
#define CLK_CAM_SENINF	3
#define CLK_CAM_CAMSV0	4
#define CLK_CAM_CAMSV1	5
#define CLK_CAM_CAMSV2	6
#define CLK_CAM_NR	7
#endif

#endif /* NIKEL_CAMERA_CLK_H */
