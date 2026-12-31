#include <3ds.h>
#include <stdlib.h>
#include "3ds_battery.h"
#include "3ds_bottom.h"
#include "3ds_platform.h"

/* Shared Lightshifter BSS state (zero-initialized by crt0 at end of .bss). */
unsigned gLsSpeedToast;
void *gLsTopRight;
bool gLsStereo;
bool gLsVoxelStereo;
bool gLsSwallowY;
int gLsPlayerVertexCount;

#define BATTERY_POLL_INTERVAL_MS 30000u
#define BADGE_X 4
#define BADGE_Y 3
#define BADGE_MAX_W 44
#define BADGE_H 11

static bool sInitTried;
static bool sMcuOk;
static bool sPtmuOk;
static bool sValid;
static bool sCharging;
static uint8_t sPercent;
static uint64_t sNextPollMs;

/* 3x5 pixel bitmaps, row-major MSB-first (bits 14..0). */
static const uint16_t sDigitGlyph[10] = {
    0x7B6Fu, /* 0 */
    0x2492u, /* 1 */
    0x73E7u, /* 2 */
    0x73CFu, /* 3 */
    0x5BC9u, /* 4 */
    0x79CFu, /* 5 */
    0x79EFu, /* 6 */
    0x7249u, /* 7 */
    0x7BEFu, /* 8 */
    0x7BCFu, /* 9 */
};
/* 4x5 '%' glyph: 20 bits, row-major MSB-first (bits 19..0). */
static const uint32_t sPctGlyph = 0x9249Au; /* 1001 0010 0100 1001 -> clean 4x5 % */
/* 3x5 charging bolt glyph, row-major MSB-first (bits 14..0). */
static const uint16_t sBoltGlyph = 0x24F2u; /* .#. / .#. / ### / ..# / .#. */

static void BatteryExit(void)
{
    if (sPtmuOk)
    {
        ptmuExit();
        sPtmuOk = false;
    }
    if (sMcuOk)
    {
        mcuHwcExit();
        sMcuOk = false;
    }
}

static void BatteryInitOnce(void)
{
    if (sInitTried)
        return;
    sInitTried = true;
    if (R_SUCCEEDED(mcuHwcInit()))
    {
        sMcuOk = true;
        if (R_SUCCEEDED(ptmuInit()))
            sPtmuOk = true;
        atexit(BatteryExit);
    }
}

static void BatteryPollNow(void)
{
    uint8_t level = 0;
    uint8_t chg = 0;

    if (!sMcuOk)
    {
        sValid = false;
        return;
    }
    if (R_SUCCEEDED(MCUHWC_GetBatteryLevel(&level)))
    {
        if (level > 100)
            level = 100;
        sPercent = level;
        sValid = true;
    }
    else
    {
        sValid = false;
    }
    if (sPtmuOk && R_SUCCEEDED(PTMU_GetBatteryChargeState(&chg)))
        sCharging = (chg != 0);
    else
        sCharging = false;
}

static inline void PutPx(uint16_t *fb, int x, int y, uint16_t color)
{
    if ((unsigned)x < CTR_BOTTOM_WIDTH && (unsigned)y < CTR_BOTTOM_HEIGHT)
        fb[x * CTR_BOTTOM_HEIGHT + (CTR_BOTTOM_HEIGHT - 1 - y)] = color;
}

static void DrawGlyph3x5(uint16_t *fb, int x0, int y0, uint16_t bits, uint16_t color)
{
    for (int r = 0; r < 5; ++r)
        for (int c = 0; c < 3; ++c)
            if (bits & (1u << (14 - (r * 3 + c))))
                PutPx(fb, x0 + c, y0 + r, color);
}

static void DrawPct4x5(uint16_t *fb, int x0, int y0, uint16_t color)
{
    /* Crisp 4x5 '%' sign:
     * #..#
     * ..#.
     * .#..
     * .#..
     * #..#
     */
    static const uint8_t rows[5] = { 0x9, 0x2, 0x4, 0x4, 0x9 };
    (void)sPctGlyph;
    for (int r = 0; r < 5; ++r)
        for (int c = 0; c < 4; ++c)
            if (rows[r] & (1u << (3 - c)))
                PutPx(fb, x0 + c, y0 + r, color);
}

void CtrBattery_DrawOnBottom(uint16_t *fb)
{
    if (!fb)
        return;
    if (!sInitTried)
    {
        BatteryInitOnce();
        BatteryPollNow();
        sNextPollMs = CtrPlatform_Milliseconds() + BATTERY_POLL_INTERVAL_MS;
    }
    if (!sValid)
        return;

    /* Format digits for 0..100 */
    uint8_t d[3];
    int nd = 0;
    unsigned v = sPercent;
    if (v >= 100)
    {
        d[nd++] = 1;
        d[nd++] = 0;
        d[nd++] = 0;
    }
    else if (v >= 10)
    {
        d[nd++] = (uint8_t)(v / 10);
        d[nd++] = (uint8_t)(v % 10);
    }
    else
    {
        d[nd++] = (uint8_t)v;
    }

    int contentW = nd * 4 + 4 + (sCharging ? 5 : 0);
    int w = contentW + 6;
    if (w > BADGE_MAX_W)
        w = BADGE_MAX_W;

    const uint16_t bg = 0x10A2u;     /* dark slate */
    const uint16_t border = 0x39E7u; /* subtle grey */
    uint16_t fg = 0xEF7Du;           /* clean off-white */
    if (sPercent <= 10)
        fg = 0xF800u;                /* red */
    else if (sPercent <= 20)
        fg = 0xFD20u;                /* amber */
    else if (sCharging)
        fg = 0xC7F6u;                /* soft mint */

    /* Rounded-corner pill background */
    for (int y = 0; y < BADGE_H; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            bool corner = (y == 0 || y == BADGE_H - 1) && (x == 0 || x == w - 1);
            if (corner)
                continue;
            bool edge = (y == 0 || y == BADGE_H - 1 || x == 0 || x == w - 1);
            PutPx(fb, BADGE_X + x, BADGE_Y + y, edge ? border : bg);
        }
    }

    int cx = BADGE_X + 3;
    int cy = BADGE_Y + 3;
    if (sCharging)
    {
        DrawGlyph3x5(fb, cx, cy, sBoltGlyph, 0xFFE0u); /* bright yellow bolt */
        cx += 5;
    }
    for (int i = 0; i < nd; ++i)
    {
        DrawGlyph3x5(fb, cx, cy, sDigitGlyph[d[i]], fg);
        cx += 4;
    }
    DrawPct4x5(fb, cx, cy, fg);

    GSPGPU_FlushDataCache(fb + BADGE_X * CTR_BOTTOM_HEIGHT,
                          (u32)w * CTR_BOTTOM_HEIGHT * sizeof(u16));
}

void CtrBattery_Tick(void)
{
    uint64_t now = CtrPlatform_Milliseconds();

    if (!sInitTried)
    {
        BatteryInitOnce();
        BatteryPollNow();
        sNextPollMs = now + BATTERY_POLL_INTERVAL_MS;
    }
    else if (sMcuOk && now >= sNextPollMs)
    {
        sNextPollMs = now + BATTERY_POLL_INTERVAL_MS;
        BatteryPollNow();
    }
    else
    {
        return;
    }

    if (sValid && gfxGetScreenFormat(GFX_BOTTOM) == GSP_RGB565_OES)
    {
        uint16_t *fb = (uint16_t *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
        if (fb)
            CtrBattery_DrawOnBottom(fb);
    }
}

/*
 * Upstream v0.6.0 battle text: the move list is printed with
 * {COLOR_HIGHLIGHT_SHADOW 13 14 15}. Those colours live in the shared font
 * lookup table. If "What will X do?" is still printing in the message box
 * when FIGHT opens the move list, the rest of that sentence is drawn with
 * the move list's dark ink on gold (palette 0 index 14) instead of white on
 * blue. The move windows are off the top screen, so only the lookup table
 * matters. Put the message colours back after those prints.
 */
extern void __real_BattlePutTextOnWindow(const unsigned char *text, unsigned char windowId);
extern void GenerateFontHalfRowLookupTable(unsigned char fgColor, unsigned char bgColor, unsigned char shadowColor);

void __wrap_BattlePutTextOnWindow(const unsigned char *text, unsigned char windowId)
{
    unsigned char win = windowId & 0x3F;
    __real_BattlePutTextOnWindow(text, windowId);
    /* B_WIN_MOVE_NAME_1 .. B_WIN_PP_REMAINING */
    if (win >= 3 && win <= 9)
        GenerateFontHalfRowLookupTable(1, 15, 6);
}
