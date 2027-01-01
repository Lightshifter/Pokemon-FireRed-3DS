#include <3ds.h>
#include <citro3d.h>
#include <citro2d.h>
#include <string.h>

/* Title stereo (GPU-composited) & battle UI overlay:
 * - On the title screen, render each active GBA layer ONCE per frame into a
 *   single 512x512 VRAM atlas via DrawScanline, upload in one transfer, and
 *   composite both eyes on the GPU (~59 FPS, zero new linear heap).
 * - In 3D battles, the voxel battle world already renders in full stereoscopic
 *   3D behind the UI; draw the port's already-uploaded 2x sharp-bilinear sUiTex
 *   cleanly on the screen plane (depth 0) so battle FPS stays at ~59 FPS and
 *   HP-box / message-box text stays razor-sharp with zero doubling. */
void DrawScanline(uint16_t *pixels, uint16_t vcount);

#define W 240
#define H 160
#define ATLAS 512
#define BADGE_W 30
#define BADGE_H 18
#define BADGE_Y 480

static C3D_Tex sAtlas;
static bool sReady, sFailed;
static unsigned sTitleMask;
static float sTitleSlider;
static uint16_t sBadgeBuf[BADGE_H * BADGE_W];
static bool sBadgeBuilt;

extern unsigned char REG_BASE[];
static volatile uint16_t *const dispcnt = (volatile uint16_t *)REG_BASE;
extern unsigned char OAM[];
static volatile uint16_t *const oam = (volatile uint16_t *)OAM;
extern unsigned char VRAM_[];
extern unsigned char PLTT[];
extern unsigned char gPortDrawLines[];
extern uint16_t *gPortUiPixels;
extern unsigned gLsSpeedToast;
extern u8 gBattlerSpriteIds[], gBattlerPositions[], gBattlersCount;
extern u8 gSprites[];
unsigned CtrVideo_ObjTile(unsigned base, unsigned x, unsigned y, unsigned width, bool color256, bool mapping1d);

typedef struct {
    u16 a0, a1, a2;
    s16 pa, pb, pc, pd;
    u8 depth;
} SprSnap;

static SprSnap sSpr[4];
static u16 sSparkle[24][3];
static u8 sSprCount, sSparkleCount, sSprMode, sWasBattle;
static const u8 sObjW[12] = { 8,16,32,64, 16,32,32,64, 8,8,16,32 };
static const u8 sObjH[12] = { 8,16,32,64, 8,8,16,32, 16,32,32,64 };

static const uint16_t sSlotX[6] = { 0, 256, 0, 256, 0, 256 };
static const uint16_t sSlotY[6] = { 0, 0, 160, 160, 320, 320 };

__attribute__((noinline)) static Tex3DS_SubTexture SubRect(int ax, int ay, int w, int h)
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

__attribute__((noinline)) static void UploadStrip(uint16_t *lin, int rows)
{
    GSPGPU_FlushDataCache(lin, (u32)ATLAS * (u32)rows * sizeof(uint16_t));
    C3D_SyncDisplayTransfer((u32 *)lin, GX_BUFFER_DIM(ATLAS, rows),
                            (u32 *)sAtlas.data, GX_BUFFER_DIM(ATLAS, rows),
                            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                            GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB5A1) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB5A1) |
                            GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0x4, 1u << 16);
}

#define UploadAtlas(lin) UploadStrip((lin), ATLAS)

static void RestoreOam(const uint16_t *saved)
{
    int i;
    for (i = 0; i < 128; ++i)
        oam[i * 4] = saved[i];
}

static int RenderSlot(int slot, uint16_t *lin, uint16_t layers, uint16_t *sampleOut)
{
    uint16_t savedDisp = *dispcnt;
    uint16_t active = savedDisp & layers;
    uint16_t line[W];
    int x, y;
    int ax = sSlotX[slot], ay = sSlotY[slot];

    if (!active)
        return 0;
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
    return 1;
}

#define PK(a,b) ((u32)(a) | ((u32)(b) << 16))
__attribute__((noinline)) static void DrawSub(C3D_Tex *tex, u32 xy, u32 wh, const C2D_ImageTint *tint, float x, float y, float sx, float sy)
{
    Tex3DS_SubTexture sub = SubRect((int)(xy & 0xFFFFu), (int)(xy >> 16), (int)(wh & 0xFFFFu), (int)(wh >> 16));
    C2D_Image img = { tex, &sub };
    C2D_DrawImageAt(img, x, y, 0.5f, tint, sx, sy);
}

#define DrawSlot(slot, x, y, sx2, sy2, tint) DrawSub(&sAtlas, PK(sSlotX[slot], sSlotY[slot]), PK(W, H), tint, x, y, sx2, sy2)

__attribute__((noinline)) static void SprGeom(const SprSnap *sp, int g[6])
{
    int aff = (sp->a0 >> 8) & 3;
    int idx = ((sp->a0 >> 14) & 3) * 4 + ((sp->a1 >> 14) & 3);
    int x = sp->a1 & 0x1FF, y = sp->a0 & 0xFF;
    g[0] = x >= 256 ? x - 512 : x;
    g[1] = y >= 160 ? y - 256 : y;
    g[2] = sObjW[idx];
    g[3] = sObjH[idx];
    g[4] = (aff == 3) ? (g[2] * 2) : g[2];
    g[5] = (aff == 3) ? (g[3] * 2) : g[3];
}

__attribute__((noinline)) static void DecodeOneOam(const SprSnap *sp, uint16_t *dst, int toScreen, int clipTop, int clipBot)
{
    const u8 *objVram = VRAM_ + 0x10000;
    const u16 *objPltt = (const u16 *)(PLTT + 0x200);
    bool mapping1d = (*dispcnt & 0x40) != 0;
    unsigned tileBase = sp->a2 & 0x3FFu, palBase = (sp->a2 >> 12) * 16u;
    int aff = (sp->a0 >> 8) & 3;
    int g[6], py, px, dbl;


    SprGeom(sp, g);
    dbl = (!toScreen && g[4] <= 64 && g[5] <= 64);

    for (py = 0; py < g[5]; ++py)
    {
        int dy = g[1] + py;
        int okY = (dy >= clipTop && dy < clipBot);
        u16 *outRow = dst + (dbl ? py * 2 : py) * ATLAS;
        if (toScreen && !okY) continue;
        for (px = 0; px < g[4]; ++px)
        {
            u16 out = 0;
            if (okY)
            {
                int tx, ty;
                if (aff & 1)
                {
                    int ox = px - (g[4] >> 1), oy = py - (g[5] >> 1);
                    tx = ((sp->pa * ox + sp->pb * oy) >> 8) + (g[2] >> 1);
                    ty = ((sp->pc * ox + sp->pd * oy) >> 8) + (g[3] >> 1);
                }
                else
                {
                    tx = (sp->a1 & 0x1000) ? (g[2] - 1 - px) : px;
                    ty = (sp->a1 & 0x2000) ? (g[3] - 1 - py) : py;
                }
                if ((unsigned)tx < (unsigned)g[2] && (unsigned)ty < (unsigned)g[3])
                {
                    unsigned tile = CtrVideo_ObjTile(tileBase, (unsigned)tx >> 3, (unsigned)ty >> 3, (unsigned)g[2], false, mapping1d);
                    u8 b = objVram[tile * 32 + (ty & 7) * 4 + ((tx & 7) >> 1)];
                    u8 ci = (tx & 1) ? (b >> 4) : (b & 15);
                    if (ci)
                        out = To5551(objPltt[palBase + ci] | 0x8000u);
                }
            }
            if (toScreen)
            {
                int dx = g[0] + px;
                if (out && (unsigned)dx < W)
                    dst[dy * ATLAS + dx] = out;
            }
            else if (dbl)
                outRow[px * 2] = outRow[px * 2 + 1] = outRow[ATLAS + px * 2] = outRow[ATLAS + px * 2 + 1] = out;
            else
                outRow[px] = out;
        }
    }
}

__attribute__((noinline)) static void DrawSprQuads(int eye, float slider, float x, float sx, float sy)
{
    int i;
    float dir = eye ? -1.0f : 1.0f;
    float sx2 = sx * 2.0f, sy2 = sy * 2.0f;
    for (i = 0; i < sSprCount; ++i)
    {
        int g[6], dbl, sh;
        SprGeom(&sSpr[i], g);
        dbl = (g[4] <= 64 && g[5] <= 64);
        sh = (int)(sSpr[i].depth * slider + 0.5f);
        DrawSub(&sAtlas, PK(i * 128, 0), PK(dbl ? g[4] * 2 : g[4], dbl ? g[5] * 2 : g[5]), NULL, x + (g[0] + sh * dir) * sx2, g[1] * sy2, dbl ? sx : sx2, dbl ? sy : sy2);
    }
}

void CtrBattleStereo_DrawUi(int eye, int stereo, int battle, float slider, const C2D_Image *ui, uint16_t *lin, float x, float sx, float sy)
{
    if (stereo && battle && slider > 0.02f && sSprMode == 1 && sSprCount > 0 && lin && Init())
    {
        if (eye == 0)
        {
            int i, ct = 0, cb = H;
            if ((*dispcnt & 0x2000) && !(*(const volatile u16 *)(REG_BASE + 0x4A) & 0x10))
            {
                u16 w0v = *(const volatile u16 *)(REG_BASE + 0x44);
                int t = w0v >> 8, b = w0v & 0xFF;
                if (t < b && b <= H) { ct = t; cb = b; }
            }
            for (i = 0; i < sSprCount; ++i)
                DecodeOneOam(&sSpr[i], lin + i * 128, 0, ct, cb);
            UploadStrip(lin, 128);
            C3D_TexSetFilter(&sAtlas, GPU_LINEAR, GPU_LINEAR);
        }
        DrawSprQuads(eye, slider, x, sx, sy);
    }
    C2D_DrawImageAt(*ui, x, 0.0f, 0.5f, NULL, sx, sy);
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

__attribute__((noinline)) static int EvoActive(void)
{
    u32 cb = *(const u32 *)0x0076bba4;
    return (cb == 0x001d3a48u || cb == 0x001d620cu) && (*(const u8 *const *)0x00742c38 != NULL);
}

bool CtrTitleStereo_Prepare(float slider, uint16_t *lin)
{
    uint16_t sky = 0;
    sTitleMask = 0;
    sTitleSlider = slider;
    if (slider <= 0.02f || !lin || !Init())
        return false;
    if (sSprMode == 2 && EvoActive())
    {
        int i;
        for (i = 0; i < sSprCount; ++i)
            DecodeOneOam(&sSpr[i], lin + i * 128, 0, 0, 112);
        if (sSparkleCount > 0)
        {
            memset(lin + 128 * ATLAS, 0, (size_t)112 * ATLAS * sizeof(uint16_t));
            for (i = 0; i < sSparkleCount; ++i)
            {
                SprSnap sp = { sSparkle[i][0], sSparkle[i][1], sSparkle[i][2], 0, 0, 0, 0, 0 };
                DecodeOneOam(&sp, lin + 128 * ATLAS, 1, 0, 112);
            }
        }
        UploadStrip(lin, sSparkleCount > 0 ? 240 : 128);
        C3D_TexSetFilter(&sAtlas, GPU_LINEAR, GPU_LINEAR);
        return true;
    }
    if (!TitleActive())
        return false;
    C3D_TexSetFilter(&sAtlas, GPU_NEAREST, GPU_NEAREST);
    if ((*dispcnt & 7) != 0 || (*dispcnt & 0x0F00) == 0)
        return false;

    /* Slot 0: BG3 sky */
    if (RenderSlot(0, lin, 0x0800, &sky))
        sTitleMask |= 1u << 0;
    /* Slot 1: BG2 bars, copyright, PRESS START */
    if (RenderSlot(1, lin, 0x0400, NULL))
    {
        CtrTitleCredit(lin, 0);
        sTitleMask |= 1u << 1;
    }
    /* Slot 2: OBJ non-window flames */
    if (RenderTitleSlotObj(2, lin, 0, 0x1000))
        sTitleMask |= 1u << 2;
    /* Slot 3: BG1 Charizard */
    if (RenderSlot(3, lin, 0x0200, NULL))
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
    return slider > 0.02f && (TitleActive() || (sSprMode == 2 && EvoActive()));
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
        if (ready && sSprMode == 2 && EvoActive())
        {
            float dir = eye ? -1.0f : 1.0f;
            float sl = sTitleSlider;
            int back = (int)(2.0f * sl + 0.5f);
            DrawSub(image->tex, PK(0, 0), PK(480, 224), NULL, x, 0.0f, sx, sy);
            DrawSub(image->tex, PK(0, 0), PK(480, 224), NULL, x + (-back * dir) * sx2, 0.0f, sx, sy);
            if (sSparkleCount > 0)
                DrawSub(&sAtlas, PK(0, 128), PK(W, 112), NULL, x + ((int)(1.0f * sl + 0.5f) * dir) * sx2, 0.0f, sx2, sy2);
            DrawSprQuads(eye, sl, x, sx, sy);
            DrawSub(image->tex, PK(0, 224), PK(480, 96), NULL, x, 112.0f * sy2, sx, sy);
        }
        else if (ready)
        {
            float dir = eye ? -1.0f : 1.0f;
            float s = sTitleSlider;
            {
                static const float kSlotD[4] = { -4.0f, 0.0f, -1.6f, 1.0f };
                int slt;
                for (slt = 0; slt < 4; ++slt)
                    if (sTitleMask & (1u << slt))
                    {
                        if (slt == 0) DrawSlot(0, x, 0.0f, sx2, sy2, NULL);
                        DrawSlot(slt, x + (int)(kSlotD[slt] * dir * s) * sx2, 0.0f, sx2, sy2, NULL);
                    }
            }
            /* Slot 4: FIRERED VERSION (y >= 59) + Pokemon logo (y < 59) with aligned GPU extrusion */
            if (sTitleMask & (1u << 4))
            {
                DrawSub(&sAtlas, PK(sSlotX[4], sSlotY[4] + 59), PK(W, H - 59), NULL, x + (int)(2.4f * dir * s) * sx2, 59.0f * sy2, sx2, sy2);
                for (int k = 0; k < 3; ++k)
                    DrawSub(&sAtlas, PK(sSlotX[4], sSlotY[4]), PK(W, 59), k < 2 ? &dark : NULL, x + (int)((2.6f + 0.5f * k) * dir * s) * sx2, 0.0f, sx2, sy2);
            }
#if CTR_TITLE_3D_BADGE
            /* Bold yellow/blue extruded 3D badge in free cyan sky right of logo */
            if (sTitleMask & (1u << 5))
            {
                float by = 30.0f * sy2;
                for (int k = 0; k < 3; ++k)
                    DrawSub(&sAtlas, PK(0, BADGE_Y), PK(BADGE_W, BADGE_H), k < 2 ? &dark : NULL, x + (188 + (int)((3.4f + 0.6f * k) * dir * s)) * sx2, by, sx2, sy2);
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

static void HideSpriteOam(u8 id, u8 depth, u8 *hidIdx, u16 *hidA0, int *hidCount)
{
    const u8 *sp;
    const u16 *so;
    u16 f, a0, a1, a2;
    int k, aff;
    if (id >= 64 || sSprCount >= 4) return;
    sp = gSprites + id * 0x44;
    f = *(const u16 *)(sp + 0x3e);
    if (!(f & 1) || (f & 4)) return;
    so = (const u16 *)sp;
    a0 = so[0]; a1 = so[1]; a2 = so[2];
    aff = (a0 >> 8) & 3;
    if (aff == 2 || ((a0 >> 10) & 3) == 2 || (a0 >> 14) == 3 || (a0 & 0x2000)) return;
    for (k = 0; k < 128; ++k)
    {
        if (oam[k * 4] == a0 && oam[k * 4 + 1] == a1 && oam[k * 4 + 2] == a2)
        {
            SprSnap *sn = &sSpr[sSprCount++];
            sn->a0 = a0; sn->a1 = a1; sn->a2 = a2; sn->depth = depth;
            if (aff & 1)
            {
                int mat = (a1 >> 9) & 31;
                sn->pa = (s16)oam[mat * 16 + 3];
                sn->pb = (s16)oam[mat * 16 + 7];
                sn->pc = (s16)oam[mat * 16 + 11];
                sn->pd = (s16)oam[mat * 16 + 15];
            }
            hidIdx[*hidCount] = (u8)k;
            hidA0[(*hidCount)++] = a0;
            oam[k * 4] = (u16)((a0 & ~0x0300u) | 0x0200u);
            return;
        }
    }
}

void __real_DrawFrame(u16 *pixels);
void __wrap_DrawFrame(u16 *pixels)
{
    const u8 *m = (const u8 *)0x0076bba0;
    int inBattle = (m[0x439] & 2);
    u8 hidIdx[32];
    u16 hidA0[32];
    int hidCount = 0;

    if (!inBattle != !sWasBattle)
    {
        int *spd = (int *)0x007a7ad0;
        if (inBattle)
        {
            sWasBattle = (u8)(2 | ((*spd & 3) << 2));
            *spd = 0;
        }
        else
        {
            *spd = (sWasBattle >> 2) & 3;
            sWasBattle = 0;
        }
        gLsSpeedToast = 90;
    }

    if (*(const u8 *)gPortDrawLines)
    {
        sSprCount = 0;
        sSparkleCount = 0;
        sSprMode = 0;
        if (osGet3DSliderState() > 0.02f)
    {
        if (*(const u32 *)(m + 4) == 0x001716bcu && inBattle && gPortUiPixels != NULL)
        {
            const u8 *ids = gBattlerSpriteIds;
            const u8 *pos = gBattlerPositions;
            int cnt = gBattlersCount, n;
            for (n = 0; n < cnt && n < 4; ++n)
                HideSpriteOam(ids[n], (pos[n] & 1) ? 1 : 2, hidIdx, hidA0, &hidCount);
            if (sSprCount > 0)
                sSprMode = 1;
        }
        else if (EvoActive())
        {
            const u8 *evo = *(const u8 *const *)0x00742c38;
            int k;
            HideSpriteOam(evo[0], 2, hidIdx, hidA0, &hidCount);
            if (evo[1] != evo[0])
                HideSpriteOam(evo[1], 2, hidIdx, hidA0, &hidCount);
            for (k = 0; k < 128 && sSparkleCount < 24; ++k)
            {
                u16 a0 = oam[k * 4];
                if (((a0 >> 8) & 3) == 0 && ((a0 >> 10) & 3) != 2 && !(a0 >> 14) && !(a0 & 0x2000) && (a0 & 0xFF) < 112)
                {
                    sSparkle[sSparkleCount][0] = a0;
                    sSparkle[sSparkleCount][1] = oam[k * 4 + 1];
                    sSparkle[sSparkleCount][2] = oam[k * 4 + 2];
                    sSparkleCount++;
                    hidIdx[hidCount] = (u8)k;
                    hidA0[hidCount++] = a0;
                    oam[k * 4] = (u16)((a0 & ~0x0300u) | 0x0200u);
                }
            }
            sSprMode = 2;
        }
        }
    }

    __real_DrawFrame(pixels);

    while (hidCount > 0)
    {
        --hidCount;
        oam[hidIdx[hidCount] * 4] = hidA0[hidCount];
    }
}
