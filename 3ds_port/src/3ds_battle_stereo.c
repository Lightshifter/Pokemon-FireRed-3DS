#include <3ds.h>
#include <citro3d.h>
#include <citro2d.h>
#include <string.h>

/* Battle stereo: split the battle UI into depth layers and shift each eye.
 * DrawScanline is the port's scanline renderer, globalised without changing it. */
void DrawScanline(uint16_t *pixels, uint16_t vcount);

extern uint8_t gBattlerSpriteIds[];
extern uint8_t gHealthboxSpriteIds[];
extern uint8_t gBattlerPositions[];
extern void *gBattleSpritesDataPtr;

#define W 240
#define H 160
#define TEX 512

static uint16_t *sLayer;
static uint16_t *sEyeLin[2];
static C3D_Tex sEyeTex[2];
static Tex3DS_SubTexture sEyeSub;
static bool sReady, sFailed;

static volatile uint16_t *const dispcnt = (volatile uint16_t *)0x04000000;
static volatile uint16_t *oam = (volatile uint16_t *)0x07000000;

static bool Init(void)
{
    if (sReady) return true;
    if (sFailed) return false;
    sLayer = linearAlloc(W * H * sizeof(uint16_t));
    sEyeLin[0] = linearAlloc(TEX * 256 * sizeof(uint16_t));
    sEyeLin[1] = linearAlloc(TEX * 256 * sizeof(uint16_t));
    if (!sLayer || !sEyeLin[0] || !sEyeLin[1]
        || !C3D_TexInit(&sEyeTex[0], TEX, 256, GPU_RGBA5551)
        || !C3D_TexInit(&sEyeTex[1], TEX, 256, GPU_RGBA5551))
    {
        sFailed = true;
        return false;
    }
    C3D_TexSetFilter(&sEyeTex[0], GPU_NEAREST, GPU_NEAREST);
    C3D_TexSetFilter(&sEyeTex[1], GPU_NEAREST, GPU_NEAREST);
    sEyeSub = (Tex3DS_SubTexture){ W * 2, H * 2, 0.0f, 1.0f, (W * 2) / (float)TEX, 1.0f - (H * 2) / 256.0f };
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

static void RenderMask(uint16_t layers, int group)
{
    uint16_t savedDisp = *dispcnt;
    uint16_t savedOam[128];
    int y;
    if (group >= 0)
        HideOthers(group, savedOam);
    *dispcnt = (savedDisp & ~(0x1F00)) | layers;
    for (y = 0; y < H; ++y)
        DrawScanline(sLayer + y * W, (uint16_t)y);
    *dispcnt = savedDisp;
    if (group >= 0)
        RestoreOam(savedOam);
}

static void BlitShift(uint16_t *dst, int shift)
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
                continue;
            c = src[sx];
            if (c & 0x8000)
                out[x] = c;
        }
    }
}


static uint8_t sPillow[W * H];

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

static void UploadEye(int eye, const uint16_t *src)
{
    int x, y;
    uint16_t *lin = sEyeLin[eye];
    for (y = 0; y < H; ++y)
    {
        uint16_t *r0 = lin + (y * 2) * TEX;
        uint16_t *r1 = r0 + TEX;
        for (x = 0; x < W; ++x)
        {
            uint16_t c = To5551(src[y * W + x]);
            r0[x * 2] = r1[x * 2] = c;
            r0[x * 2 + 1] = r1[x * 2 + 1] = c;
        }
    }
    GSPGPU_FlushDataCache(lin, TEX * 256 * sizeof(uint16_t));
    C3D_SyncDisplayTransfer((u32 *)lin, GX_BUFFER_DIM(TEX, 256),
                            (u32 *)sEyeTex[eye].data, GX_BUFFER_DIM(TEX, 256),
                            GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                            GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB5A1) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB5A1) |
                            GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
}

/* shifts in GBA pixels at full slider: + is toward the right of that eye's source.
 * left eye: far moves left (negative), near moves right. */
static const float sDepth[5] = { -3.0f, -1.5f, -0.5f, 1.5f, 2.5f };

bool CtrBattleStereo_Prepare(float slider)
{
    static uint16_t eye[2][W * H];
    int e, g;
    if (slider <= 0.02f || !Init())
        return false;
    for (e = 0; e < 2; ++e)
        memset(eye[e], 0, sizeof(eye[e]));

    /* far background layers that are in the UI: BG1, BG2, BG3 */
    RenderMask(0x0E00, -1);
    for (e = 0; e < 2; ++e)
    {
        int shift = (int)((e ? -sDepth[0] : sDepth[0]) * slider);
        BlitShift(eye[e], shift);
    }
    for (g = 0; g < 4; ++g)
    {
        int depthIndex = g == 0 ? 1 : g == 1 ? 3 : g == 2 ? 2 : 4;
        RenderMask(0x1000, g);
        if (g < 2)
            BuildBattlePillow();
        for (e = 0; e < 2; ++e)
        {
            int shift = (int)((e ? -sDepth[depthIndex] : sDepth[depthIndex]) * slider);
            if (g < 2)
                BlitPillow(eye[e], shift, e, slider);
            else
                BlitShift(eye[e], shift);
        }
    }
    /* message box BG0, nearest */
    RenderMask(0x0100, -1);
    for (e = 0; e < 2; ++e)
    {
        int shift = (int)((e ? -sDepth[4] : sDepth[4]) * slider);
        BlitShift(eye[e], shift);
    }
    UploadEye(0, eye[0]);
    UploadEye(1, eye[1]);
    return true;
}

void CtrBattleStereo_Draw(int eye, float x, float scaleX, float scaleY)
{
    C2D_Image img = { &sEyeTex[eye], &sEyeSub };
    C2D_DrawImageAt(img, x, 0.0f, 0.5f, NULL, scaleX, scaleY);
}

void CtrBattleStereo_DrawUi(int eye, int stereo, int battle, float slider, const C2D_Image *ui, float x, float sx, float sy)
{
    static int ready;
    if (eye == 0)
        ready = stereo && battle && CtrBattleStereo_Prepare(slider);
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
    const unsigned short *bg = (const unsigned short *)0x05000000;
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
