#include <3ds.h>
#include <stdlib.h>
#include <string.h>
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

static void LedOff(void);
static void DrawFps(uint16_t *fb);

static void BatteryExit(void)
{
    LedOff();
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
    {
        DrawFps(fb);
        return;
    }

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
    DrawFps(fb);
}

static void LedTick(void);
extern int CtrLedAlert_Tick(int catchBusy, int mcuOk);
static void FpsTick(void);

void CtrBattery_Tick(void)
{
    uint64_t now = CtrPlatform_Milliseconds();
    LedTick();
    FpsTick();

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



/* ---- Catch LED: right-hinge notification LED ---- */
#include <3ds/services/mcuhwc.h>

void __real_InitAndLaunchSpecialAnimation(unsigned char activeBattler, unsigned char atkBattler, unsigned char defBattler, unsigned char tableId);
void __real_PlaySE(unsigned short song);
extern void *gBattleSpritesDataPtr;
extern unsigned short gLastUsedItem;
extern unsigned char gMain[];
extern uint64_t CtrPlatform_FrameCount(void);

enum { LS_LED_IDLE, LS_LED_BREATHE, LS_LED_SOLID, LS_LED_FADE };

static aptHookCookie sLedApt;
static unsigned char sLedAptOn, sLedOwned, sLedMode, sLedBattler, sLedCase, sLedShake;
static unsigned short sLedItem;
static uint64_t sLedUntilMs;
static unsigned sFpsShown = 0xFFFFu;
static unsigned sFpsFrames;
static uint64_t sFpsMs;

/* item id -> rgb. 1 Master, 2 Ultra, 3 Great, 4 Poke, 5 Safari. */
static const unsigned char sLedRgb[6][3] = {
    {180, 180, 180},
    {170, 30, 220},
    {255, 210, 10},
    {20, 70, 255},
    {255, 30, 30},
    {70, 210, 60},
};

static void LedPattern(unsigned char r, unsigned char g, unsigned char b, int kind)
{
    MCU_InfoLedPattern p;
    int i;
    if (!sMcuOk)
        return;
    memset(&p, 0, sizeof(p));
    p.animation.ticksPerFrame = kind == 1 ? 14 : (kind == 2 ? 13 : 1);
    p.animation.frameTransitionDelay = kind == 1 ? 14 : 0;
    p.animation.numLastFrameRepeats = 0xFF;
    for (i = 0; i < 32; ++i)
    {
        unsigned char cr = r, cg = g, cb = b, level = 255;
        if (kind == 1)
        {
            int tri = i < 16 ? i : 31 - i;
            level = (unsigned char)(30 + tri * 225 / 15);
            if (sLedItem == 4 && i >= 16)
                cr = cg = cb = 255;
        }
        else if (kind == 2)
            level = (unsigned char)(255 - i * 255 / 31);
        p.redPattern[i] = (unsigned char)(cr * level / 255);
        p.greenPattern[i] = (unsigned char)(cg * level / 255);
        p.bluePattern[i] = (unsigned char)(cb * level / 255);
    }
    if (R_SUCCEEDED(MCUHWC_SetInfoLedPattern(&p)))
        sLedOwned = 1;
}

static void LedColour(unsigned char *r, unsigned char *g, unsigned char *b)
{
    unsigned id = sLedItem < 6 ? sLedItem : 0;
    *r = sLedRgb[id][0];
    *g = sLedRgb[id][1];
    *b = sLedRgb[id][2];
}

static void LedBreathe(void)
{
    unsigned char r, g, b;
    LedColour(&r, &g, &b);
    LedPattern(r, g, b, 1);
    sLedMode = LS_LED_BREATHE;
}

static void LedOff(void)
{
    if (sLedOwned && sMcuOk)
        LedPattern(0, 0, 0, 0);
    sLedOwned = 0;
    sLedMode = LS_LED_IDLE;
}

static int AnimActive(void)
{
    unsigned char *base = (unsigned char *)gBattleSpritesDataPtr;
    unsigned char *boxes;
    if (!base)
        return 0;
    boxes = *(unsigned char **)(base + 4);
    if (!boxes)
        return 0;
    return (boxes[sLedBattler * 10] & 0x40) != 0;
}

static void ReadCase(void)
{
    unsigned char *base = (unsigned char *)gBattleSpritesDataPtr;
    unsigned char *anim;
    if (!base)
        return;
    anim = *(unsigned char **)(base + 8);
    if (anim)
        sLedCase = anim[8];
}

static void LedApt(APT_HookType type, void *parameter)
{
    (void)parameter;
    if (type == APTHOOK_ONSUSPEND || type == APTHOOK_ONSLEEP || type == APTHOOK_ONEXIT)
        LedOff();
}

void __wrap_InitAndLaunchSpecialAnimation(unsigned char activeBattler, unsigned char atkBattler, unsigned char defBattler, unsigned char tableId)
{
    __real_InitAndLaunchSpecialAnimation(activeBattler, atkBattler, defBattler, tableId);
    if (tableId == 3)
    {
        BatteryInitOnce();
        sLedBattler = activeBattler;
        sLedItem = gLastUsedItem;
        ReadCase();
        CtrLedAlert_Tick(1, 0);
        LedBreathe();
    }
}

void __wrap_PlaySE(unsigned short song)
{
    __real_PlaySE(song);
    if (song == 23 && sLedMode == LS_LED_BREATHE)
        sLedShake = 1;
}

static void LedTick(void)
{
    uint64_t now = CtrPlatform_Milliseconds();
    if (!sLedAptOn)
    {
        aptHook(&sLedApt, LedApt, NULL);
        sLedAptOn = 1;
    }
    if (sLedMode == LS_LED_IDLE || sLedMode > LS_LED_FADE)
    {
        if (CtrLedAlert_Tick(0, sMcuOk))
        {
            sLedMode = LS_LED_FADE + 1;
            sLedOwned = 1;
        }
        else if (sLedMode != LS_LED_IDLE)
            sLedMode = LS_LED_IDLE;
        return;
    }
    if ((gMain[0x439] & 2) == 0)
    {
        if (sLedOwned || sLedMode != LS_LED_IDLE)
            LedOff();
        return;
    }
    if (sLedMode == LS_LED_BREATHE)
    {
        if (sLedShake)
        {
            sLedShake = 0;
            LedBreathe();
        }
        if (!AnimActive())
        {
            ReadCase();
            if (sLedCase == 4)
                LedPattern(0, 220, 40, 0);
            else
                LedPattern(230, 20, 20, 0);
            sLedMode = LS_LED_SOLID;
            sLedUntilMs = now + 3000;
        }
    }
    else if (sLedMode == LS_LED_SOLID && now >= sLedUntilMs)
    {
        if (sLedCase == 4)
            LedPattern(0, 220, 40, 2);
        else
            LedPattern(230, 20, 20, 2);
        sLedMode = LS_LED_FADE;
        sLedUntilMs = now + 800;
    }
    else if (sLedMode == LS_LED_FADE && now >= sLedUntilMs)
        LedOff();
}

static void FpsTick(void)
{
    uint64_t now = CtrPlatform_Milliseconds();
    unsigned frames = (unsigned)CtrPlatform_FrameCount();
    if (sFpsMs == 0)
    {
        sFpsMs = now;
        sFpsFrames = frames;
        return;
    }
    if (now - sFpsMs >= 1000)
    {
        unsigned fps = (unsigned)((frames - sFpsFrames) * 1000ull / (now - sFpsMs));
        if (fps > 99)
            fps = 99;
        sFpsFrames = frames;
        sFpsMs = now;
        if (fps != sFpsShown)
        {
            sFpsShown = fps;
            if (gfxGetScreenFormat(GFX_BOTTOM) == GSP_RGB565_OES)
            {
                uint16_t *fb = (uint16_t *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
                if (fb)
                    CtrBattery_DrawOnBottom(fb);
            }
        }
    }
}

/* 3x5 letters f, p, s */
static const uint16_t sFpsGlyph[3] = {
    0x29A4u,
    0x6BA4u,
    0x388Eu,
};

static void DrawFps(uint16_t *fb)
{
    const uint16_t bg = 0x10A2u, border = 0x39E7u, fg = 0xEF7Du;
    int y0 = BADGE_Y + BADGE_H + 2;
    int nd = sFpsShown >= 10 ? 2 : 1;
    int w = 6 + nd * 4 + 12;
    int x, y, cx;
    unsigned v = sFpsShown == 0xFFFFu ? 0 : sFpsShown;
    if (sFpsShown == 0xFFFFu)
        return;
    for (y = 0; y < BADGE_H; ++y)
        for (x = 0; x < w; ++x)
        {
            int corner = (y == 0 || y == BADGE_H - 1) && (x == 0 || x == w - 1);
            int edge = (y == 0 || y == BADGE_H - 1 || x == 0 || x == w - 1);
            if (!corner)
                PutPx(fb, BADGE_X + x, y0 + y, edge ? border : bg);
        }
    cx = BADGE_X + 3;
    if (nd == 2)
    {
        DrawGlyph3x5(fb, cx, y0 + 3, sDigitGlyph[v / 10], fg);
        cx += 4;
    }
    DrawGlyph3x5(fb, cx, y0 + 3, sDigitGlyph[v % 10], fg);
    cx += 4;
    for (x = 0; x < 3; ++x)
    {
        DrawGlyph3x5(fb, cx, y0 + 3, sFpsGlyph[x], fg);
        cx += 4;
    }
    GSPGPU_FlushDataCache(fb + BADGE_X * CTR_BOTTOM_HEIGHT, (u32)w * CTR_BOTTOM_HEIGHT * sizeof(u16));
}
