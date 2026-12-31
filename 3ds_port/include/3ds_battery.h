#ifndef CTR_BATTERY_H
#define CTR_BATTERY_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Bottom-screen battery percentage + charging indicator (MCUHWC + PTMU).
 * Refreshes every 30 s; hides itself gracefully if mcu::HWC is unavailable.
 */
void CtrBattery_Tick(void);
void CtrBattery_DrawOnBottom(uint16_t *fb);

/*
 * Shared Lightshifter zero-initialized state kept in build/3ds_battery.o
 * (placed at the end of .bss) so v0.6.0 game/engine ABI 0x51A2D0A9 stays exact.
 */
extern unsigned gLsSpeedToast;
extern void *gLsTopRight;
extern bool gLsStereo;
extern bool gLsVoxelStereo;
extern bool gLsSwallowY;

#endif
