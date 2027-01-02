#include <3ds.h>
/* Right-hinge battle alerts. Returns a pattern id; battery applies it only on change.
 *
 * Type score:
 *   For one side, each of its one or two types is scored as an attacking type
 *   against the other mon. The multiplier is the product of the game's
 *   gTypeEffectiveness entries against each defending type (10 = x1).
 *   best = the larger of those attacking multipliers.
 *   score = best(player attacking enemy) - best(enemy attacking player).
 *   score > 0 green (upper hand), score < 0 red (disadvantage), else amber.
 *   A type that resists shows up as a smaller enemy best, so resistance counts.
 */

extern const u8 gTypeEffectiveness[];
extern u8 gMain[];
extern u32 gBattleTypeFlags;
extern u8 gLeveledUpInBattle;
extern u8 gBattlersCount;
extern u8 gAbsentBattlerFlags;
extern u8 gBattlerPositions[];

extern u8 gBattleMons[];
#define BATTLE_MONS ((volatile u8 *)gBattleMons)
#define MON_SIZE 0x58

static u32 sPrevEnemyKey;
static u8 sHavePrev;
static u8 sLevelPrev;
static u8 sLedWasBattle;
static unsigned long long sShinyUntil;
static unsigned long long sGoldUntil;
extern unsigned long long CtrPlatform_Milliseconds(void);

static u16 rd16(volatile u8 *p)
{
    return (u16)(p[0] | (p[1] << 8));
}
static u32 rd32(volatile u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int TypeMul(u8 atk, u8 def)
{
    const u8 *t = gTypeEffectiveness;
    int i;
    for (i = 0; i < 336; i += 3)
    {
        if (t[i] == 0xFE || t[i] == 0xFF)
        {
            if (t[i] == 0xFF)
                break;
            continue;
        }
        if (t[i] == atk && t[i + 1] == def)
            return t[i + 2];
    }
    return 10;
}

static int BestOffense(volatile u8 *atk, volatile u8 *def)
{
    u8 a1 = atk[0x21], a2 = atk[0x22];
    u8 d1 = def[0x21], d2 = def[0x22];
    int m1 = TypeMul(a1, d1);
    int m2;
    if (d2 != d1)
        m1 = m1 * TypeMul(a1, d2) / 10;
    m2 = m1;
    if (a2 != a1)
    {
        m2 = TypeMul(a2, d1);
        if (d2 != d1)
            m2 = m2 * TypeMul(a2, d2) / 10;
    }
    return m1 > m2 ? m1 : m2;
}

static int IsLegendary(u16 species)
{
    return species == 144 || species == 145 || species == 146
        || species == 150 || species == 151
        || species == 243 || species == 244 || species == 245
        || species == 249 || species == 250 || species == 251
        || species == 409 || species == 410;
}

static int Shiny(volatile u8 *mon)
{
    u32 p = rd32(mon + 0x48);
    u32 ot = rd32(mon + 0x54);
    u32 v = (ot >> 16) ^ (ot & 0xFFFF) ^ (p >> 16) ^ (p & 0xFFFF);
    return v < 8;
}

static volatile u8 *Mon(int battler)
{
    return BATTLE_MONS + battler * MON_SIZE;
}

/* Pick one live battler on each side. Prefer the left slot. */
static int FindSide(int side)
{
    int i, found = -1;
    int n = gBattlersCount;
    if (n > 4)
        n = 4;
    for (i = 0; i < n; ++i)
    {
        if (gAbsentBattlerFlags & (1u << i))
            continue;
        if ((gBattlerPositions[i] & 1) != side)
            continue;
        if (rd16(Mon(i) + 0x28) == 0)
            continue;
        if (found < 0 || (gBattlerPositions[i] & 2) == 0)
            found = i;
    }
    return found;
}

static int InEvolution(void)
{
    u32 cb = *(u32 *)(gMain + 4);
    return cb == 0x001d3a48u || cb == 0x001d620cu;
}

/* Pattern ids returned to battery:
 * 0 off, 1 green, 2 amber, 3 red soft, 4 rainbow, 5 red pulse, 6 gold flash, 7 gold shimmer, 8 purple
 */
int CtrLedAlert_Desired(int catchBusy)
{
    int inBattle = (gMain[0x439] & 2) != 0;
    int evo = InEvolution();
    int player, enemy;
    volatile u8 *pm, *em;
    u16 php, pmax;
    int score;

    if (catchBusy)
        return -1; /* battery keeps the catch pattern */

    if (!inBattle && !evo)
    {
        sHavePrev = 0;
        sLedWasBattle = 0;
        sShinyUntil = 0;
        sGoldUntil = 0;
        sLevelPrev = 0;
        return 0;
    }

    if (evo && !inBattle)
    {
        sShinyUntil = 0;
        return 7;
    }

    player = FindSide(0);
    enemy = FindSide(1);
    if (player < 0 || enemy < 0)
        return 0;
    pm = Mon(player);
    em = Mon(enemy);

    if (!sLedWasBattle)
    {
        sLedWasBattle = 1;
        sHavePrev = 0;
        sLevelPrev = gLeveledUpInBattle;
    }

    /* Shiny: wild enemy, when the enemy battler identity changes. */
    {
        u32 key = rd32(em + 0x48) ^ rd32(em + 0x54);
        if (!sHavePrev || sPrevEnemyKey != key)
        {
            if ((gBattleTypeFlags & 8) == 0 && Shiny(em))
                sShinyUntil = CtrPlatform_Milliseconds() + 4000;
            sPrevEnemyKey = key;
            sHavePrev = 1;
        }
    }

    if (gLeveledUpInBattle & (u8)~sLevelPrev)
        sGoldUntil = CtrPlatform_Milliseconds() + 700;
    sLevelPrev = gLeveledUpInBattle;

    if (sShinyUntil && CtrPlatform_Milliseconds() < sShinyUntil)
        return 4;
    sShinyUntil = 0;
    if (sGoldUntil && CtrPlatform_Milliseconds() < sGoldUntil)
        return 6;
    sGoldUntil = 0;
    if (evo)
        return 7;

    php = rd16(pm + 0x28);
    pmax = rd16(pm + 0x2C);
    if (php && pmax && php * 5 < pmax)
        return 5;

    if (IsLegendary(rd16(em)) || (gBattleTypeFlags & ((1u << 13) | (1u << 18) | (1u << 14))))
        return 8;

    score = BestOffense(pm, em) - BestOffense(em, pm);
    if (score > 0)
        return 1;
    if (score < 0)
        return 3;
    return 2;
}

#include <3ds.h>
#include <string.h>

static unsigned char sShown;
static unsigned char sShownInit;
static unsigned long long sSolidStart;

/*
 * Type breathing: after 3000 real ms of solid colour, send one looping
 * hardware pattern (9 green, 10 amber, 11 red). libctru: each frame lasts
 * (ticksPerFrame + 1) / 512 s. 32 * 80 / 512 = 5 s per cycle.
 */


/* Scale a channel with rounding; keep every active channel lit. */
static unsigned char __attribute__((noinline)) ScaleLed(unsigned char c, int level)
{
    int v;
    if (!c)
        return 0;
    v = (c * level + 12800) / 25600;
    return (unsigned char)(v < 1 ? 1 : v);
}

static void Apply(int want)
{
    MCU_InfoLedPattern p;
    int i;
    int breathe = want >= 9 && want <= 11;
    memset(&p, 0, sizeof(p));
    p.animation.ticksPerFrame = 1;
    if (breathe)
    {
        want -= 8;
        p.animation.ticksPerFrame = 79;
        p.animation.frameTransitionDelay = 79;
    }
    else if (want == 12)
    {
        /* 32 frames * 12 / 512 s = 0.75 s: two colour swaps, 2.67 per second. */
        p.animation.ticksPerFrame = 11;
        p.animation.frameTransitionDelay = 11;
    }
    else if (want == 4 || want == 5 || want == 7)
    {
        p.animation.ticksPerFrame = (want == 5) ? 16 : (want == 4 ? 4 : 6);
        p.animation.frameTransitionDelay = (want == 5) ? 8 : 2;
    }
    else
    {
        p.animation.numLastFrameRepeats = 0xFF;
    }
    for (i = 0; i < 32; ++i)
    {
        unsigned char r = 0, g = 0, b = 0;
        if (want == 1) { r = 0; g = 70; b = 12; }
        else if (want == 2) { r = 80; g = 42; b = 0; }
        else if (want == 3) { r = 80; g = 6; b = 4; }
        else if (want == 4)
        {
            int h = (i * 6) / 32;
            if (h == 0) { r = 180; }
            else if (h == 1) { r = 180; g = 90; }
            else if (h == 2) { r = 140; g = 160; }
            else if (h == 3) { g = 160; b = 20; }
            else if (h == 4) { g = 40; b = 180; }
            else { r = 120; b = 160; }
        }
        else if (want == 5)
        {
            r = 121; /* The low-HP red base; scaled below. */
        }
        else if (want == 6) { r = 180; g = 120; b = 8; }
        else if (want == 7)
        {
            int tri = i < 16 ? i : 31 - i;
            r = (unsigned char)(36 + tri * 8);
            g = (unsigned char)(22 + tri * 5);
            b = (unsigned char)tri;
        }
        else if (want == 8) { r = 70; g = 0; b = 90; }
        else if (want == 12)
        {
            int phase = i & 15;
            int mix = 0;
            if (phase >= 12)
            {
                int k = phase - 11; /* 1..4; the fifth step is the other colour */
                mix = k * k * (15 - 2 * k) * 204 / 125;
            }
            r = 204;
            g = (unsigned char)(i < 16 ? mix : 204 - mix);
            b = g;
        }
        else if (want == 13) { r = 0; g = 140; b = 14; }
        if (breathe || want == 5)
        {
            int tri = i <= 16 ? 16 - i : i - 16;
            int smooth, level;
            /* Smoothstep curve; level is a percentage scaled by 256. */
            smooth = tri * tri * (48 - 2 * tri) / 16;
            level = 20 * 256 + 60 * smooth;
            if (want == 5)
                r = 121;
            r = ScaleLed(r, level);
            g = ScaleLed(g, level);
            b = ScaleLed(b, level);
        }
        else if (want >= 1 && want <= 3)
        {
            r = ScaleLed(r, 80 * 256);
            g = ScaleLed(g, 80 * 256);
            b = ScaleLed(b, 80 * 256);
        }
        p.redPattern[i] = r;
        p.greenPattern[i] = g;
        p.bluePattern[i] = b;
    }
    MCUHWC_SetInfoLedPattern(&p);
}

/* Pokemon Center healing machine. Linker wrappers mark the field effect's
 * start, normal end and cleanup. 0 idle, 1 healing, 2 finished (green). */
static unsigned char sHeal;
static u32 sHealCallback;
static u32 sHealTime;

extern u8 __real_FldEff_PokecenterHeal(void);
extern void __real_FieldEffectActiveListRemove(u8 id);
extern void __real_FieldEffectActiveListClear(void);
extern void __real_ResetTasks(void);

u8 __wrap_FldEff_PokecenterHeal(void)
{
    u8 result = __real_FldEff_PokecenterHeal();
    sHeal = 1;
    sHealCallback = *(u32 *)(gMain + 4);
    sHealTime = (u32)CtrPlatform_Milliseconds();
    return result;
}

void __wrap_FieldEffectActiveListRemove(u8 id)
{
    __real_FieldEffectActiveListRemove(id);
    if (id == 25 && sHeal == 1) /* FLDEFF_POKECENTER_HEAL */
    {
        sHeal = 2;
        sHealTime = (u32)CtrPlatform_Milliseconds();
    }
}

void __wrap_FieldEffectActiveListClear(void)
{
    __real_FieldEffectActiveListClear();
    sHeal = 0;
}

void __wrap_ResetTasks(void)
{
    __real_ResetTasks();
    if (sHeal == 1)
        sHeal = 0;
}

static int HealDesired(int want)
{
    if (sHeal)
    {
        u32 elapsed = (u32)CtrPlatform_Milliseconds() - sHealTime;
        if ((gMain[0x439] & 2) || InEvolution() ||
            *(u32 *)(gMain + 4) != sHealCallback ||
            elapsed >= (sHeal == 2 ? 800u : 20000u))
            sHeal = 0;
        else
            return sHeal == 1 ? 12 : 13;
    }
    return want;
}

/* Returns 1 if an alert pattern is currently shown. */
int CtrLedAlert_Tick(int catchBusy, int mcuOk)
{
    int want;
    if (catchBusy)
    {
        sShown = 0xFF;
        return 0;
    }
    want = CtrLedAlert_Desired(0);
    if (want < 0)
        return 0;
    want = HealDesired(want);
    {
        int current = sShown;
        if (current >= 9 && current <= 11)
            current -= 8;
        if (!sShownInit || want != current)
        {
            sShownInit = 1;
            sShown = (unsigned char)want;
            if (want >= 1 && want <= 3)
                sSolidStart = CtrPlatform_Milliseconds();
            if (mcuOk)
                Apply(want);
        }
        else if (sShown >= 1 && sShown <= 3 &&
                 CtrPlatform_Milliseconds() - sSolidStart >= 3000)
        {
            sShown += 8;
            if (mcuOk)
                Apply(sShown);
        }
    }
    return want > 0;
}


/* ADHD mode speed override for battles and evolution scenes.
 *
 * sWasBattle (owned by 3ds_battle_stereo.c):
 *   bit 0    evolution scene was active on the previous frame
 *   bit 1    a slow-down session is active (saved speed is valid)
 *   bits 2-3 speed index to restore when the session ends
 *
 * A session starts when a battle starts or an evolution scene starts,
 * whichever comes first, saving the current speed and forcing 1x.
 * Entering an evolution scene while a session is already active (a
 * post-battle evolution, or the next of several evolutions) forces 1x
 * again but keeps the saved speed. The session ends, restoring the saved
 * speed, only when neither a battle nor an evolution scene is active, so a
 * battle followed by evolutions restores the pre-battle speed afterwards.
 * The player can still change speed manually during a scene.
 *
 * An evolution scene is active while sEvoStructPtr is non-NULL (set by
 * EvolutionScene / TradeEvolutionScene, cleared at the end, including
 * cancellation with B; it stays set while the move-learning summary screen
 * is open) or while CB2_BeginEvolutionScene runs (the fade before the
 * item/Rare Candy evolution scene is set up).
 */
extern unsigned char sWasBattle;
extern unsigned gLsSpeedToast;

void CtrSpeedScene_Tick(void)
{
    const u8 *m = (const u8 *)0x0076bba0;
    int *spd = (int *)0x007a7ad0;
    int inBattle = (m[0x439] & 2) != 0;
    int evo = *(const u32 *)(m + 4) == 0x001d3a34u || *(const u32 *)0x00742c38 != 0;
    int st = sWasBattle;
    int session = st & 2;
    int wasEvo = st & 1;

    if (inBattle || evo)
    {
        if (!session)
        {
            sWasBattle = (u8)(2 | ((*spd & 3) << 2) | evo);
            *spd = 0;
            gLsSpeedToast = 90;
        }
        else if (evo && !wasEvo)
        {
            sWasBattle = (u8)(st | 1);
            *spd = 0;
            gLsSpeedToast = 90;
        }
        else if (!evo && wasEvo)
        {
            sWasBattle = (u8)(st & ~1);
        }
    }
    else if (session)
    {
        *spd = (st >> 2) & 3;
        sWasBattle = 0;
        gLsSpeedToast = 90;
    }
}
