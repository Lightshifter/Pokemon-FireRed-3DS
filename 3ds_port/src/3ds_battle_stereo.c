#include <3ds.h>
#include <citro3d.h>
#include <citro2d.h>
#include <string.h>

/* Battle & title stereo: split the 2D GBA picture into depth layers and shift
 * each eye. DrawScanline is the port's scanline renderer, globalised without
 * changing it. */
void DrawScanline(uint16_t *pixels, uint16_t vcount);

extern uint8_t gBattlerSpriteIds[];
extern uint8_t gHealthboxSpriteIds[];
extern uint8_t gBattlerPositions[];
extern void *gBattleSpritesDataPtr;
extern uint16_t gPortUiLayers;

#define W 240
#define H 160
#define TEX 256

static uint16_t sLayer[W * H];
static uint16_t sEye[2][W * H];
static uint8_t sPillow[W * H];
static C3D_Tex sEyeTex[2];
static Tex3DS_SubTexture sEyeSub;
static bool sReady, sFailed;

extern unsigned char REG_BASE[];
static volatile uint16_t *const dispcnt = (volatile uint16_t *)REG_BASE;
extern unsigned char OAM[];
static volatile uint16_t *const oam = (volatile uint16_t *)OAM;

static bool Init(void)
{
    int i;
    if (sReady) return true;
    if (sFailed) return false;
    for (i = 0; i < 2; ++i)
    {
        if (!C3D_TexInitVRAM(&sEyeTex[i], TEX, TEX, GPU_RGBA5551)
            && !C3D_TexInit(&sEyeTex[i], TEX, TEX, GPU_RGBA5551))
        {
            sFailed = true;
            return false;
        }
        C3D_TexSetFilter(&sEyeTex[i], GPU_NEAREST, GPU_NEAREST);
    }
    sEyeSub = (Tex3DS_SubTexture){ W, H, 0.0f, 1.0f, W / (float)TEX, 1.0f - H / (float)TEX };
    sReady = true;
    return true;
}

static int SpriteGroup(int id)
{
    int b;
    unsigned char *base, *boxes;
    for (b = 0; b < 4; ++b)
        if (gHealthboxSpriteIds[b] == id)
            return 3;
    for (b = 0; b < 4; ++b)
    {
        if (gBattlerSpriteIds[b] == id)
            return (gBattlerPositions[b] & 1) ? 0 : 1;
    }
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

static void HideOthers(int group, uint16_t *saved)
{
    int i;
    for (i = 0; i < 128; ++i)
    {
        uint16_t a0 = oam[i * 4];
        saved[i] = a0;
        if (SpriteGroup(i) != group)
        {
            if (a0 & 0x100)
                oam[i * 4] = (a0 & ~0x0C00) | 0x0800; /* affine: objMode disable */
            else
                oam[i * 4] = a0 | 0x0200;
        }
    }
}

static void RestoreOam(const uint16_t *saved)
{
    int i;
    for (i = 0; i < 128; ++i)
        oam[i * 4] = saved[i];
}

static int RenderMask(uint16_t layers, int group)
{
    uint16_t savedDisp = *dispcnt;
    uint16_t active = savedDisp & layers;
    uint16_t savedOam[128];
    int y;
    if (!active)
        return 0;
    memset(sLayer, 0, sizeof(sLayer));
    if (group >= 0)
        HideOthers(group, savedOam);
    *dispcnt = (savedDisp & ~0x1F00) | active;
    for (y = 0; y < H; ++y)
        DrawScanline(sLayer + y * W, (uint16_t)y);
    *dispcnt = savedDisp;
    if (group >= 0)
        RestoreOam(savedOam);
    return 1;
}

static void BlitShift(uint16_t *dst, int shift, int clamp)
{
    int x, y;
    for (y = 0; y < H; ++y)
    {
        const uint16_t *src = sLayer + y * W;
        uint16_t *out = dst + y * W;
        for (x = 0; x < W; ++x)
        {
            int sx = x - shift;
            uint16_t c;
            if ((unsigned)sx >= W)
            {
                if (!clamp)
                    continue;
                sx = sx < 0 ? 0 : W - 1;
            }
            c = src[sx];
            if (c & 0x8000)
                out[x] = c;
        }
    }
}

static void BuildBattlePillow(void)
{
    int x, y;
    for (y = 0; y < H; ++y)
        for (x = 0; x < W; ++x)
        {
            int edge = x == 0 || y == 0 || x == W - 1 || y == H - 1;
            sPillow[y * W + x] = ((sLayer[y * W + x] & 0x8000) && !edge) ? 255 : 0;
        }
    for (y = 0; y < H; ++y)
        for (x = 0; x < W; ++x)
        {
            int d = sPillow[y * W + x];
            if (!d) continue;
            if (x && sPillow[y * W + x - 1] + 3 < d) d = sPillow[y * W + x - 1] + 3;
            if (y && sPillow[(y - 1) * W + x] + 3 < d) d = sPillow[(y - 1) * W + x] + 3;
            if (x && y && sPillow[(y - 1) * W + x - 1] + 4 < d) d = sPillow[(y - 1) * W + x - 1] + 4;
            if (x + 1 < W && y && sPillow[(y - 1) * W + x + 1] + 4 < d) d = sPillow[(y - 1) * W + x + 1] + 4;
            sPillow[y * W + x] = (uint8_t)d;
        }
    for (y = H - 1; y >= 0; --y)
        for (x = W - 1; x >= 0; --x)
        {
            int d = sPillow[y * W + x];
            if (!d) continue;
            if (x + 1 < W && sPillow[y * W + x + 1] + 3 < d) d = sPillow[y * W + x + 1] + 3;
            if (y + 1 < H && sPillow[(y + 1) * W + x] + 3 < d) d = sPillow[(y + 1) * W + x] + 3;
            if (x + 1 < W && y + 1 < H && sPillow[(y + 1) * W + x + 1] + 4 < d) d = sPillow[(y + 1) * W + x + 1] + 4;
            if (x && y + 1 < H && sPillow[(y + 1) * W + x - 1] + 4 < d) d = sPillow[(y + 1) * W + x - 1] + 4;
            sPillow[y * W + x] = (uint8_t)d;
        }
}

/* Inverse map: destination x samples the source whose shifted position lands here.
 * Interior bulge moves toward the viewer, on top of the layer shift. */
static void BlitPillow(uint16_t *dst, int shift, int eye, float slider)
{
    int x, y, k;
    int maxd = 1;
    int toward = eye ? -1 : 1;
    for (k = 0; k < W * H; ++k)
        if (sPillow[k] > maxd && sPillow[k] < 255)
            maxd = sPillow[k];
    for (y = 0; y < H; ++y)
    {
        const uint16_t *src = sLayer + y * W;
        const uint8_t *pil = sPillow + y * W;
        uint16_t *out = dst + y * W;
        for (x = 0; x < W; ++x)
        {
            int best = -1, bestBulge = -1;
            for (k = -4; k <= 4; ++k)
            {
                int sx = x - shift + k;
                int bulge, placed;
                if ((unsigned)sx >= W)
                    continue;
                if (!(src[sx] & 0x8000))
                    continue;
                bulge = (int)(pil[sx] * 2.0f * slider / maxd + 0.5f);
                placed = sx + shift + toward * bulge;
                if (placed == x && bulge >= bestBulge)
                {
                    best = sx;
                    bestBulge = bulge;
                }
            }
            if (best >= 0)
                out[x] = src[best];
        }
    }
}

static uint16_t To5551(uint16_t c)
{
    if (!(c & 0x8000))
        return 0;
    return (uint16_t)(((c & 31) << 11) | (((c >> 5) & 31) << 6) | (((c >> 10) & 31) << 1) | 1);
}

static void UploadEye(int eye, const uint16_t *src, uint16_t *lin)
{
    int x, y;
    for (y = 0; y < H; ++y)
    {
        uint16_t *row = lin + y * TEX;
        const uint16_t *in = src + y * W;
        for (x = 0; x < W; ++x)
            row[x] = To5551(in[x]);
    }
    GSPGPU_FlushDataCache(lin, TEX * H * sizeof(uint16_t));
    C3D_SyncDisplayTransfer((u32 *)lin, GX_BUFFER_DIM(TEX, TEX),
                            (u32 *)sEyeTex[eye].data, GX_BUFFER_DIM(TEX, TEX),
                            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                            GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB5A1) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB5A1) |
                            GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
}

static void UploadBoth(uint16_t *lin)
{
    UploadEye(0, sEye[0], lin);
    UploadEye(1, sEye[1], lin + TEX * TEX);
    GPUCMD_AddMaskedWrite(GPUREG_TEXUNIT_CONFIG, 0x4, 1u << 16);
}

/* shifts in GBA pixels at full slider: + is toward the right of that eye's source.
 * left eye: far moves left (negative), near moves right. */
static const float sDepth[5] = { -3.0f, -1.5f, -0.5f, 1.5f, 2.5f };

bool CtrBattleStereo_Prepare(float slider, uint16_t *lin)
{
    int e, g;
    if (slider <= 0.02f || !lin || !Init())
        return false;
    memset(sEye, 0, sizeof(sEye));

    /* far UI layers: BG1, BG2 only (BG3 is the 2D battle scenery replaced by the voxel world) */
    if (RenderMask(gPortUiLayers & 0x0600, -1))
    {
        for (e = 0; e < 2; ++e)
        {
            int shift = (int)((e ? -sDepth[0] : sDepth[0]) * slider);
            BlitShift(sEye[e], shift, 0);
        }
    }
    for (g = 0; g < 4; ++g)
    {
        int depthIndex = g == 0 ? 1 : g == 1 ? 3 : g == 2 ? 2 : 4;
        if (!RenderMask(0x1000, g))
            continue;
        if (g < 2)
            BuildBattlePillow();
        for (e = 0; e < 2; ++e)
        {
            int shift = (int)((e ? -sDepth[depthIndex] : sDepth[depthIndex]) * slider);
            if (g < 2)
                BlitPillow(sEye[e], shift, e, slider);
            else
                BlitShift(sEye[e], shift, 0);
        }
    }
    /* message box BG0, nearest */
    if (RenderMask(gPortUiLayers & 0x0100, -1))
    {
        for (e = 0; e < 2; ++e)
        {
            int shift = (int)((e ? -sDepth[4] : sDepth[4]) * slider);
            BlitShift(sEye[e], shift, 0);
        }
    }
    UploadBoth(lin);
    return true;
}

void CtrBattleStereo_Draw(int eye, float x, float scaleX, float scaleY)
{
    C2D_Image img = { &sEyeTex[eye], &sEyeSub };
    C2D_DrawImageAt(img, x, 0.0f, 0.5f, NULL, scaleX * 2.0f, scaleY * 2.0f);
}

void CtrBattleStereo_DrawUi(int eye, int stereo, int battle, float slider, const C2D_Image *ui, uint16_t *lin, float x, float sx, float sy)
{
    static int ready;
    if (eye == 0)
        ready = stereo && battle && CtrBattleStereo_Prepare(slider, lin);
    if (ready)
        CtrBattleStereo_Draw(eye, x, sx, sy);
    else
        C2D_DrawImageAt(*ui, x, 0.0f, 0.5f, NULL, sx, sy);
}

/*
 * Held screen fade. Whiteout and some warp holds fill the faded palette with
 * black (palette_bg_faded_fill_black) while gPaletteFade is idle, so
 * VoxelWorld_ScreenFade used to ignore them. Sprites read the shown palette
 * and went black; the voxel world is baked from the tileset palettes and
 * stayed in colour. BG palettes 14 and 15 are skipped because the whiteout
 * text loads its colours into palette 15. Lives here so the tail stays
 * inside its pin; this object sits in the gap before 0x107374.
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

static uint16_t Darken(uint16_t c)
{
    unsigned r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    r = r * 2 / 5; g = g * 2 / 5; b = b * 2 / 5;
    return (uint16_t)(0x8000 | r | (g << 5) | (b << 10));
}

/* Copy opaque source pixels whose predicate holds, shifted. pred: 0 all, 1 logo (y<59), 2 version (y>=59). */
static void BlitPred(uint16_t *dst, int shift, int pred, int dark)
{
    int x, y;
    for (y = 0; y < H; ++y)
    {
        const uint16_t *src = sLayer + y * W;
        uint16_t *out = dst + y * W;
        if (pred == 1 && y >= 59) continue;
        if (pred == 2 && y < 59) continue;
        for (x = 0; x < W; ++x)
        {
            int sx = x - shift;
            uint16_t c;
            if ((unsigned)sx >= W) continue;
            c = src[sx];
            if (c & 0x8000)
                out[x] = dark ? Darken(c) : c;
        }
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

static int RenderTitleObj(int keepWindow, uint16_t layers)
{
    uint16_t savedDisp = *dispcnt;
    uint16_t active = savedDisp & layers;
    uint16_t savedOam[128];
    int y;
    if (!active)
        return 0;
    memset(sLayer, 0, sizeof(sLayer));
    HideObjExceptWindow(savedOam, keepWindow);
    *dispcnt = (savedDisp & ~0x1F00) | active;
    for (y = 0; y < H; ++y)
        DrawScanline(sLayer + y * W, (uint16_t)y);
    *dispcnt = savedDisp;
    RestoreOam(savedOam);
    return 1;
}

static const uint8_t sGlyph3[7] = { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E };
static const uint8_t sGlyphD[7] = { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E };

static int BadgeInk(int x, int y)
{
    int gx, bit;
    if (y < 0 || y >= 7) return 0;
    if (x >= 0 && x < 5)
    {
        bit = 4 - x;
        return (sGlyph3[y] >> bit) & 1;
    }
    gx = x - 7;
    if (gx >= 0 && gx < 5)
    {
        bit = 4 - gx;
        return (sGlyphD[y] >> bit) & 1;
    }
    return 0;
}

static uint16_t Rgb(int r, int g, int b)
{
    return (uint16_t)(0x8000 | (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10));
}

static void DrawBadge(uint16_t *dst, int shift, int dark, uint16_t sky)
{
    int x, y, dx, dy;
    int ox = 178 + shift;
    int oy = 16;
    uint16_t fill = dark ? Rgb(90, 70, 10) : Rgb(255, 220, 32);
    uint16_t line = dark ? Rgb(16, 24, 80) : Rgb(36, 64, 196);
    /* fade badge with the scene: dark sky means the screen is faded */
    int sr = sky & 31, sg = (sky >> 5) & 31, sb = (sky >> 10) & 31;
    if (sr + sg + sb < 8)
        return;
    for (y = -2; y < 9; ++y)
        for (x = -2; x < 14; ++x)
        {
            int ink = BadgeInk(x, y);
            int edge = 0;
            int px = ox + x, py = oy + y;
            if (!ink)
            {
                for (dy = -1; dy <= 1 && !edge; ++dy)
                    for (dx = -1; dx <= 1; ++dx)
                        if (BadgeInk(x + dx, y + dy)) edge = 1;
                if (!edge) continue;
            }
            if ((unsigned)px >= W || (unsigned)py >= H) continue;
            dst[py * W + px] = ink ? fill : line;
        }
}

bool CtrTitleStereo_Prepare(float slider, uint16_t *lin)
{
    int e, shift;
    uint16_t sky = 0;
    if (slider <= 0.02f || !lin || !TitleActive() || !Init())
        return false;
    if ((*dispcnt & 7) != 0 || (*dispcnt & 0x0F00) == 0)
        return false;
    memset(sEye, 0, sizeof(sEye));

    /* sky, farthest (edge-clamped so parallax never exposes black bars) */
    if (RenderMask(0x0800, -1))
    {
        sky = sLayer[40 * W + 200];
        for (e = 0; e < 2; ++e)
        {
            shift = (int)((e ? 4.5f : -4.5f) * slider);
            BlitShift(sEye[e], shift, 1);
        }
    }
    /* bars, copyright, press start: screen plane */
    if (RenderMask(0x0400, -1))
    {
        for (e = 0; e < 2; ++e)
            BlitShift(sEye[e], 0, 0);
    }
    /* flames */
    if (RenderTitleObj(0, 0x1000))
    {
        for (e = 0; e < 2; ++e)
        {
            shift = (int)((e ? 1.6f : -1.6f) * slider);
            BlitShift(sEye[e], shift, 0);
        }
    }
    /* Charizard */
    if (RenderMask(0x0200, -1))
    {
        BuildBattlePillow();
        for (e = 0; e < 2; ++e)
        {
            shift = (int)((e ? -1.0f : 1.0f) * slider);
            BlitPillow(sEye[e], shift, e, slider);
        }
    }
    /* FIRERED VERSION + Pokemon logo extrusion + shine sweep + pillow */
    if (RenderMask(0x0100, -1))
    {
        for (e = 0; e < 2; ++e)
        {
            shift = (int)((e ? -2.6f : 2.6f) * slider);
            BlitPred(sEye[e], shift, 2, 0);
        }
        for (e = 0; e < 2; ++e)
        {
            int base = (int)((e ? -3.2f : 3.2f) * slider);
            BlitPred(sEye[e], base - 2, 1, 1);
            BlitPred(sEye[e], base - 1, 1, 1);
        }
        RenderTitleObj(1, 0x1100);
        memset(sLayer + 59 * W, 0, (H - 59) * W * sizeof(uint16_t));
        BuildBattlePillow();
        for (e = 0; e < 2; ++e)
        {
            shift = (int)((e ? -3.6f : 3.6f) * slider);
            BlitPillow(sEye[e], shift, e, slider);
        }
    }
#if CTR_TITLE_3D_BADGE
    for (e = 0; e < 2; ++e)
    {
        shift = (int)((e ? -4.6f : 4.6f) * slider);
        DrawBadge(sEye[e], shift + 2, 1, sky);
        DrawBadge(sEye[e], shift + 1, 1, sky);
        DrawBadge(sEye[e], shift, 0, sky);
    }
#endif
    UploadBoth(lin);
    return true;
}

int CtrTitleStereo_Wanted(float slider)
{
    return slider > 0.02f && TitleActive();
}

void CtrTitleStereo_DrawBoth(int ready, const C2D_Image *image, C3D_RenderTarget *left, C3D_RenderTarget *right, float x, float sx, float sy)
{
    int eye;
    C2D_Prepare();
    for (eye = 0; eye < 2; ++eye)
    {
        C3D_RenderTarget *target = eye ? right : left;
        if (eye)
            C2D_TargetClear(target, C2D_Color32(0, 0, 0, 255));
        C2D_SceneBegin(target);
        if (ready)
            CtrBattleStereo_Draw(eye, x, sx, sy);
        else
            C2D_DrawImageAt(*image, x, 0.0f, 0.5f, NULL, sx, sy);
        C3D_FrameSplit(0);
    }
}
