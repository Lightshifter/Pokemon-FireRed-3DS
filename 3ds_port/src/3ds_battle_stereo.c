#include <3ds.h>
#include <citro3d.h>
#include <citro2d.h>
#include <string.h>

/* Battle & title stereo (GPU-composited): render each active GBA layer ONCE per
 * frame into a single 512x512 VRAM atlas via DrawScanline, upload in one
 * display transfer, then composite both eyes on the GPU with per-eye horizontal
 * parallax offsets. Zero CPU eye compositing, zero new linear heap allocations. */
void DrawScanline(uint16_t *pixels, uint16_t vcount);

extern uint8_t gBattlerSpriteIds[];
extern uint8_t gHealthboxSpriteIds[];
extern uint8_t gBattlerPositions[];
extern void *gBattleSpritesDataPtr;
extern uint16_t gPortUiLayers;

#define W 240
#define H 160
#define ATLAS 512
#define BADGE_W 30
#define BADGE_H 18
#define BADGE_Y 480

static C3D_Tex sAtlas;
static bool sReady, sFailed;
static unsigned sBattleMask;
static unsigned sTitleMask;
static float sTitleSlider;
static uint16_t sBadgeBuf[BADGE_H * BADGE_W];
static bool sBadgeBuilt;

extern unsigned char REG_BASE[];
static volatile uint16_t *const dispcnt = (volatile uint16_t *)REG_BASE;
extern unsigned char OAM[];
static volatile uint16_t *const oam = (volatile uint16_t *)OAM;

static const uint16_t sSlotX[6] = { 0, 256, 0, 256, 0, 256 };
static const uint16_t sSlotY[6] = { 0, 0, 160, 160, 320, 320 };

static Tex3DS_SubTexture SubRect(int ax, int ay, int w, int h)
{
    return (Tex3DS_SubTexture){
        (u16)w, (u16)h,
        ax / (float)ATLAS,
        1.0f - ay / (float)ATLAS,
        (ax + w) / (float)ATLAS,
        1.0f - (ay + h) / (float)ATLAS
    };
}

static bool Init(void)
{
    if (sReady) return true;
    if (sFailed) return false;
    if (!C3D_TexInitVRAM(&sAtlas, ATLAS, ATLAS, GPU_RGBA5551)
        && !C3D_TexInit(&sAtlas, ATLAS, ATLAS, GPU_RGBA5551))
    {
        sFailed = true;
        return false;
    }
    C3D_TexSetFilter(&sAtlas, GPU_NEAREST, GPU_NEAREST);
    sReady = true;
    return true;
}

static inline uint16_t To5551(uint16_t c)
{
    if (!(c & 0x8000))
        return 0;
    return (uint16_t)(((c & 31) << 11) | (((c >> 5) & 31) << 6) | (((c >> 10) & 31) << 1) | 1);
}

static void UploadAtlas(uint16_t *lin)
{
    GSPGPU_FlushDataCache(lin, ATLAS * ATLAS * sizeof(uint16_t));
    C3D_SyncDisplayTransfer((u32 *)lin, GX_BUFFER_DIM(ATLAS, ATLAS),
                            (u32 *)sAtlas.data, GX_BUFFER_DIM(ATLAS, ATLAS),
                            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                            GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB5A1) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB5A1) |
                            GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0x4, 1u << 16);
}

static int SpriteGroup(int id)
{
    int b;
    unsigned char *base, *boxes;
    for (b = 0; b < 4; ++b)
        if (gHealthboxSpriteIds[b] == id)
            return 3;
    for (b = 0; b < 4; ++b)
        if (gBattlerSpriteIds[b] == id)
            return (gBattlerPositions[b] & 1) ? 0 : 1;
    base = (unsigned char *)gBattleSpritesDataPtr;
    if (base)
    {
        boxes = *(unsigned char **)(base + 4);
        if (boxes)
            for (b = 0; b < 4; ++b)
                if (boxes[b * 10 + 7] == id)
                    return (gBattlerPositions[b] & 1) ? 0 : 1;
    }
    return 2;
}

static int HideOthers(int group, uint16_t *saved)
{
    int i, visible = 0;
    for (i = 0; i < 128; ++i)
    {
        uint16_t a0 = oam[i * 4];
        saved[i] = a0;
        if (SpriteGroup(i) != group)
        {
            if (a0 & 0x100)
                oam[i * 4] = (a0 & ~0x0C00) | 0x0800;
            else
                oam[i * 4] = a0 | 0x0200;
        }
        else if ((a0 & 0x300) != 0x200)
        {
            visible = 1;
        }
    }
    return visible;
}

static void RestoreOam(const uint16_t *saved)
{
    int i;
    for (i = 0; i < 128; ++i)
        oam[i * 4] = saved[i];
}

static int RenderSlot(int slot, uint16_t *lin, uint16_t layers, int group, uint16_t *sampleOut)
{
    uint16_t savedDisp = *dispcnt;
    uint16_t active = savedDisp & layers;
    uint16_t savedOam[128];
    uint16_t line[W];
    int x, y;
    int ax = sSlotX[slot], ay = sSlotY[slot];

    if (!active)
        return 0;
    if (group >= 0 && !HideOthers(group, savedOam))
    {
        RestoreOam(savedOam);
        return 0;
    }
    *dispcnt = (savedDisp & ~0x1F00) | active;
    for (y = 0; y < H; ++y)
    {
        uint16_t *dst = lin + (ay + y) * ATLAS + ax;
        memset(line, 0, sizeof(line));
        DrawScanline(line, (uint16_t)y);
        if (sampleOut && y == 40)
            *sampleOut = line[200];
        for (x = 0; x < W; ++x)
            dst[x] = To5551(line[x]);
    }
    *dispcnt = savedDisp;
    if (group >= 0)
        RestoreOam(savedOam);
    return 1;
}

/* shifts in GBA pixels at full slider: + shifts right in left eye (near),
 * - shifts left in left eye (far). Right eye uses opposite sign. */
static const float sBattleDepth[6] = { -3.0f, -1.5f, 1.5f, -0.5f, 2.5f, 2.5f };

bool CtrBattleStereo_Prepare(float slider, uint16_t *lin)
{
    int g;
    sBattleMask = 0;
    if (slider <= 0.02f || !lin || !Init())
        return false;

    /* Slot 0: far UI BG1|BG2 only (BG3 is the 2D battle scenery replaced by the voxel world) */
    if (RenderSlot(0, lin, gPortUiLayers & 0x0600, -1, NULL))
        sBattleMask |= 1u << 0;
    /* Slots 1..4: OBJ groups 0..3 (skipping empty groups) */
    for (g = 0; g < 4; ++g)
        if (RenderSlot(1 + g, lin, 0x1000, g, NULL))
            sBattleMask |= 1u << (1 + g);
    /* Slot 5: message box BG0 */
    if (RenderSlot(5, lin, gPortUiLayers & 0x0100, -1, NULL))
        sBattleMask |= 1u << 5;

    if (!sBattleMask)
        return false;
    UploadAtlas(lin);
    return true;
}

static void DrawSlot(int slot, float x, float y, float sx2, float sy2, const C2D_ImageTint *tint)
{
    Tex3DS_SubTexture sub = SubRect(sSlotX[slot], sSlotY[slot], W, H);
    C2D_Image img = { &sAtlas, &sub };
    C2D_DrawImageAt(img, x, y, 0.5f, tint, sx2, sy2);
}

void CtrBattleStereo_DrawUi(int eye, int stereo, int battle, float slider, const C2D_Image *ui, uint16_t *lin, float x, float sx, float sy)
{
    static int ready;
    if (eye == 0)
        ready = stereo && battle && CtrBattleStereo_Prepare(slider, lin);
    if (ready)
    {
        float sx2 = sx * 2.0f, sy2 = sy * 2.0f;
        float dir = eye ? -1.0f : 1.0f;
        int s;
        for (s = 0; s < 6; ++s)
        {
            if (!(sBattleMask & (1u << s)))
                continue;
            float dx = (int)(sBattleDepth[s] * dir * slider) * sx2;
            DrawSlot(s, x + dx, 0.0f, sx2, sy2, NULL);
        }
    }
    else
    {
        C2D_DrawImageAt(*ui, x, 0.0f, 0.5f, NULL, sx, sy);
    }
}

/*
 * Held screen fade. Whiteout and some warp holds fill the faded palette with
 * black (palette_bg_faded_fill_black) while gPaletteFade is idle, so
 * VoxelWorld_ScreenFade used to ignore them. BG palettes 14 and 15 are skipped
 * because the whiteout text loads its colours into palette 15.
 */
extern unsigned short gPlttBufferUnfaded[];

bool CtrFade_HeldScreen(float *amount, float rgb[3])
{
    extern unsigned char PLTT[];
    const unsigned short *bg = (const unsigned short *)PLTT;
    unsigned black = 0, white = 0, coloured = 0, notwhite = 0;
    unsigned n = 14 * 16;

    for (unsigned i = 0; i < n; ++i)
    {
        unsigned short c = bg[i] & 0x7FFF;
        unsigned short u = gPlttBufferUnfaded[i] & 0x7FFF;
        if (c == 0) black++;
        else if (c == 0x7FFF) white++;
        if (u != 0) coloured++;
        if (u != 0x7FFF) notwhite++;
    }
    if (coloured != 0 && black == n)
    {
        *amount = 1.0f;
        rgb[0] = rgb[1] = rgb[2] = 0.0f;
        return true;
    }
    if (notwhite != 0 && white == n)
    {
        *amount = 1.0f;
        rgb[0] = rgb[1] = rgb[2] = 1.0f;
        return true;
    }
    return false;
}

#ifndef CTR_TITLE_3D_BADGE
#define CTR_TITLE_3D_BADGE 1
#endif

extern void CB2_TitleScreenRun(void);
extern void CB2_InitTitleScreen(void);
extern struct Main { void *callback1; void *callback2; } gMain;

static int TitleActive(void)
{
    return gMain.callback2 == (void *)CB2_TitleScreenRun
        || gMain.callback2 == (void *)CB2_InitTitleScreen;
}

/* Steady credit beneath PRESS START, left of Charizard. The bitmap uses the
 * title's pixel font and the unchanged copyright glyph from its artwork. */
/* CREDIT_BITMAP_BEGIN */
#define CREDIT_X 8
#define CREDIT_Y 140
#define CREDIT_W 139
#define CREDIT_STRIDE 18
static const uint8_t sCreditRows[] = {
    0xc3, 0xbe, 0xed, 0x7d, 0xdb, 0xbe, 0xf7, 0x3d, 0x7c, 0x0f, 0xdf, 0xf7, 0x4c, 0xfc, 0xf1, 0x7d, 0xdf, 0x07,
    0xc3, 0x86, 0xcd, 0x0c, 0xdb, 0x06, 0x33, 0x6c, 0x60, 0x1b, 0xc3, 0xb6, 0x2d, 0x04, 0x81, 0x6d, 0x18, 0x06,
    0xc3, 0xb6, 0xcf, 0x7c, 0xdf, 0x1e, 0xf3, 0x3c, 0x78, 0x1b, 0xcf, 0xf6, 0x3c, 0xf4, 0xf1, 0x6d, 0x1f, 0x03,
    0xc3, 0xb6, 0xcd, 0x60, 0xdb, 0x06, 0x33, 0x2c, 0x60, 0x1b, 0xc3, 0xb6, 0x2c, 0x04, 0x31, 0x6c, 0x03, 0x03,
    0xdf, 0xbe, 0xcd, 0x7c, 0xdb, 0x06, 0xf3, 0x6d, 0x7c, 0x0f, 0xc3, 0xb7, 0x4d, 0xfc, 0xf1, 0x7d, 0x1f, 0x03
};
/* CREDIT_BITMAP_END */

__attribute__((noinline)) void CtrTitleCredit(uint16_t *dst, int flat)
{
    if (!TitleActive())
        return;
    uint16_t d = *dispcnt;
    const volatile uint16_t *reg = (const volatile uint16_t *)REG_BASE;
    extern unsigned char PLTT[];
    const uint16_t *palette = (const uint16_t *)PLTT;
    if ((d & 0x0587) != 0x0500 || reg[0x18 / 2] || reg[0x1A / 2])
        return;
    dst += flat ? CREDIT_Y * 2 * ATLAS + CREDIT_X * 2 : CREDIT_Y * ATLAS + 256 + CREDIT_X;
    for (int y = 0; y < 5; ++y)
    {
        uint16_t c = palette[240 + (y < 2 ? 10 : y == 2 ? 9 : 8)] | 0x8000;
        uint16_t colour = To5551(c);
        if (flat)
        {
            unsigned g = (c >> 5) & 31;
            colour = (uint16_t)(((c & 31) << 11) | (((g << 1) | (g >> 4)) << 5) | ((c >> 10) & 31));
        }
        for (int x = 0; x < CREDIT_W; ++x)
            if (sCreditRows[y * CREDIT_STRIDE + (x >> 3)] & (1 << (x & 7)))
            {
                if (flat)
                {
                    dst[x * 2] = dst[x * 2 + 1] = colour;
                    dst[ATLAS + x * 2] = dst[ATLAS + x * 2 + 1] = colour;
                }
                else
                    dst[x] = colour;
            }
        dst += flat ? ATLAS * 2 : ATLAS;
    }
}


static void HideObjExceptWindow(uint16_t *saved, int keepWindow)
{
    int i;
    for (i = 0; i < 128; ++i)
    {
        uint16_t a0 = oam[i * 4];
        int window = ((a0 >> 10) & 3) == 2;
        saved[i] = a0;
        if (keepWindow ? !window : window)
        {
            if (a0 & 0x100)
                oam[i * 4] = (a0 & ~0x0C00) | 0x0800;
            else
                oam[i * 4] = a0 | 0x0200;
        }
    }
}

static int RenderTitleSlotObj(int slot, uint16_t *lin, int keepWindow, uint16_t layers)
{
    uint16_t savedDisp = *dispcnt;
    uint16_t active = savedDisp & layers;
    uint16_t savedOam[128];
    uint16_t line[W];
    int x, y;
    int ax = sSlotX[slot], ay = sSlotY[slot];

    if (!active)
        return 0;
    HideObjExceptWindow(savedOam, keepWindow);
    *dispcnt = (savedDisp & ~0x1F00) | active;
    for (y = 0; y < H; ++y)
    {
        uint16_t *dst = lin + (ay + y) * ATLAS + ax;
        memset(line, 0, sizeof(line));
        DrawScanline(line, (uint16_t)y);
        for (x = 0; x < W; ++x)
            dst[x] = To5551(line[x]);
    }
    *dispcnt = savedDisp;
    RestoreOam(savedOam);
    return 1;
}

#if CTR_TITLE_3D_BADGE
/* Bold 2x-scaled 5x7 glyphs (26x14 fill + 2px blue outline = 30x18 GBA px). */
static const uint8_t sGlyph3[7] = { 0x1E, 0x1F, 0x03, 0x0E, 0x03, 0x1F, 0x1E };
static const uint8_t sGlyphD[7] = { 0x1E, 0x1F, 0x1B, 0x1B, 0x1B, 0x1F, 0x1E };

static int BadgeInk(int x, int y)
{
    int gx = x >> 1, gy = y >> 1;
    if (x < 0 || y < 0 || gy >= 7) return 0;
    if (gx < 5)
        return (sGlyph3[gy] >> (4 - gx)) & 1;
    if (gx >= 6 && gx < 11)
        return (sGlyphD[gy] >> (4 - (gx - 6))) & 1;
    return 0;
}

static uint16_t Rgb5551(int r, int g, int b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | 1);
}

static void BuildBadge(void)
{
    int x, y, dx, dy;
    uint16_t hi = Rgb5551(255, 248, 128);
    uint16_t fill = Rgb5551(255, 214, 24);
    uint16_t line = Rgb5551(32, 64, 192);
    for (y = 0; y < BADGE_H; ++y)
        for (x = 0; x < BADGE_W; ++x)
        {
            int bx = x - 2, by = y - 2;
            uint16_t c = 0;
            if (BadgeInk(bx, by))
                c = by < 3 ? hi : fill;
            else
            {
                int edge = 0;
                for (dy = -2; dy <= 2 && !edge; ++dy)
                    for (dx = -2; dx <= 2; ++dx)
                        if (dx * dx + dy * dy <= 5 && BadgeInk(bx + dx, by + dy))
                            edge = 1;
                if (edge)
                    c = line;
            }
            sBadgeBuf[y * BADGE_W + x] = c;
        }
    sBadgeBuilt = true;
}
#endif

bool CtrTitleStereo_Prepare(float slider, uint16_t *lin)
{
    uint16_t sky = 0;
    sTitleMask = 0;
    sTitleSlider = slider;
    if (slider <= 0.02f || !lin || !TitleActive() || !Init())
        return false;
    if ((*dispcnt & 7) != 0 || (*dispcnt & 0x0F00) == 0)
        return false;

    /* Slot 0: BG3 sky */
    if (RenderSlot(0, lin, 0x0800, -1, &sky))
        sTitleMask |= 1u << 0;
    /* Slot 1: BG2 bars, copyright, PRESS START */
    if (RenderSlot(1, lin, 0x0400, -1, NULL))
    {
        CtrTitleCredit(lin, 0);
        sTitleMask |= 1u << 1;
    }
    /* Slot 2: OBJ non-window flames */
    if (RenderTitleSlotObj(2, lin, 0, 0x1000))
        sTitleMask |= 1u << 2;
    /* Slot 3: BG1 Charizard */
    if (RenderSlot(3, lin, 0x0200, -1, NULL))
        sTitleMask |= 1u << 3;
    /* Slot 4: BG0 + OBJWIN (Pokemon logo with shine sweep + FIRERED VERSION).
     * Keeping DISPCNT_OBJ_ON with only ST_OAM_OBJ_WINDOW sprites preserves
     * OBJWIN masking so BLDCNT_EFFECT_LIGHTEN only lights the shine sweep
     * instead of turning all of BG0 / FIRERED VERSION solid white. */
    if (RenderTitleSlotObj(4, lin, 1, 0x1100))
        sTitleMask |= 1u << 4;

#if CTR_TITLE_3D_BADGE
    {
        int sr = sky & 31, sg = (sky >> 5) & 31, sb = (sky >> 10) & 31;
        if (sr + sg + sb >= 8)
        {
            int y;
            if (!sBadgeBuilt)
                BuildBadge();
            for (y = 0; y < BADGE_H; ++y)
                memcpy(lin + (BADGE_Y + y) * ATLAS, sBadgeBuf + y * BADGE_W, BADGE_W * sizeof(uint16_t));
            sTitleMask |= 1u << 5;
        }
    }
#endif

    if (!sTitleMask)
        return false;
    UploadAtlas(lin);
    return true;
}

int CtrTitleStereo_Wanted(float slider)
{
    return slider > 0.02f && TitleActive();
}

void CtrTitleStereo_DrawBoth(int ready, const C2D_Image *image, C3D_RenderTarget *left, C3D_RenderTarget *right, float x, float sx, float sy)
{
    int eye;
    float sx2 = sx * 2.0f, sy2 = sy * 2.0f;
    C2D_ImageTint dark;
    C2D_PlainImageTint(&dark, C2D_Color32(12, 20, 64, 255), 0.65f);

    C2D_Prepare();
    for (eye = 0; eye < 2; ++eye)
    {
        C3D_RenderTarget *target = eye ? right : left;
        if (eye)
            C2D_TargetClear(target, C2D_Color32(0, 0, 0, 255));
        C2D_SceneBegin(target);
        if (ready)
        {
            float dir = eye ? -1.0f : 1.0f;
            float s = sTitleSlider;
            /* Slot 0: sky (unshifted base fills the 4px edge gap seamlessly) */
            if (sTitleMask & (1u << 0))
            {
                DrawSlot(0, x, 0.0f, sx2, sy2, NULL);
                DrawSlot(0, x + (int)(-4.0f * dir * s) * sx2, 0.0f, sx2, sy2, NULL);
            }
            /* Slot 1: bars, copyright, PRESS START at screen plane */
            if (sTitleMask & (1u << 1))
                DrawSlot(1, x, 0.0f, sx2, sy2, NULL);
            /* Slot 2: flames */
            if (sTitleMask & (1u << 2))
                DrawSlot(2, x + (int)(-1.6f * dir * s) * sx2, 0.0f, sx2, sy2, NULL);
            /* Slot 3: Charizard */
            if (sTitleMask & (1u << 3))
                DrawSlot(3, x + (int)(1.0f * dir * s) * sx2, 0.0f, sx2, sy2, NULL);
            /* Slot 4: FIRERED VERSION (y >= 59) + Pokemon logo (y < 59) with aligned GPU extrusion */
            if (sTitleMask & (1u << 4))
            {
                Tex3DS_SubTexture verSub = SubRect(sSlotX[4], sSlotY[4] + 59, W, H - 59);
                Tex3DS_SubTexture logoSub = SubRect(sSlotX[4], sSlotY[4], W, 59);
                C2D_Image verImg = { &sAtlas, &verSub };
                C2D_Image logoImg = { &sAtlas, &logoSub };

                C2D_DrawImageAt(verImg, x + (int)(2.4f * dir * s) * sx2, 59.0f * sy2, 0.5f, NULL, sx2, sy2);
                C2D_DrawImageAt(logoImg, x + (int)(2.6f * dir * s) * sx2, 0.0f, 0.5f, &dark, sx2, sy2);
                C2D_DrawImageAt(logoImg, x + (int)(3.1f * dir * s) * sx2, 0.0f, 0.5f, &dark, sx2, sy2);
                C2D_DrawImageAt(logoImg, x + (int)(3.6f * dir * s) * sx2, 0.0f, 0.5f, NULL, sx2, sy2);
            }
#if CTR_TITLE_3D_BADGE
            /* Bold yellow/blue extruded 3D badge in free cyan sky right of logo */
            if (sTitleMask & (1u << 5))
            {
                Tex3DS_SubTexture bSub = SubRect(0, BADGE_Y, BADGE_W, BADGE_H);
                C2D_Image bImg = { &sAtlas, &bSub };
                float by = 30.0f * sy2;
                C2D_DrawImageAt(bImg, x + (188 + (int)(3.4f * dir * s)) * sx2, by, 0.5f, &dark, sx2, sy2);
                C2D_DrawImageAt(bImg, x + (188 + (int)(4.0f * dir * s)) * sx2, by, 0.5f, &dark, sx2, sy2);
                C2D_DrawImageAt(bImg, x + (188 + (int)(4.6f * dir * s)) * sx2, by, 0.5f, NULL, sx2, sy2);
            }
#endif
        }
        else
        {
            C2D_DrawImageAt(*image, x, 0.0f, 0.5f, NULL, sx, sy);
        }
        C3D_FrameSplit(0);
    }
}
