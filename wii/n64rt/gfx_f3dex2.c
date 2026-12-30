/*
 * F3DEX2 display list interpreter.
 *
 * Does the RSP's job in software (matrix stack, vertex transform, lighting,
 * culling) and the bookkeeping half of the RDP's (tiles, texture loads,
 * combiner and blender state), then hands clip-space triangles and decoded
 * textures to the platform backend through plat.h.
 *
 * Compiled against the N64 headers; knows nothing about the host.
 */
#include <ultra64.h>

#include "gfx.h"

#ifndef N64RT_EDGE_REF
#define N64RT_EDGE_REF 128 /* the alpha cut-out textures are drawn from */
#endif
#include "plat.h"

extern void *memcpy(void *, const void *, unsigned int);
extern void *memset(void *, int, unsigned int);
extern float sqrtf(float);
extern float acosf(float);

/* The N64 frame's size in pixels: 320x240 unless the game draws a larger
   frame (Perfect Dark's high resolution, 576x480): see set_screen_size. */
#define SCREEN_W (g.screenW)
#define SCREEN_H (g.screenH)

/* ------------------------------------------------------------------ */
/* State                                                                */
/* ------------------------------------------------------------------ */

#define MAX_VERTS 64
#define MTX_STACK 18
#define MAX_LIGHTS 8
#define BATCH_VERTS (3 * 128)

typedef struct {
    float x, y, z, w; /* clip space */
    float s, t;       /* S10.5 texel units * 32, after texture scale */
    unsigned char r, g, b, a;
    const float *prev; /* the same vertex's clip position in the previous frame, if known */
    unsigned int code; /* where it is: VC_ bits (vtx_code) */
    unsigned int made; /* ms, mt are for the draw state of this number (texSerial), 0: not worked out */
    float ms, mt;      /* s, t as the GPU gets them (make_vertex) */
} LoadedVtx;

/* The compiler clears every local array otherwise (-ftrivial-auto-var-init,
   for the games' code): for those filled before they are read. */
#define UNINIT __attribute__((uninitialized))

typedef struct {
    unsigned char fmt, siz, palette;
    unsigned char cms, cmt, masks, maskt, shifts, shiftt;
    unsigned short line, tmem;
    unsigned short uls, ult, lrs, lrt; /* 10.2 */
} Tile;

typedef struct {
    const unsigned char *addr; /* first byte of the loaded texels */
    unsigned int stride;       /* bytes per row; 0 = derive from tile line */
    int valid;
    unsigned int tmem, words;  /* TMEM range it occupies, in 64-bit words */
    unsigned int lineBytes;    /* TMEM bytes per row (load tile's line) */
    int noSwap;                /* LoadBlock with dxt 0: odd rows are stored as TMEM wants them */
    int screen;                /* loaded out of the picture being drawn (1) or the last one (2), from pixel sx, sy */
    int sx, sy;
} TmemLoad;
#define MAX_LOADS 16

typedef struct {
    signed char dir[3];
    unsigned char col[3];
} RtLight;

static struct {
    /* RSP */
    float modelview[MTX_STACK][4][4];
    int mvTop;
    float projection[4][4];
    float mvp[4][4];
    int mvpDirty;
    unsigned int forced[16]; /* gSPForceMatrix, as it comes in: forcedParts has a bit per quarter */
    unsigned int forcedParts;
    LoadedVtx verts[MAX_VERTS];
    unsigned int geometryMode;
    unsigned int segments[16];
    float texScaleS, texScaleT;
    int primMinLod; /* the least LOD_FRACTION in detail mode, of 255 */
    int primLod;    /* PRIM_LOD_FRAC, of 255 */
    int texOn, texTile, texLevel; /* G_TEXTURE: on, tile, mipmap levels past the first */
    float vpScale[3], vpTrans[3];
    unsigned int rdpHalf1; /* operand for G_BRANCH_Z */
    unsigned int primDepth; /* G_SETPRIMDEPTH: 15 bits, 32 times the screen depth */
    float fogMul, fogOff;  /* gSPFogPosition: fog = depth * fogMul + fogOff */
    RtLight lights[MAX_LIGHTS + 1];
    int numLights;
    float lightDirs[MAX_LIGHTS][3]; /* in model space */
    int lightsDirty;
    /* Texture generation (G_TEXTURE_GEN, environment mapping): the look-at
       X and Y vectors (gSPLookAt; eye space, as loaded) and in model space. */
    signed char lookAt[2][3];
    int lookAtSet;
    float lookAtDirs[2][3];

    /* RDP */
    unsigned int otherModeH, otherModeL;
    unsigned int combineHi, combineLo;
    unsigned char prim[4], env[4], fog[4], blend[4];
    unsigned int fillColor;
    Tile tiles[8];
    const unsigned char *timgAddr;
    unsigned char timgFmt, timgSiz;
    unsigned short timgWidth;
    TmemLoad loads[MAX_LOADS]; /* what was loaded where in TMEM */
    /* TMEM's upper half as the RDP has it for palettes: 256 entries of
       16 bits, each LOADTLUT writing its own range (a CI4 texture's palette
       number picks 16 of them, whichever load put them there). */
    unsigned char tlut[512];
    unsigned int tlutSerial; /* bumped by every LOADTLUT */
    int tlutLoaded;
    unsigned int cimgAddr, zimgAddr;
    unsigned int cimgWidth, cimgSiz;
    /* Triangles were drawn into the depth buffer (see PLAT_ZMARK); zMasked:
       a draw after them has been shown through the marks. */
    int zMarked, zMasked;

    /* derived draw state */
    int stateDirty;
    int s2dex; /* current task is for the S2DEX (sprite) microcode */
    int f3dex1; /* current task is for an F3DEX 1.x microcode (F3DEX, F3DLX): older command format */
    int fast3d; /* ... and for Fast3D, which differs from it in vertex loads and triangles */
    int f3ddkr; /* ... and for F3DDKR, Rare's Fast3D (Diddy Kong Racing) */
    float dkrMtx[4][4][4]; /* F3DDKR: matrices are kept in numbered slots */
    int dkrBillboard;      /* F3DDKR: vertices are added to vertex 0 */
    int dkrNextVtx;        /* F3DDKR: where an appended vertex load goes */
    float dkrPerspA, dkrPerspB; /* F3DDKR: depth = a * w + b of the last perspective matrix */
    int f3dpd;                  /* ... and for F3DPD, Rare's Fast3D (Perfect Dark) */
    int f3dtri4;                  /* Fast3D with F3DPD's G_TRI4 */
    int screenW, screenH;       /* see SCREEN_W */
    unsigned char pdColours[1024]; /* F3DPD: the colour table (G_COL), as the RSP copied it */
    PlatDrawState draw;
    float texW, texH;
    float texOffS, texOffT; /* tile uls/ult in texels */
    int texShiftS, texShiftT;
    int inTexRect; /* texture rectangles ignore the tile shifts here */

    PlatVtx batch[BATCH_VERTS];
    int batchCount;

    unsigned int frame;
} g;

static unsigned char unknownSeen[256];

/* Triangles shaded flat whose corners' colours differ, since the start. */
static unsigned int flatShaded;

/* per-frame statistics, logged periodically */
static struct {
    unsigned int cmds, tris, culled, clipped, drawn, texMissing, pastNear, pastFar, s2dexSkipped, f3dex1Skipped, nonFinite,
        flatCut;
    unsigned int ops[256];
} stats;

/* ------------------------------------------------------------------ */
/* Helpers                                                              */
/* ------------------------------------------------------------------ */

/* N64 addresses are segment-relative with the top bits ignored; RDRAM and the
   Wii's MEM1 both start at 0x80000000, so the result is a valid pointer. */
static void *seg_addr(unsigned int a) {
    unsigned int off = (g.segments[(a >> 24) & 0xF] + (a & 0x00FFFFFF)) & 0x00FFFFFF;
    return (void *)(0x80000000 | off);
}

/* ------------------------------------------------------------------ */
/* In-between frames (n64rt_opt_interp, settings.txt fps=60)            */
/* ------------------------------------------------------------------ */

/* Most N64 games draw 30 (or 20) pictures a second. With this option, every
   draw of a frame is recorded on its way to the GPU, and each vertex load
   (G_VTX) is matched with the same load in the previous frame: the same
   vertices by the same G_VTX command or from the same address, failing that
   the same vertices from anywhere (games that rebuild their vertex lists
   every frame, such as Harvest Moon 64, put them somewhere else each time),
   failing that (vertices the game itself moves) whatever came from the same
   address, by the same command or next in the order of drawing, taking among
   repeated uses (a model drawn several times) the nearest one.
   When the frame is presented, the recording is drawn once more (twice for a
   20-a-second game) with each matched vertex part way between its previous
   and its current position, and those pictures are shown on the retraces
   before the game's own. The game itself is untouched; it is shown one
   retrace later than without. A load with no match (scenery that came into
   view) that uses the same matrix as a matched one moves as that matrix did;
   what is left (new objects, 2D rectangles, everything after a camera cut)
   is drawn where the game put it. */
#define IP_POS 32768   /* vertices loaded per frame */
#define IP_LOADS 6144  /* G_VTX commands per frame */
#define IP_HASH 2048
#define IP_RVTX 65536  /* vertices drawn per frame */
#define IP_RECS 8192   /* draws, viewport and scissor changes per frame */
#define IP_SEARCH 48   /* candidates looked at per load */
#define IP_SEARCH_DATA 256 /* by contents: many identical pieces (floor tiles) */
/* How far a thing may move in one frame, as a part of its distance from the
   eye plus its size (measured before the division by w: on screen, the
   ground under the camera moves by whole screens, and was left behind). */
#define IP_NEAR 0.35f
#define IP_FAR 1.0f    /* the same vertices, drawn only once: there is no other */
/* How far its vertices may move around its middle, as a part of its size:
   beyond that (a wheel turned by more than about 40 degrees, a sprite turned
   to its mirror image) half way between is a squashed one, so it only moves
   along, turned as it is now. */
#define IP_SPIN 0.7f
#define IP_MTX 1024    /* different matrices per frame */
#define IP_LATE 1024   /* loads with no match per frame */

typedef struct {
    unsigned int keyA, keyB, keyC; /* G_VTX command address, vertex data address, hash of the next two */
    unsigned int shape, texture;   /* hashes of the vertices' places and of their texture coordinates */
    int pos, nextA, nextB, nextC;
    short n;
    unsigned char taken, view; /* view: whose part of the screen (ip.views) */
    short mtx;               /* the matrix it was moved with (-1: table full) */
    float cx, cy, cz, cw, size; /* where it is, in clip space, and how large */
} IpLoad;

/* A vertex of an in-between picture: one line of the data cache. */
typedef struct {
    PlatVtx v;
    const float *prev; /* where it was, NULL: it does not move */
} IpVtx;
/* In the two low bits of a triangle's first `prev`: it is left out when seen
   from behind (1), from in front (2). */
#define IP_SIDES(p) ((unsigned int)(p) & 3)
#define IP_WAS(p) ((const float *)((unsigned int)(p) & ~3u))
_Static_assert(sizeof(IpVtx) == 32 && sizeof(IpLoad) == 64, "whole cache lines");
/* A line about to be written whole: not read from memory first. */
#define LINE_ZERO(p) __asm__ volatile("dcbz 0,%0" : : "r"(p) : "memory")

typedef struct {
    float (*pos)[4];
    IpLoad *loads;
    int *headA, *headB, *headC;
    float (*mtx)[16];
    int nPos, nLoads, nMtx;
} IpFrame;

enum { IP_DRAW, IP_VIEWPORT, IP_SCISSOR };
#define IP_VIEWS 16
typedef struct {
    int kind, first, n, view;
    float a[4];
    PlatDrawState st;
} IpRec;

static struct {
    int ready; /* 0 not yet, 1 memory set aside, -1 none available */
    int on;    /* recording this frame */
    int prevOk; /* the previous frame was recorded completely */
    IpFrame fr[2];
    int cur;
    IpRec *recs;
    int nRecs;
    IpVtx *rv;
    int nRv;
    int mtxAt;                /* the current matrix's place in the frame's table */
    unsigned int mtxSerial;   /* ... found for this one of mvpSerial (0: not yet) */
    float near;               /* ip_dist's scale for the load being looked for */
    float vp[4]; /* the viewport as last set */
    unsigned int lastSwap;
    unsigned int loads, matched, pictures; /* statistics */
    short mtxPrev[IP_MTX];  /* this frame's matrices: which one it was last frame */
    short mtxLike[IP_MTX][2]; /* not known: a load drawn with it, and what that was taken for */
    struct {
        int pos, alt;
        short n, mtx;
    } late[IP_LATE];
    int nLate;
    int last;          /* the last frame's load that the latest match was with */
    int still, jumped; /* things drawn once in both frames: moved a little, a lot */
    int cut;           /* the camera is somewhere else: nothing to go between */
    unsigned int byMtx, cuts, viewCuts, spun;
    /* The viewports in use, the players' parts of a split screen: a piece of
       the level is drawn once in each, and is looked for where the same player
       saw it. One player's camera can jump alone (the race game's riders are
       put back on the track, Perfect Dark's introductions with four players),
       and that quarter was drawn half way between two places (2026-12-30). */
    struct {
        float a[4];
        unsigned int used; /* the last frame (ip.frame) with something in it */
        int still, jumped, fresh, cut;
        int was; /* in use in the last frame too */
    } views[IP_VIEWS];
    int view;
    unsigned int frame;
    short org[3]; /* x, whether there is one, z: where the game measures its vertices from (IP_ORIGIN) */
} ip;

/* A no-operation with this in its low bits: until the next one, the vertices
   are measured from (x, z) of the second word, 16 bits each, in a level that
   stands still (IP_NO_ORIGIN: as they are). Harvest Moon measures its map from the camera's tile, so all
   of it is renumbered each time the camera enters the next: every tile was
   taken for its neighbour, which had its numbers before, and the map went half
   a tile off for one picture (2026-12-30). The game's own drawing ignores it. */
#define IP_ORIGIN 0x4F5247
#define IP_NO_ORIGIN 0x80008000u

/* The in-between pictures must never cost the game its own pace. Each is a
   second drawing of the frame, and a busy scene has no time for it: the game
   then took a retrace longer, which looked like a 20-a-second game, so it got
   two of them, and never came back (both Snowboard Kids games with four
   players ran at 20 instead of 30, 2026-12-26). So the game's pace is
   measured without them first (not even recording), and when it slips by 3
   retraces or more in 16 frames with them, they stop for 8 frames to see
   whose fault it was: the game's own (a heavier scene, its new pace) or
   theirs, and then they stay away for 2 seconds, twice as long each time up
   to 16. A frame counts as one retrace late at most, so a pause to load
   something is not taken for a slip. */
#define PACE_WIN 16
#define PACE_OFF 8
#define PACE_HOLD 60
#define PACE_HOLD_MAX 480
static struct {
    unsigned char ring[PACE_WIN]; /* retraces each of the last frames took */
    unsigned int idx;
    int on, seen; /* drawing them; frames since that changed */
    int mids;     /* in-between pictures a frame */
    int base;     /* the game's own pace: retraces in 16 frames */
    int slowed;   /* the pace with them when they were stopped, 0 none */
    int hold, back; /* frames to stay without; the next such stretch */
    unsigned int stops; /* statistics */
} pace;

/* Retraces the last n frames took, each counted as `most` at most. */
static int pace_sum(int n, int most) {
    int i, sum = 0;
    for (i = 1; i <= n; i++) {
        int p = pace.ring[(pace.idx - i) % PACE_WIN];
        sum += p < most ? p : most;
    }
    return sum;
}

static void pace_reset(void) {
    pace.on = pace.seen = pace.mids = pace.slowed = pace.hold = 0;
    pace.back = PACE_HOLD;
}

/* A frame that took `period` retraces is done: how many in-between pictures
   does it get? One at 30 frames a second, two at 20, none at 60 or when the
   game is slower than 20. */
static int pace_frame(unsigned int period) {
    int n, p, late;
    pace.ring[pace.idx++ % PACE_WIN] = period > 255 ? 255 : (unsigned char)period;
    pace.seen++;
    if (pace.back == 0) pace.back = PACE_HOLD;
    if (!pace.on) {
        int now, usual;
        if (pace.hold > 0) pace.hold--;
        if (pace.seen <= PACE_OFF) return pace.mids = 0;
        /* the usual frame's length: at least half took no longer */
        for (usual = 1; usual < 255; usual++) {
            int i, k = 0;
            for (i = 1; i <= PACE_OFF; i++) k += pace.ring[(pace.idx - i) % PACE_WIN] <= usual;
            if (2 * k >= PACE_OFF) break;
        }
        now = pace_sum(PACE_OFF, usual + 1) * PACE_WIN / PACE_OFF;
        if (pace.slowed && now + 2 <= pace.slowed) {
            pace.hold = pace.back;
            pace.back = pace.back * 2 < PACE_HOLD_MAX ? pace.back * 2 : PACE_HOLD_MAX;
            pace.stops++;
        }
        pace.slowed = 0;
        if (pace.hold > 0) return pace.mids = 0;
        pace.base = now;
        pace.on = 1;
        pace.seen = 0;
    } else {
        n = pace.seen < PACE_WIN ? pace.seen : PACE_WIN;
        late = pace_sum(n, (pace.base + PACE_WIN / 2) / PACE_WIN + 1) - (pace.base * n + PACE_WIN / 2) / PACE_WIN;
        if (late >= 3) {
            pace.slowed = pace.mids > 0 ? pace.base + late * PACE_WIN / n : 0;
            pace.on = pace.seen = 0;
            return pace.mids = 0;
        }
        if (n == PACE_WIN && late <= -3) pace.base += late; /* faster again */
        if (pace.seen > 4 * PACE_HOLD) pace.back = PACE_HOLD;
    }
    p = (pace.base + PACE_WIN / 2) / PACE_WIN;
    return pace.mids = p == 2 || p == 3 ? p - 1 : 0;
}

#define IP_ABS(v) _Generic((v), double: __builtin_fabs, default: __builtin_fabsf)(v)

static unsigned int ip_hash(unsigned int k) { return ((k >> 3) ^ (k >> 13) ^ (k >> 21)) & (IP_HASH - 1); }

static void ip_setup(void) {
    unsigned int frameBytes = IP_POS * 16 + IP_LOADS * sizeof(IpLoad) + 3 * IP_HASH * sizeof(int) + IP_MTX * 64;
    unsigned int total = 2 * frameBytes + (IP_RVTX + 4) * sizeof(IpVtx) + IP_RECS * sizeof(IpRec);
    unsigned char *m = (unsigned char *)plat_alloc_mem2(total);
    int i;
    if (m == NULL) {
        ip.ready = -1;
        plat_log("n64rt gfx: no memory for in-between frames (%u KB)", total / 1024);
        return;
    }
    for (i = 0; i < 2; i++) {
        ip.fr[i].pos = (float (*)[4])m;
        m += IP_POS * 16;
        ip.fr[i].loads = (IpLoad *)m;
        m += IP_LOADS * sizeof(IpLoad);
        ip.fr[i].headA = (int *)m;
        m += IP_HASH * sizeof(int);
        ip.fr[i].headB = (int *)m;
        m += IP_HASH * sizeof(int);
        ip.fr[i].headC = (int *)m;
        m += IP_HASH * sizeof(int);
        ip.fr[i].mtx = (float (*)[16])m;
        m += IP_MTX * 64;
    }
    ip.rv = (IpVtx *)m;
    m += (IP_RVTX + 4) * sizeof(IpVtx);
    ip.recs = (IpRec *)m;
    ip.ready = 1;
    plat_log("n64rt gfx: in-between frames ready (%u KB)", total / 1024);
}

/* Stop recording this frame: it gets no in-between pictures. */
static void ip_overflow(void) {
    ip.on = 0;
    ip.prevOk = 0;
}

static int ip_same_view(const float *a, const float *b) {
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

/* The part of the screen that things are drawn in from now on. */
static void ip_view(void) {
    int i, old = -1;
    if (!ip_same_view(ip.views[ip.view].a, ip.vp)) {
        for (i = 0; i < IP_VIEWS && !ip_same_view(ip.views[i].a, ip.vp); i++)
            if ((ip.views[i].used == 0 || ip.views[i].used + 1 < ip.frame) && (old < 0 || ip.views[i].used < ip.views[old].used)) old = i;
        if (i == IP_VIEWS) {
            if (old < 0) old = 0; /* (more than any game has: it only matches worse) */
            i = old;
            memcpy(ip.views[i].a, ip.vp, sizeof(ip.vp));
            ip.views[i].used = 0;
        }
        ip.view = i;
    }
}
/* Something is drawn in it. */
static int ip_view_used(void) {
    int i = ip.view;
    if (ip.views[i].used != ip.frame) {
        ip.views[i].was = ip.views[i].used + 1 == ip.frame;
        ip.views[i].used = ip.frame;
        ip.views[i].still = ip.views[i].jumped = ip.views[i].fresh = 0;
    }
    return i;
}

static void ip_begin_frame(void) {
    IpFrame *c;
    int i;
    ip.on = n64rt_opt_interp && ip.ready > 0 && pace.mids > 0;
    if (!ip.on) {
        ip.prevOk = 0;
        return;
    }
    c = &ip.fr[ip.cur];
    c->nPos = c->nLoads = c->nMtx = 0;
    ip.nLate = ip.still = ip.jumped = ip.cut = 0;
    ip.frame++;
    for (i = 0; i < IP_VIEWS; i++) ip.views[i].cut = 0;
    ip_view();
    ip.last = -1;
    ip.org[0] = ip.org[1] = ip.org[2] = 0;
    memset(c->headA, 0xFF, IP_HASH * sizeof(int));
    memset(c->headB, 0xFF, IP_HASH * sizeof(int));
    memset(c->headC, 0xFF, IP_HASH * sizeof(int));
    ip.nRecs = ip.nRv = 0;
    ip.mtxSerial = 0;
    /* The GPU's viewport carries over from the last frame. */
    ip.recs[0].kind = IP_VIEWPORT;
    memcpy(ip.recs[0].a, ip.vp, sizeof(ip.vp));
    ip.nRecs = 1;
}

static float ip_apart(const float *a, const float *b) {
    return IP_ABS(a[0] - b[0]) + IP_ABS(a[1] - b[1]) + IP_ABS(a[3] - b[3]);
}

/* How far load m of the last frame is from this one (IP_NEAR), and in *v the
   same with two of its vertices counted too: a kart's left and right wheels
   are the same sprite about the same middle, mirrored. */
static float ip_dist(const IpFrame *p, const IpLoad *m, const IpLoad *l, float *v) {
    const float (*now)[4] = (const float (*)[4])ip.fr[ip.cur].pos;
    float k = ip.near;
    float d = (IP_ABS(m->cx - l->cx) + IP_ABS(m->cy - l->cy) + IP_ABS(m->cw - l->cw)) * k;
    int off = (int)(m - p->loads) - ip.last - 1;
    *v = d + (ip_apart(p->pos[m->pos], now[l->pos]) +
              ip_apart(p->pos[m->pos + l->n / 2], now[l->pos + l->n / 2])) * k;
    /* Equally near (sprites, measured about their own middle): the one next
       in the last frame's order. */
    *v += 1e-5f * (off < 0 ? (off < -100 ? 100 : -off) : off > 100 ? 100 : off);
    return d;
}

/* The same vertices, by which: 0 the command's address, 1 the vertices'
   address, 2 their contents alone. */
static int ip_find(const IpFrame *p, unsigned int key, int which, const IpLoad *l) {
    const int *heads = which == 0 ? p->headA : which == 1 ? p->headB : p->headC;
    int j = heads[ip_hash(key)];
    int best = -1, tries = 0, maxTries = which == 2 ? IP_SEARCH_DATA : IP_SEARCH, anyView = !ip.views[l->view].was;
    float bestD = 1e9f, bestV = 1e9f;
    while (j >= 0 && tries < maxTries) {
        const IpLoad *m = &p->loads[j];
        unsigned int mk = which == 0 ? m->keyA : which == 1 ? m->keyB : m->keyC;
        if (mk == key && m->n == l->n && m->keyC == l->keyC && (anyView || m->view == l->view)) {
            tries++;
            if (!m->taken) {
                float v, d = ip_dist(p, m, l, &v);
                if ((d < IP_NEAR) != (bestD < IP_NEAR) ? d < IP_NEAR : v < bestV) {
                    bestV = v;
                    bestD = d;
                    best = j;
                }
            }
        }
        j = which == 0 ? m->nextA : which == 1 ? m->nextB : m->nextC;
    }
    if (best >= 0 && which < 2 && tries == 1 && p->loads[best].keyB == l->keyB) {
        int solid = l->cw != 1.0f; /* (the score and the map stay when the camera jumps) */
        if (bestD < IP_NEAR) {
            ip.still++;
            ip.views[l->view].still += solid;
        } else if (which == 1) {
            /* Drawn once in the last frame, so this is it, however far. (By
               the command's address it may have been drawn elsewhere too:
               the arrow on Diddy Kong Racing's map and the racers' dots.) */
            ip.jumped++;
            ip.views[l->view].jumped += solid;
            return bestD < IP_FAR ? best : -1;
        }
    }
    return bestD < IP_NEAR ? best : -1;
}

/* The game moved the vertices but not their texture, or the other way round. */
static int ip_akin(const IpLoad *m, const IpLoad *l) {
    return m->n == l->n && (m->view == l->view || !ip.views[l->view].was) && (m->texture == l->texture || m->shape == l->shape);
}

/* Other vertices than any in the last frame: the game moved them itself. The
   nearest of what was at the same address, what the same command drew and
   what came next in the last frame's order, which counts double: a game with
   two copies of its moving models, used in turn (Diddy Kong Racing's karts),
   has them at another address every frame. */
static int ip_guess(const IpFrame *p, const IpLoad *l) {
    int best = -1, k, j, tries;
    float bestV = 1e9f, v;
    for (k = 1; k <= 3; k++) {
        const IpLoad *m = &p->loads[ip.last + k];
        if (ip.last + k >= p->nLoads) break;
        if (m->taken || !ip_akin(m, l) || ip_dist(p, m, l, &v) >= IP_NEAR * 0.5f) continue;
        if (k == 1) v *= 0.5f;
        if (v < bestV) {
            bestV = v;
            best = ip.last + k;
        }
    }
    for (k = 0; k < 2; k++)
        for (tries = 0, j = k ? p->headA[ip_hash(l->keyA)] : p->headB[ip_hash(l->keyB)]; j >= 0 && tries < IP_SEARCH;
             j = k ? p->loads[j].nextA : p->loads[j].nextB) {
            const IpLoad *m = &p->loads[j];
            if (!ip_akin(m, l) || (k ? m->keyA != l->keyA : m->keyB != l->keyB)) continue;
            tries++;
            if (!m->taken && ip_dist(p, m, l, &v) < IP_NEAR * 0.5f && v < bestV) {
                bestV = v;
                best = j;
            }
        }
    return best;
}

/* The current matrix's place in the frame's table. */
static unsigned int mvpSerial = 1; /* counts the changes of g.mvp */
static int ip_find_matrix(IpFrame *c) {
    int k, j;
    const float *now = (const float *)g.mvp;
    float moved[16];
    if (ip.org[1]) { /* the one that goes with the level's own numbers */
        memcpy(moved, g.mvp, 48);
        for (j = 0; j < 4; j++) moved[12 + j] = now[12 + j] - ip.org[0] * now[j] - ip.org[2] * now[8 + j];
        now = moved;
    }
    for (k = c->nMtx - 1; k >= 0 && k >= c->nMtx - 16; k--) {
        for (j = 0; j < 16 && c->mtx[k][j] == now[j]; j++)
            ;
        if (j == 16) return k;
    }
    if (c->nMtx >= IP_MTX) return -1;
    memcpy(c->mtx[c->nMtx], now, 64);
    ip.mtxPrev[c->nMtx] = -1;
    ip.mtxLike[c->nMtx][0] = -1;
    return c->nMtx++;
}
static int ip_matrix(IpFrame *c) {
    if (ip.mtxSerial != mvpSerial) {
        ip.mtxAt = ip_find_matrix(c);
        ip.mtxSerial = mvpSerial;
    }
    return ip.mtxAt;
}

/* m = inverse(a) * b, for row vectors: from where a puts a point to where b
   puts it. 0 if a has no inverse. */
static int ip_carry(const float *a, const float *b, double m[4][4]) {
    double t[4][8];
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            t[i][j] = a[i * 4 + j];
            t[i][j + 4] = b[i * 4 + j];
        }
    /* a * m = b, solved for m */
    for (k = 0; k < 4; k++) {
        int best = k;
        for (i = k + 1; i < 4; i++)
            if (IP_ABS(t[i][k]) > IP_ABS(t[best][k])) best = i;
        if (IP_ABS(t[best][k]) < 1e-9) return 0;
        if (best != k)
            for (j = 0; j < 8; j++) {
                double x = t[k][j];
                t[k][j] = t[best][j];
                t[best][j] = x;
            }
        for (i = 0; i < 4; i++) {
            double f;
            if (i == k) continue;
            f = t[i][k] / t[k][k];
            for (j = k; j < 8; j++) t[i][j] -= f * t[k][j];
        }
    }
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) m[i][j] = t[i][j + 4] / t[i][i];
    return 1;
}

static void ip_moved(double m[4][4], const float *v, float *o) {
    int j;
    for (j = 0; j < 4; j++) o[j] = (float)(v[0] * m[0][j] + v[1] * m[1][j] + v[2] * m[2][j] + v[3] * m[3][j]);
}

/* How things drawn with the matrix `mt` moved, when all that is known is that
   `l`, drawn with it, looks like `was` of the last frame. The two matrices may
   not go together: Tony Hawk swaps a piece of the floor for a copy measured
   from another point, and what had no partner in it went 145 units down for
   one picture (the floor vanished for 1/60 s, 2026-12-30). So of these two
   and of the pairs that are sure, nearest in the drawing order first (the
   rest of the level moves alike: it is the camera that moves), the one that
   takes `l` to where `was` is; failing all, only along. */
#define IP_LIKE 12
static void ip_carry_like(const IpFrame *c, const IpFrame *p, int mt, double m[4][4]) {
    const IpLoad *l = &c->loads[ip.mtxLike[mt][0]], *was = &p->loads[ip.mtxLike[mt][1]];
    float at[4], to[4], move, bestE;
    double t[4][4];
    int d, side, tried = 0, i, j;
    at[0] = l->cx, at[1] = l->cy, at[2] = l->cz, at[3] = l->cw;
    move = IP_ABS(was->cx - l->cx) + IP_ABS(was->cy - l->cy) + IP_ABS(was->cw - l->cw);
    bestE = move * 0.5f + (IP_ABS(l->cw) + l->size) * 0.002f;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) m[i][j] = i == j;
    if (IP_ABS(l->cw) > 1e-3f) {
        m[3][0] = (was->cx - l->cx) / l->cw;
        m[3][1] = (was->cy - l->cy) / l->cw;
        m[3][2] = (was->cz - l->cz) / l->cw;
        m[3][3] = was->cw / l->cw;
    }
    for (d = 0; d < c->nMtx && tried < IP_LIKE; d++)
        for (side = 0; side < (d ? 2 : 1); side++) {
            int k = side ? mt + d : mt - d, of;
            float e;
            if (k < 0 || k >= c->nMtx) continue;
            of = d ? ip.mtxPrev[k] : was->mtx;
            if (of < 0 || !ip_carry(c->mtx[k], p->mtx[of], t)) continue;
            tried++;
            ip_moved(t, at, to);
            e = IP_ABS(to[0] - was->cx) + IP_ABS(to[1] - was->cy) + IP_ABS(to[3] - was->cw);
            if (e < bestE) {
                bestE = e;
                memcpy(m, t, sizeof(t));
            }
        }
}

/* Test builds set it (script line "stamp"): the frame's number, for the log. */
unsigned int (*n64rt_log_cuts)(void);

/* The frame is complete: is it a camera cut, and where were the loads that
   found no partner. */
static void ip_finish(void) {
    IpFrame *c = &ip.fr[ip.cur], *p = &ip.fr[ip.cur ^ 1];
    int i, k, of = -1, ok = 0;
    double m[4][4];
    if (!ip.on || !ip.prevOk) return;
    ip.cut = ip.jumped > ip.still;
    for (i = 0; i < IP_VIEWS; i++)
        if (ip.views[i].used == ip.frame) {
            ip.views[i].cut = ip.views[i].jumped > ip.views[i].still;
            ip.viewCuts += ip.views[i].cut;
            if (n64rt_log_cuts != NULL && ip.views[i].jumped + ip.views[i].fresh > ip.views[i].still)
                plat_log("n64rt gfx: in-between: frame %u, view %d (%d %d, %d x %d): %d still, %d jumped, %d new%s",
                         n64rt_log_cuts(), i, (int)ip.views[i].a[0], (int)ip.views[i].a[1], (int)ip.views[i].a[2],
                         (int)ip.views[i].a[3], ip.views[i].still, ip.views[i].jumped, ip.views[i].fresh,
                         ip.cut ? ", all cut" : ip.views[i].cut ? ", cut" : "");
        }
    if (ip.cut) {
        ip.cuts++;
        return;
    }
    for (i = 0; i < ip.nLate; i++) {
        int mt = ip.late[i].mtx;
        if (mt < 0 || (ip.mtxPrev[mt] < 0 && ip.mtxLike[mt][0] < 0)) continue;
        if (mt != of) {
            of = mt;
            ok = 1;
            if (ip.mtxPrev[mt] >= 0) ok = ip_carry(c->mtx[mt], p->mtx[ip.mtxPrev[mt]], m);
            else ip_carry_like(c, p, mt, m);
        }
        if (!ok) continue;
        ip.byMtx++;
        for (k = 0; k < ip.late[i].n; k++) ip_moved(m, c->pos[ip.late[i].pos + k], c->pos[ip.late[i].alt + k]);
    }
}

/* After a G_VTX: remember where its vertices are, and find them last frame. */
static void ip_load(unsigned int cmdAddr, unsigned int dataAddr, const Vtx *data, int v0, int n) {
    unsigned int dataHash, shape = 2166136261u, texture = 2166136261u;
    IpFrame *c = &ip.fr[ip.cur], *p = &ip.fr[ip.cur ^ 1];
    IpLoad *l;
    float sx = 0.0f, sy = 0.0f, sz = 0.0f, sw = 0.0f, size = 0.0f, spin = 0.0f;
    unsigned int orgX = (unsigned int)ip.org[0] << 16;
    int i, h, best = -1, known = ip.org[1];
    float (*pos)[4];

    if (n <= 0) return;
    if (c->nLoads >= IP_LOADS || c->nPos + n > IP_POS) {
        ip_overflow();
        return;
    }
    pos = &c->pos[c->nPos];
    /* Not their colours: a game's lights change those every frame, and
       the walls were taken for their neighbours. */
    for (i = 0; i < n; i++) {
        const Vtx_t *v = &data[i].v;
        const LoadedVtx *lv = &g.verts[v0 + i];
        float *o = pos[i], x = lv->x, y = lv->y, z = lv->z, w = lv->w;
        shape = (shape ^ (*(const unsigned int *)&v->ob[0] + orgX)) * 16777619u; /* x and y */
        shape = ((shape ^ (shape >> 15)) ^ (unsigned short)(v->ob[2] + ip.org[2])) * 16777619u;
        texture = (texture ^ *(const unsigned int *)&v->tc[0]) * 16777619u;
        texture ^= texture >> 15;
        if (((unsigned int)o & 31) == 0) LINE_ZERO(o);
        o[0] = x;
        o[1] = y;
        o[2] = z;
        o[3] = w;
        sx += x;
        sy += y;
        sz += z;
        sw += w;
    }
    dataHash = shape ^ (texture * 31u);
    l = &c->loads[c->nLoads];
    LINE_ZERO(l);
    LINE_ZERO((char *)l + 32);
    l->shape = shape;
    l->texture = texture;
    l->keyA = cmdAddr;
    l->keyB = dataAddr;
    l->keyC = dataHash;
    l->pos = c->nPos;
    l->n = n;
    l->taken = 0;
    l->view = (unsigned char)ip_view_used();
    {
        float cx = sx / n, cy = sy / n, cw = sw / n;
        l->cx = cx;
        l->cy = cy;
        l->cz = sz / n;
        l->cw = cw;
        for (i = 0; i < n; i++) {
            const float *o = pos[i];
            size += __builtin_fabsf(o[0] - cx) + __builtin_fabsf(o[1] - cy) + __builtin_fabsf(o[3] - cw);
        }
        l->size = size / n;
        ip.near = 1.0f / (__builtin_fabsf(cw) + l->size + 0.01f);
    }
    l->mtx = (short)ip_matrix(c);
    h = ip_hash(cmdAddr);
    l->nextA = c->headA[h];
    c->headA[h] = c->nLoads;
    h = ip_hash(dataAddr);
    l->nextB = c->headB[h];
    c->headB[h] = c->nLoads;
    h = ip_hash(dataHash);
    l->nextC = c->headC[h];
    c->headC[h] = c->nLoads;
    c->nLoads++;
    c->nPos += n;
    ip.loads++;

    if (!ip.prevOk) return;
    best = ip_find(p, cmdAddr, 0, l);
    if (best < 0) best = ip_find(p, dataAddr, 1, l);
    if (best < 0) best = ip_find(p, dataHash, 2, l);
    /* (With an origin given, one not found is one that was not in view.) */
    if (best < 0 && !known) best = ip_guess(p, l);
    if (best >= 0) {
        IpLoad *m = &p->loads[best];
        m->taken = 1;
        ip.last = best;
        ip.matched++;
        if (l->mtx >= 0 && m->mtx >= 0 && ip.mtxPrev[l->mtx] < 0) {
            /* The same places in the model, so the two matrices go together. */
            if (m->shape == l->shape) ip.mtxPrev[l->mtx] = m->mtx;
            else if (ip.mtxLike[l->mtx][0] < 0) {
                ip.mtxLike[l->mtx][0] = (short)(c->nLoads - 1);
                ip.mtxLike[l->mtx][1] = (short)best;
            }
        }
        if (n > 1) {
            float cx = l->cx, cy = l->cy, cw = l->cw, mx = m->cx, my = m->cy, mw = m->cw;
            for (i = 0; i < n; i++) {
                const float *o = pos[i], *q = p->pos[m->pos + i];
                spin += __builtin_fabsf(o[0] - cx - q[0] + mx) + __builtin_fabsf(o[1] - cy - q[1] + my) +
                        __builtin_fabsf(o[3] - cw - q[3] + mw);
            }
        }
        if (n > 1 && spin > IP_SPIN * n * l->size && c->nPos + n <= IP_POS) {
            for (i = 0; i < n; i++) {
                const float *o = c->pos[l->pos + i];
                float *w = c->pos[c->nPos + i];
                w[0] = o[0] - l->cx + m->cx;
                w[1] = o[1] - l->cy + m->cy;
                w[2] = o[2] - l->cz + m->cz;
                w[3] = o[3] - l->cw + m->cw;
                g.verts[v0 + i].prev = w;
            }
            c->nPos += n;
            ip.spun++;
        } else
            for (i = 0; i < n; i++) g.verts[v0 + i].prev = p->pos[m->pos + i];
    } else if (ip.nLate < IP_LATE && c->nPos + n <= IP_POS) {
        ip.views[l->view].fresh += l->cw != 1.0f;
        /* Where it was is worked out when the frame is complete (ip_finish);
           until then, and if nothing is found, where it is. */
        ip.late[ip.nLate].pos = l->pos;
        ip.late[ip.nLate].alt = c->nPos;
        ip.late[ip.nLate].n = (short)n;
        ip.late[ip.nLate].mtx = l->mtx;
        ip.nLate++;
        memcpy(c->pos[c->nPos], c->pos[l->pos], n * 16);
        for (i = 0; i < n; i++) g.verts[v0 + i].prev = c->pos[c->nPos + i];
        c->nPos += n;
    }
#ifdef N64RT_IP_LOG
    /* Debug: the loads of the frames around test frame N64RT_IP_LOG that
       found no partner, or one far off. */
    {
        extern unsigned int plat_test_frame(void);
        unsigned int f = plat_test_frame();
        if (f + 1 >= N64RT_IP_LOG && f <= N64RT_IP_LOG + 1) {
            int j, same = 0;
            float d = -1.0f;
            for (j = 0; j < p->nLoads; j++) same += p->loads[j].keyC == dataHash && p->loads[j].n == n;
            if (best >= 0)
                d = (IP_ABS(p->loads[best].cx - l->cx) + IP_ABS(p->loads[best].cy - l->cy) +
                     IP_ABS(p->loads[best].cw - l->cw)) / (IP_ABS(l->cw) + l->size + 0.01f);
            if (best < 0 || d > 0.1f || n == 1)
                plat_log("IPLOG %u load %d cmd %08x data %08x n %d mtx %d at %.2f %.2f %.2f size %.2f %s %d (%.2f %.2f %.2f) d %.3f same last frame %d",
                         f, c->nLoads - 1, cmdAddr, dataAddr, n, l->mtx, l->cx, l->cy, l->cw, l->size,
                         best < 0 ? "NONE" : "was", best, best < 0 ? 0.0f : p->loads[best].cx,
                         best < 0 ? 0.0f : p->loads[best].cy, best < 0 ? 0.0f : p->loads[best].cw, d, same);
        }
    }
#endif
}

static IpRec *ip_rec(int kind) {
    if (ip.nRecs >= IP_RECS) {
        ip_overflow();
        return NULL;
    }
    ip.recs[ip.nRecs].kind = kind;
    return &ip.recs[ip.nRecs++];
}

/* Everything the interpreter sends to the GPU goes through these three. */
/* The game's scissor box. What reaches the GPU is the scissor clipped to the
   viewport: the RSP clips triangles to the view, so on the N64 nothing is
   drawn outside the viewport even where the scissor allows it (Pilotwings 64
   draws its 3D view into a viewport smaller than the screen; on the GPU, sky
   triangles reaching past it filled the margin). Rectangles are drawn with
   a full-screen viewport, so only the scissor applies to them, as on the RDP. */
static int gameScissor[4] = { 0, 0, 320, 240 };

/* The frame's size from the video mode (N64RT_VI_SIZE, osViSetMode), taken
   at the next display list; it replaces the guess from full-frame scissors. */
static volatile int viSizeW, viSizeH, viSized;
void n64rt_gfx_vi_size(int w, int h) {
    if (w != viSizeW || h != viSizeH) plat_log("n64rt gfx: video mode frame %dx%d", w, h);
    viSizeH = h;
    viSizeW = w;
    viSized = 1;
}

static void apply_clip(void) {
    int x0 = gameScissor[0], y0 = gameScissor[1], x1 = gameScissor[2], y1 = gameScissor[3];
    int vx0 = (int)(ip.vp[0] + 0.5f), vy0 = (int)(ip.vp[1] + 0.5f);
    int vx1 = (int)(ip.vp[0] + ip.vp[2] + 0.5f), vy1 = (int)(ip.vp[1] + ip.vp[3] + 0.5f);
    if (ip.vp[2] > 0 && ip.vp[3] > 0) {
        if (vx0 > x0) x0 = vx0;
        if (vy0 > y0) y0 = vy0;
        if (vx1 < x1) x1 = vx1;
        if (vy1 < y1) y1 = vy1;
        if (x1 < x0) x1 = x0;
        if (y1 < y0) y1 = y0;
    }
    plat_gfx_scissor(x0, y0, x1, y1);
    if (ip.on) {
        IpRec *r = ip_rec(IP_SCISSOR);
        if (r) {
            r->a[0] = x0;
            r->a[1] = y0;
            r->a[2] = x1;
            r->a[3] = y1;
        }
    }
}

static void out_viewport(float x, float y, float w, float h) {
    plat_gfx_viewport(x, y, w, h);
    ip.vp[0] = x;
    ip.vp[1] = y;
    ip.vp[2] = w;
    ip.vp[3] = h;
    if (ip.on) {
        IpRec *r = ip_rec(IP_VIEWPORT);
        if (r) memcpy(r->a, ip.vp, sizeof(ip.vp));
        ip_view();
    }
    apply_clip();
}

/* The lowest scissor edge of the current display task (else the last one
   set): the RDP writes no line below it, so a read-back stops there. Turok
   2's 480 x 360 frames are in a mode the VI shows 392 lines of; reading
   back 392 overran the last frame buffer into the game's heap. */
static int taskScissorY1;

static void out_scissor(int x0, int y0, int x1, int y1) {
    if (y1 > taskScissorY1) taskScissorY1 = y1;
    gameScissor[0] = x0;
    gameScissor[1] = y0;
    gameScissor[2] = x1;
    gameScissor[3] = y1;
    apply_clip();
}

/* Frame buffers the game has shown (n64rt_gfx_note_framebuffer), as RDRAM
   addresses like the colour image's. */
static unsigned int shownFb[4];
static int is_shown_fb(unsigned int a) {
    int i;
    for (i = 0; i < 4; i++)
        if (shownFb[i] == a) return 1;
    return 0;
}
/* The shown frame buffer (of size bytes) that holds address a, 0 if none. Of
   the last two shown, the nearest below a: they lie end to end, and size
   counts lines a shorter one does not have. The older two only then: buffers
   moved away from can overlap the new ones (Perfect Dark's levels). */
static unsigned int shown_fb_at(unsigned int a, unsigned int size) {
    unsigned int fb = 0;
    int i;
    for (i = 0; i < 4 && (i < 2 || fb == 0); i++)
        if (shownFb[i] != 0 && a >= shownFb[i] && a < shownFb[i] + size && shownFb[i] > fb) fb = shownFb[i];
    return fb;
}

/* The frame buffer this task draws into (the first shown one it sets), and
   the last task's. A frame is copied out of the GPU when the game swaps, but
   a game that runs late can draw two frames before it swaps again (Tony
   Hawk's Pro Skater swaps the frame before last, so after a slow frame it
   drew the next two with no swap between): both went into the one picture,
   the second over the first (the floor and the skater missing). A task that
   starts on another frame buffer than the last one, with nothing copied out
   since, ends the last picture first, as a swap would. Only what earlier
   tasks drew counts: a game may draw into other memory at the start of
   every frame, before it sets the frame buffer, and that is not a
   frame (counted, every such frame was copied out twice: black frames). */
static unsigned int taskFb, prevTaskFb, trisBeforeTask;
/* The frame buffer the picture on the GPU is for, and the one the last
   picture copied out was for (0: not known); the one last swapped to. */
static unsigned int pictureFb, copiedFb, swappedFb;
void (*n64rt_gfx_frame_unshown)(void);
/* See G_SETCIMG: a frame buffer whose picture is still only on the GPU, and
   the rows texture rectangles covered in other memory since (0: none). */
static unsigned int pendingFb, pendingFbWidth;
static int offscreenDrawn;

/* Something wrote depth since the platform's clear at the end of the last
   frame (see fill_rect). */
static int depthWritten;

#ifdef N64RT_KEEP_EMPTY
/* A frame in which the game draws nothing leaves its frame buffer as it was
   on the N64: a game that copies its last picture into both buffers and then
   sends empty lists while it loads keeps that picture on screen. The port
   clears after each frame, and showed black. */
static int frameDrew;
#endif

/* Games that read the picture they are drawing as a texture (LoadTile out of
   the colour image): it is only on the GPU, which copies it to a texture
   (plat_gfx_screen_tex) before the first such draw and again once anything
   else was drawn. pictureBegun: something was drawn since the last swap;
   before that the frame buffer's memory holds what the game itself put
   there. */
static int pictureBegun, screenCopyOld, screenLoads;
/* Effects that go over the picture row by row (a LoadBlock and a rectangle
   for each: Perfect Dark's night vision, scanners, CamSpy) may draw on the
   rows they are done with in between. Only a row drawn on since the copy
   needs a new one, not every row (up to 220 copies a frame): the N64 rows
   drawn on, and the row a load reads (-1: a tile, any rows). */
static float drawnY0, drawnY1;
static int screenRow = -1;

/* v[n]: what to draw now. rv[rn]: what the in-between pictures draw from it
   (whole triangles; v has them cut where they leave the view), NULL: those
   already at ip.rv[ip.nRv] (rec_triangle). */
static void out_draw(const PlatDrawState *st, const PlatVtx *v, int n, const PlatVtx *rv, int rn) {
    PlatDrawState again UNINIT;
    if (n > 0) {
        if (!st->tex_screen) {
            float y0 = 0.0f, y1 = 1e6f;
            if (st->ortho && n == 6) { /* a rectangle */
                float a = (1.0f - v[0].y / v[0].w) * (SCREEN_H * 0.5f), b = a;
                int i;
                for (i = 1; i < 6; i++) {
                    float y = (1.0f - v[i].y / v[i].w) * (SCREEN_H * 0.5f);
                    if (y < a) a = y;
                    if (y > b) b = y;
                }
                y0 = a;
                y1 = b;
            }
            if (!screenCopyOld || y0 < drawnY0) drawnY0 = y0;
            if (!screenCopyOld || y1 > drawnY1) drawnY1 = y1;
            pictureBegun = screenCopyOld = 1;
        } else if (screenCopyOld &&
                   (screenRow < 0 || (drawnY0 < screenRow + 0.99f && drawnY1 > screenRow + 0.01f))) {
            again = *st;
            again.tex_screen = 2;
            st = &again;
            screenCopyOld = 0;
        }
    }
    if (n > 0) plat_gfx_draw(st, v, n);
    if (st->z_write && n > 0) depthWritten = 1;
#ifdef N64RT_KEEP_EMPTY
    if (n > 0) frameDrew = 1;
#endif
    if (ip.on && rn > 0) {
        IpRec *r;
        int i;
        if (ip.nRv + rn > IP_RVTX) {
            ip_overflow();
            return;
        }
        r = ip_rec(IP_DRAW);
        if (r == NULL) return;
        r->first = ip.nRv;
        r->n = rn;
        r->view = ip.view;
        r->st = *st;
        if (rv)
            for (i = 0; i < rn; i++) {
                IpVtx *o = &ip.rv[ip.nRv + i];
                LINE_ZERO(o);
                o->v = rv[i];
                o->prev = NULL;
            }
        ip.nRv += rn;
    }
}

/* In-between triangles are cut at the view's edges after they are moved
   (clip_and_emit does the same for the game's own): cut first, the new
   corners had no place in the last frame and stayed where they were while
   the others moved, which stretched the piece into bars and lines
   (Snowboard Kids 2's start gate, 2026-12-25), and a corner moved behind the
   eye went to the GPU, which draws wild triangles from those on the Wii. */
#define GUARD 2.0f
static float plane_dist(const PlatVtx *v, int plane, float eye) {
    switch (plane) {
        case -1: return v->w - eye;
        case 0: return v->z + v->w;
        case 1: return GUARD * v->w + v->x;
        case 2: return GUARD * v->w - v->x;
        case 3: return GUARD * v->w + v->y;
        case 4: return GUARD * v->w - v->y;
        default: return v->w - v->z;
    }
}
static int mid_outside(const PlatVtx *v, int far) {
    float k = GUARD * v->w;
    return v->w <= 0.0f || v->z + v->w < -0.001f * v->w || v->x < -k || v->x > k || v->y < -k || v->y > k ||
           (far && v->z > v->w);
}
/* A triangle cut by the near plane (part 0), or the part between the eye and
   that plane (part 1), as triangles into out (24 at most). */
static int mid_cut(const PlatVtx *tri, int part, int far, float eye, PlatVtx *out) {
    PlatVtx buf[2][10] UNINIT;
    int n = 3, cur = 0, plane, i, k = 0;
    memcpy(buf[0], tri, 3 * sizeof(PlatVtx));
    for (plane = part ? -1 : 0; plane < (far ? 6 : 5); plane++) {
        const PlatVtx *in = buf[cur];
        PlatVtx *o = buf[cur ^ 1];
        float d[10] UNINIT;
        int m = 0, outside = 0;
        for (i = 0; i < n; i++) {
            d[i] = plane_dist(&in[i], plane, eye);
            if (part && plane == 0) d[i] = -d[i];
            if (d[i] < 0.0f) outside++;
        }
        if (outside == 0) continue;
        if (outside == n) return 0;
        for (i = 0; i < n; i++) {
            int j = (i + 1) % n;
            if (d[i] >= 0.0f) o[m++] = in[i];
            if ((d[i] >= 0.0f) != (d[j] >= 0.0f)) {
                /* from the inside end, so neighbours meet (clip_and_emit) */
                const PlatVtx *a = d[i] >= 0.0f ? &in[i] : &in[j], *b = d[i] >= 0.0f ? &in[j] : &in[i];
                float t = d[i] >= 0.0f ? d[i] / (d[i] - d[j]) : d[j] / (d[j] - d[i]);
                o[m].x = a->x + (b->x - a->x) * t;
                o[m].y = a->y + (b->y - a->y) * t;
                o[m].z = a->z + (b->z - a->z) * t;
                o[m].w = a->w + (b->w - a->w) * t;
                o[m].s = a->s + (b->s - a->s) * t;
                o[m].t = a->t + (b->t - a->t) * t;
                o[m].r = (unsigned char)(a->r + (b->r - a->r) * t + 0.5f);
                o[m].g = (unsigned char)(a->g + (b->g - a->g) * t + 0.5f);
                o[m].b = (unsigned char)(a->b + (b->b - a->b) * t + 0.5f);
                o[m].a = (unsigned char)(a->a + (b->a - a->a) * t + 0.5f);
                m++;
            }
        }
        n = m;
        cur ^= 1;
    }
    for (i = 1; i + 1 < n; i++) {
        out[k++] = buf[cur][0];
        out[k++] = buf[cur][i];
        out[k++] = buf[cur][i + 1];
    }
    return k;
}

extern int n64rt_no_flat_cut;
static void mid_draw(const IpRec *r, float f) {
    static PlatVtx tmp[BATCH_VERTS + 24];
    int j, i, n = 0, ortho = r->st.ortho, far = g.fast3d && !ortho;
    const IpVtx *v = &ip.rv[r->first];
    for (j = 0; j + 3 <= r->n; j += 3, v += 3) {
        PlatVtx *to = &tmp[n];
        int cut = 0, sides = IP_SIDES(v[0].prev);
        /* The next triangle but one, and where the next one was, on their
           way from memory while this one is worked out. */
        __builtin_prefetch(v + 6);
        __builtin_prefetch(v + 7);
        __builtin_prefetch(v + 8);
        __builtin_prefetch(v[3].prev);
        __builtin_prefetch(v[4].prev);
        __builtin_prefetch(v[5].prev);
        for (i = 0; i < 3; i++) {
            const float *p = IP_WAS(v[i].prev);
            PlatVtx *o = &to[i];
            float x = v[i].v.x, y = v[i].v.y, z = v[i].v.z, w = v[i].v.w;
            if (p) {
                x = p[0] + (x - p[0]) * f;
                y = p[1] + (y - p[1]) * f;
                z = p[2] + (z - p[2]) * f;
                w = p[3] + (w - p[3]) * f;
            }
            if (ortho) {
                float lim = w * 0.9999f;
                if (p && z < -lim) z = -lim;
            }
            o->x = x;
            o->y = y;
            o->z = z;
            o->w = w;
            o->s = v[i].v.s;
            o->t = v[i].v.t;
            *(unsigned int *)&o->r = *(const unsigned int *)&v[i].v.r; /* and g, b, a */
            if (!ortho && mid_outside(o, far)) cut = 1;
        }
        /* Which side is seen, here and not where the game's picture has it: a
           camera that goes through the plane of a wall (Perfect Dark's circles
           the players before a match) was still behind it, and the wall's back
           hid everything for one picture (2026-12-30). */
        if (sides) {
            float det = to[0].x * (to[1].y * to[2].w - to[2].y * to[1].w) -
                        to[1].x * (to[0].y * to[2].w - to[2].y * to[0].w) +
                        to[2].x * (to[0].y * to[1].w - to[1].y * to[0].w);
            if (sides == 1 ? !(det > 0.0f) : !(det < 0.0f)) continue;
        }
        if (!cut) {
            n += 3;
        } else {
            PlatVtx t[3] UNINIT;
            memcpy(t, to, sizeof(t));
            n += mid_cut(t, 0, far, 0.0f, &tmp[n]);
#ifdef N64RT_UCODE_NON
            /* the part past the near plane, its depth at the plane (draw_triangle) */
            if (!n64rt_no_flat_cut && (t[0].z < -t[0].w || t[1].z < -t[1].w || t[2].z < -t[2].w)) {
                PlatVtx part[24] UNINIT;
                float wn = r->st.persp_a > -1.0f ? -r->st.persp_b / (r->st.persp_a + 1.0f) : 0.0f;
                int m = mid_cut(t, 1, 0, wn > 0.0f && wn < 1e6f ? wn * 0.01f : 0.001f, part);
                if (m > 0) {
                    PlatDrawState st = r->st;
                    if (n > 0) plat_gfx_draw(&r->st, tmp, n);
                    n = 0;
                    st.at_near = 1;
                    plat_gfx_draw(&st, part, m);
                }
            }
#endif
        }
        if (n + 24 > BATCH_VERTS) {
            plat_gfx_draw(&r->st, tmp, n);
            n = 0;
        }
    }
    if (n > 0) plat_gfx_draw(&r->st, tmp, n);
}

/* Draw the recorded frame k/of of the way from the previous one to it. */
static unsigned int usMidDraw;
static void ip_draw_mid(int k, int of) {
    float f = ip.cut ? 1.0f : (float)k / (float)of;
    int i;
    unsigned int from = plat_time_us();
    for (i = 0; i < ip.nRecs; i++) {
        const IpRec *r = &ip.recs[i];
        switch (r->kind) {
            case IP_VIEWPORT: plat_gfx_viewport(r->a[0], r->a[1], r->a[2], r->a[3]); break;
            case IP_SCISSOR: plat_gfx_scissor((int)r->a[0], (int)r->a[1], (int)r->a[2], (int)r->a[3]); break;
            default: mid_draw(r, ip.views[r->view].cut ? 1.0f : f); break;
        }
    }
    /* Leave the GPU's viewport as the game's frame left it. */
    plat_gfx_viewport(ip.vp[0], ip.vp[1], ip.vp[2], ip.vp[3]);
    ip.pictures++;
    usMidDraw += plat_time_us() - from;
}


/* The batch's triangles whole, for the in-between pictures: how many
   vertices, from ip.rv[ip.nRv] on. */
static int recCount;

static void flush_batch(void) {
    if (g.batchCount > 0 || recCount > 0) {
        out_draw(&g.draw, g.batch, g.batchCount, NULL, recCount);
        g.batchCount = recCount = 0;
    }
}

/* Any state change that affects drawing goes through here first. */
static void state_changed(void) {
    if (!g.stateDirty) {
        flush_batch();
        g.stateDirty = 1;
    }
}

static void mtx_identity(float m[4][4]) {
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) m[i][j] = (i == j) ? 1.0f : 0.0f;
}

static void mtx_mul(float out[4][4], float a[4][4], float b[4][4]) {
    float tmp[4][4] UNINIT;
    int i, j;
    if (out == b) { /* (out may be a: it is read a row at a time) */
        memcpy(tmp, b, sizeof(tmp));
        b = tmp;
    }
    for (i = 0; i < 4; i++) {
        float a0 = a[i][0], a1 = a[i][1], a2 = a[i][2], a3 = a[i][3];
        for (j = 0; j < 4; j++) out[i][j] = a0 * b[0][j] + a1 * b[1][j] + a2 * b[2][j] + a3 * b[3][j];
    }
}

/* N64 fixed-point matrix: 16 signed integer halves then 16 fraction halves. */
static void mtx_from_n64(float out[4][4], const void *src) {
    const short *ip = (const short *)src;
    const unsigned short *fp = (const unsigned short *)src + 16;
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            int v = ((int)ip[i * 4 + j] << 16) | fp[i * 4 + j];
            out[i][j] = (float)v * (1.0f / 65536.0f);
        }
}

/* ------------------------------------------------------------------ */
/* Texture decoding and cache                                           */
/* ------------------------------------------------------------------ */

/* TMEM is 4 KB: 8192 texels of 4 bits, the most one load can hold. */
#define MAX_TEXELS 16384
#define TEX_CACHE_SIZE 4096 /* power of two; as many as gfx_gx.c has slots for */
#define TEX_KEEP_FRAMES 120

typedef struct {
    unsigned int hash;
    unsigned int id; /* 0 = empty */
    unsigned int lastFrame;
} TexEntry;

static TexEntry texCache[TEX_CACHE_SIZE];
static unsigned char texRgba[MAX_TEXELS * 4];

static unsigned int hash_bytes(unsigned int h, const unsigned char *p, unsigned int n) {
    /* A cache line at a time, the next but one on its way from memory. */
    while (n >= 32) {
        const unsigned int *w = (const unsigned int *)p;
        int i;
        __builtin_prefetch(p + 64);
        for (i = 0; i < 8; i++) {
            h = (h ^ w[i]) * 0x01000193u;
            h ^= h >> 15;
        }
        p += 32;
        n -= 32;
    }
    while (n >= 4) {
        h = (h ^ (((unsigned int)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3])) * 0x01000193u;
        h ^= h >> 15;
        p += 4;
        n -= 4;
    }
    while (n--) h = (h ^ *p++) * 0x01000193u;
    return h;
}

static void put5551(unsigned char *o, unsigned int c) {
    unsigned int r = (c >> 11) & 0x1F, gr = (c >> 6) & 0x1F, b = (c >> 1) & 0x1F;
    o[0] = (r << 3) | (r >> 2);
    o[1] = (gr << 3) | (gr >> 2);
    o[2] = (b << 3) | (b >> 2);
    o[3] = (c & 1) ? 255 : 0;
}

/* A palette entry: RGBA 5551, or intensity and alpha (8 bits each) when the
   game's lookup table type is IA16 (Perfect Dark's fonts). */
static void put_pal(unsigned char *o, const unsigned char *p) {
    if ((g.otherModeH & (3 << G_MDSFT_TEXTLUT)) == G_TT_IA16) {
        o[0] = o[1] = o[2] = p[0];
        o[3] = p[1];
    } else {
        put5551(o, (p[0] << 8) | p[1]);
    }
}

static void decode_texture(const Tile *tile, const unsigned char *src, unsigned int stride,
                           int w, int h, const unsigned char *pal) {
    int x, y;
    for (y = 0; y < h; y++) {
        const unsigned char *row = src + y * stride;
        unsigned char *o = texRgba + y * w * 4;
        for (x = 0; x < w; x++, o += 4) {
            unsigned int v, i, a;
            switch (tile->siz) {
                case G_IM_SIZ_4b:
                    v = (row[x >> 1] >> ((x & 1) ? 0 : 4)) & 0xF;
                    if (tile->fmt == G_IM_FMT_CI) {
                        put_pal(o, pal + (tile->palette * 16 + v) * 2);
                    } else if (tile->fmt == G_IM_FMT_IA) {
                        i = (v >> 1) * 255 / 7;
                        o[0] = o[1] = o[2] = i;
                        o[3] = (v & 1) ? 255 : 0;
                    } else {
                        i = v * 17;
                        o[0] = o[1] = o[2] = o[3] = i;
                    }
                    break;
                case G_IM_SIZ_8b:
                    v = row[x];
                    if (tile->fmt == G_IM_FMT_CI) {
                        put_pal(o, pal + v * 2);
                    } else if (tile->fmt == G_IM_FMT_IA) {
                        i = (v >> 4) * 17;
                        o[0] = o[1] = o[2] = i;
                        o[3] = (v & 0xF) * 17;
                    } else {
                        o[0] = o[1] = o[2] = o[3] = v;
                    }
                    break;
                case G_IM_SIZ_16b:
                    v = (row[x * 2] << 8) | row[x * 2 + 1];
                    if (tile->fmt == G_IM_FMT_IA) {
                        o[0] = o[1] = o[2] = v >> 8;
                        o[3] = v & 0xFF;
                    } else {
                        put5551(o, v);
                    }
                    break;
                default: /* 32b */
                    a = x * 4;
                    o[0] = row[a];
                    o[1] = row[a + 1];
                    o[2] = row[a + 2];
                    o[3] = row[a + 3];
                    break;
            }
        }
    }
}

static unsigned int bytes_for_row(int siz, int w) {
    switch (siz) {
        case G_IM_SIZ_4b: return (w + 1) / 2;
        case G_IM_SIZ_8b: return w;
        case G_IM_SIZ_16b: return w * 2;
        default: return w * 4;
    }
}

/* Returns a platform texture id for the texture currently bound to `tile`. */
/* The load whose TMEM range holds this tile's first texel, adjusted to start
   at that texel. */
static const TmemLoad *find_load(const Tile *tile, TmemLoad *out) {
    int i;
    for (i = 0; i < MAX_LOADS; i++) {
        const TmemLoad *l = &g.loads[i];
        if (l->valid && tile->tmem >= l->tmem && tile->tmem < l->tmem + l->words) {
            unsigned int delta = (tile->tmem - l->tmem) * 8;
            *out = *l;
            if (delta && l->stride && l->lineBytes) {
                out->addr += (delta / l->lineBytes) * l->stride + delta % l->lineBytes;
            } else {
                out->addr += delta;
            }
            return out;
        }
    }
    out->valid = 0;
    return out;
}

/* Size of the texture a tile samples. A tile with a wrap mask addresses its
   texels modulo 2^mask whatever its declared size (games declare huge tiles
   for repeating ground textures), so the texture is that 2^mask pattern,
   repeated or mirrored. Without a mask, or when the declared size is no
   larger than the pattern, the tile is its declared size, clamped at the edges. */
static int tile_extent(int hi, int lo, int mask, int cm) {
    int ext = ((hi - lo) >> 2) + 1;
    if (mask == 0) return ext;
    if ((cm & G_TX_CLAMP) && ext <= (1 << mask)) return ext;
    return 1 << mask;
}

static int wrap_mode_for(int hi, int lo, int mask, int cm) {
    int ext = ((hi - lo) >> 2) + 1;
    if (mask == 0 || ((cm & G_TX_CLAMP) && ext <= (1 << mask))) return PLAT_WRAP_CLAMP;
    return (cm & G_TX_MIRROR) ? PLAT_WRAP_MIRROR : PLAT_WRAP_REPEAT;
}

/* Whether the colour combiner reads TEXEL1 in the cycles that run. */
static int combiner_uses_texel1(unsigned int hi, unsigned int lo, int twoCycle) {
    int cyc;
    for (cyc = twoCycle ? 0 : 1; cyc < 2; cyc++) {
        int ca, cb, cc, cd, aa, ab, ac, ad;
        if (cyc == 0) {
            ca = (hi >> 20) & 0xF; cc = (hi >> 15) & 0x1F; aa = (hi >> 12) & 7; ac = (hi >> 9) & 7;
            cb = (lo >> 28) & 0xF; cd = (lo >> 15) & 7; ab = (lo >> 12) & 7; ad = (lo >> 9) & 7;
        } else {
            ca = (hi >> 5) & 0xF; cc = hi & 0x1F;
            cb = (lo >> 24) & 0xF; aa = (lo >> 21) & 7; ac = (lo >> 18) & 7;
            cd = (lo >> 6) & 7; ab = (lo >> 3) & 7; ad = lo & 7;
        }
        /* The second cycle of two-cycle mode reads the next tile as TEXEL0,
           and as TEXEL1 the first tile again (see setup_tev in gfx_gx.c):
           Tony Hawk brightens its surfaces with that, and the next tile then
           holds whatever was in it. */
        if (twoCycle && cyc == 1) {
            if (ca == 1 || cb == 1 || cc == 1 || cc == 8 || cd == 1 || aa == 1 || ab == 1 || ac == 1 || ad == 1) return 1;
        } else if (ca == 2 || cb == 2 || cc == 2 || cc == 9 || cd == 2 || aa == 2 || ab == 2 || ac == 2 || ad == 2) {
            return 1;
        }
    }
    return 0;
}

/* Whether it reads PRIM_LOD_FRAC (C only: 14 for the colour, 6 for alpha). */
static int combiner_uses_prim_lod(unsigned int hi, unsigned int lo, int twoCycle) {
    if (twoCycle && (((hi >> 15) & 0x1F) == 14 || ((hi >> 9) & 7) == 6)) return 1;
    return (hi & 0x1F) == 14 || ((lo >> 18) & 7) == 6;
}

/* Texture coordinate scale of a tile shift (as for vertices below). */
static float shift_factor(int shift) {
    if (shift == 0) return 1.0f;
    return shift <= 10 ? 1.0f / (float)(1 << shift) : (float)(1 << (16 - shift));
}

#ifndef G_TL_LOD
#define G_TL_LOD (1 << 16)
#endif

/* Mipmaps. With texture LOD on (G_TL_LOD) the RDP picks, per pixel, the
   tile of the level that fits the texture's size on screen: tile + l for
   level l, each half the last, its S,T shifted down by l. In two-cycle mode
   it reads levels l and l + 1 as TEXEL0 and TEXEL1, and the combiner blends
   them by LOD_FRACTION; in one-cycle mode TEXEL0 is level l. That is the
   Wii GPU's mipmapping (trilinear filtering for the blend), so the levels
   are put into one mipmapped texture and the GPU picks and blends them;
   without, every surface drew its full-size level. Seen in Banjo-Kazooie,
   Perfect Dark, Pilotwings 64 and Tony Hawk (one small object there); the
   pictures change little at the tests' size (2026-12-18).

   Returns how the combiner reads the levels: 2 = it blends TEXEL0 and
   TEXEL1 by LOD_FRACTION in the first cycle (rewritten to read TEXEL0,
   now blended by the GPU), 1 = it reads TEXEL0 alone, 0 = something the
   GPU's mipmaps do not express (left as it was). */
static int mip_combiner(unsigned int *hi, unsigned int *lo, int twoCycle) {
    unsigned int h = *hi, l = *lo;
    int blend = 0;
    if (twoCycle) {
        int ca = (h >> 20) & 0xF, cc = (h >> 15) & 0x1F, aa = (h >> 12) & 7, ac = (h >> 9) & 7;
        int cb = (l >> 28) & 0xF, cd = (l >> 15) & 7, ab = (l >> 12) & 7, ad = (l >> 9) & 7;
        if (ca == 2 && cb == 1 && cc == 13 && cd == 1) { /* (TEXEL1 - TEXEL0) * LOD_FRACTION + TEXEL0 */
            /* (0 - 0) * 0 + TEXEL0 */
            h = (h & ~((0xFu << 20) | (0x1Fu << 15))) | (15u << 20) | (31u << 15);
            l = (l & ~(0xFu << 28)) | (15u << 28);
            blend = 1;
        }
        if (aa == 2 && ab == 1 && ac == 0 && ad == 1) {
            h = (h & ~((7u << 12) | (7u << 9))) | (7u << 12) | (7u << 9);
            l = (l & ~(7u << 12)) | (7u << 12);
            blend = 1;
        }
        /* TEXEL1's alpha beside blended colours (a game's walls): the next
           level's, or in detail mode the texture's rather than its grain's.
           The blend of the levels' alphas is as near. */
        if (blend && aa == 6 && ab == 7 && ac == 2 && ad == 7) h = (h & ~(7u << 9)) | (1u << 9);
    }
    /* What is left may not read TEXEL1, nor TEXEL0 in the second cycle of
       two (the next level there, not a blend the GPU can give). */
    if (combiner_uses_texel1(h, l, twoCycle)) return 0;
    *hi = h;
    *lo = l;
    return blend ? 2 : 1;
}

static void evict_older(unsigned int keepFrames);
static unsigned int lookup_texture_once(const Tile *tile, int *outW, int *outH, int *full);

/* A texture for the tile, decoded and cached. When the GPU's texture slots
   or the cache are full (textures whose palette
   changes every frame fill them within the frames they are kept), every
   texture not used in this frame is dropped and it is tried once more. */
static unsigned int lookup_texture(const Tile *tile, int *outW, int *outH) {
    int full = 0;
    unsigned int id = lookup_texture_once(tile, outW, outH, &full);
    if (id == 0 && full) {
        evict_older(0);
        full = 0;
        id = lookup_texture_once(tile, outW, outH, &full);
        if (id == 0 && full) {
            /* Drawn without it: a white or flat-coloured shape. */
            static int told;
            if (!told++) plat_log("n64rt gfx: no room for a texture at frame %u", g.frame);
        }
    }
    return id;
}

static unsigned int lookup_texture_once(const Tile *tile, int *outW, int *outH, int *full) {
    /* A colour-indexed texture with TLUT mode off: the RDP reads its texels
       as intensities (Perfect Dark's sky draws one; looked up in whatever
       palette was loaded it came out as pink stripes). */
    Tile asIntensity;
    if (tile->fmt == G_IM_FMT_CI && ((g.otherModeH >> G_MDSFT_TEXTLUT) & 3) == 0) {
        asIntensity = *tile;
        asIntensity.fmt = G_IM_FMT_I;
        tile = &asIntensity;
    }
    /* The other way round: with TLUT mode on, the RDP looks every 4- and
       8-bit texel up in the palette, whatever the tile's format (I4 menu
       labels in Elmo's Letter Adventure, RGBA-marked 4-bit pictures in
       Banjo-Kazooie and Perfect Dark; read by their format they came out grey
       or all but invisible). */
    else if (tile->fmt != G_IM_FMT_CI && tile->fmt != G_IM_FMT_YUV &&
             (tile->siz == G_IM_SIZ_4b || tile->siz == G_IM_SIZ_8b) &&
             ((g.otherModeH >> G_MDSFT_TEXTLUT) & 3) != 0) {
        asIntensity = *tile;
        asIntensity.fmt = G_IM_FMT_CI;
        tile = &asIntensity;
    }
    TmemLoad found;
    const TmemLoad *load = find_load(tile, &found);
    int w = tile_extent(tile->lrs, tile->uls, tile->masks, tile->cms);
    int h = tile_extent(tile->lrt, tile->ult, tile->maskt, tile->cmt);
    /* 16-bit texels with TLUT mode on: the RDP looks their high byte up in
       the palette. One game draws its sea so, an 8-bit image through 16-bit
       tiles; read as colours it was green instead of navy (2026-12-25).
       Turned into an 8-bit image of those bytes. */
    static unsigned char highBytes[4096];
    Tile asIndex;
    int byHighByte = tile->siz == G_IM_SIZ_16b && tile->fmt != G_IM_FMT_YUV && tile->line != 0 && g.tlutLoaded &&
                     ((g.otherModeH >> G_MDSFT_TEXTLUT) & 3) != 0 && load->valid && !load->screen && w > 0 && h > 0 &&
                     w * h <= (int)sizeof(highBytes);
    if (byHighByte) {
        unsigned int line = tile->line * 8, row = load->stride ? load->stride : line;
        unsigned int end = (load->tmem + load->words - tile->tmem) * 8;
        int s, t;
        for (t = 0; t < h; t++)
            for (s = 0; s < w; s++) {
                /* A tile wider than its line runs on into the next row. Odd
                   rows are read with the halves of each word swapped, and
                   were loaded so unless the load had dxt 0. */
                unsigned int in = (unsigned int)t * line + (unsigned int)s * 2, at;
                unsigned int swap = ((unsigned int)t ^ (load->noSwap ? 0 : in / line)) & 1;
                at = in ^ (swap << 2);
                highBytes[t * w + s] = at < end ? load->addr[at / line * row + at % line] : 0;
            }
        asIndex = *tile;
        asIndex.fmt = G_IM_FMT_CI;
        asIndex.siz = G_IM_SIZ_8b;
        asIndex.line = 1; /* not 0; the stride below is what counts */
        tile = &asIndex;
        found.addr = highBytes;
        found.stride = (unsigned int)w;
        found.noSwap = 0;
        load = &found;
        {
            static int told;
            if (!told++)
                plat_log("n64rt gfx: 16-bit texels looked up in the palette by their high byte at frame %u (%d x %d)",
                         g.frame, w, h);
        }
    }
    unsigned int rowBytes, stride, hash, slot, i, palBytes = 0;
    static unsigned char unswapped[4096 + 64];
    const unsigned char *src = load->addr;
    /* TLUT entries sit one per TMEM word from word 256; the palette base is
       where entry 0 would be. */
    const unsigned char *pal = g.tlutLoaded ? g.tlut : NULL;

    if (!load->valid || w <= 0 || h <= 0) return 0;
    /* A tile with a line of 0 reads row 0 for every T: the RDP steps from
       one row to the next by the line (Turok 2's menu letters take their
       shading from a 16 x 16 tile of line 0, one colour per column; read
       row by row it striped them). One row, clamped or repeated, samples
       the same. */
    if (tile->line == 0 && h > 1) h = 1;

    rowBytes = bytes_for_row(tile->siz, w);
    stride = load->stride;
    if (stride == 0) {
        /* LoadBlock: rows are packed at the tile's line size (64-bit words;
           32-bit textures count half because TMEM splits them). */
        stride = tile->line * 8 * (tile->siz == G_IM_SIZ_32b ? 2 : 1);
        /* A tile wider than its line reads past the end of each row into the
           next, as the RDP does (Perfect Dark's font: 32 texels wide, a line
           of 16, only the left part drawn). */
        if (stride == 0) stride = rowBytes;
        /* A tile may be declared taller than what was loaded (Pilotwings
           64's font: 432 x 128 declared, 19 rows loaded): only loaded rows
           exist in TMEM. */
        if (load->words && stride) {
            int rows = (int)((load->words * 8 + stride - 1) / stride);
            if (rows > 0 && h > rows) h = rows;
        }
    }
    if (w * h > MAX_TEXELS) return 0;
    /* Undo the odd rows' pre-swap (see cmd_load): the RDP swaps the 32-bit
       halves of each TMEM word, which is 4 bytes of the image, or for 32-bit
       textures (split across the two TMEM halves, two bytes of each texel in
       each) two texels, 8 bytes. Diddy Kong Racing's sprites are 32-bit
       textures loaded this way. Done only when the bytes are needed
       (hashing, or decoding on a cache miss). */
    int needUnswap = load->noSwap && h > 1 && stride % (tile->siz == G_IM_SIZ_32b ? 16 : 8) == 0 &&
                     (unsigned int)h * stride <= sizeof(unswapped);
#define UNSWAP()                                                                                    \
    do {                                                                                            \
        if (needUnswap && src != unswapped) {                                                       \
            int y_;                                                                                 \
            unsigned int x_, half_ = tile->siz == G_IM_SIZ_32b ? 8 : 4;                             \
            memcpy(unswapped, load->addr, (unsigned int)h * stride);                                \
            for (y_ = 1; y_ < h; y_ += 2) {                                                         \
                unsigned char *row_ = unswapped + y_ * stride, tmp_[8];                             \
                for (x_ = 0; x_ + 2 * half_ <= stride; x_ += 2 * half_) {                           \
                    memcpy(tmp_, row_ + x_, half_);                                                 \
                    memcpy(row_ + x_, row_ + x_ + half_, half_);                                    \
                    memcpy(row_ + x_ + half_, tmp_, half_);                                         \
                }                                                                                   \
            }                                                                                       \
            src = unswapped;                                                                        \
        }                                                                                           \
    } while (0)

    if (tile->fmt == G_IM_FMT_CI) {
        if (pal == NULL) return 0;
        if (tile->siz == G_IM_SIZ_4b) {
            pal += tile->palette * 32;
            palBytes = 32;
        } else {
            palBytes = 512;
        }
    }

    {
        /* Hashing every texture on every use was the busiest code in a Diddy
           Kong Racing race. Within one frame the same source is hashed once:
           the game changes texture memory between frames, not while its
           display list is being drawn. */
        static struct {
            const unsigned char *addr, *pal;
            unsigned int frame, hash;
            unsigned short w, h, stride, rowBytes, palBytes;
            unsigned char fmt, siz, noSwap, tlut;
            unsigned int tlutSerial;
        } memo[256];
        unsigned int tlut = (g.otherModeH >> G_MDSFT_TEXTLUT) & 3;
        unsigned int m = (((unsigned int)load->addr >> 3) ^ ((unsigned int)pal >> 5) ^ (unsigned int)w ^
                          ((unsigned int)h << 3)) & 255;
        if (!byHighByte && memo[m].frame == g.frame + 1 && memo[m].addr == load->addr && memo[m].pal == pal &&
            memo[m].w == w && memo[m].h == h && memo[m].stride == stride && memo[m].rowBytes == rowBytes &&
            memo[m].palBytes == palBytes && memo[m].fmt == tile->fmt && memo[m].siz == tile->siz &&
            memo[m].noSwap == load->noSwap && memo[m].tlut == tlut &&
            (palBytes == 0 || memo[m].tlutSerial == g.tlutSerial)) {
            hash = memo[m].hash;
        } else {
            UNSWAP();
            hash = 0x811C9DC5u ^ (tile->fmt << 24) ^ (tile->siz << 16) ^ (w << 8) ^ h;
            for (i = 0; i < (unsigned int)h; i++) hash = hash_bytes(hash, src + i * stride, rowBytes);
            if (palBytes) {
                hash = hash_bytes(hash, pal, palBytes);
                hash ^= tlut; /* the palette's format */
            }
            if (hash == 0) hash = 1;
            memo[m].addr = load->addr;
            memo[m].pal = pal;
            memo[m].w = w;
            memo[m].h = h;
            memo[m].stride = stride;
            memo[m].rowBytes = rowBytes;
            memo[m].palBytes = palBytes;
            memo[m].fmt = tile->fmt;
            memo[m].siz = tile->siz;
            memo[m].noSwap = load->noSwap;
            memo[m].tlut = tlut;
            memo[m].tlutSerial = g.tlutSerial;
            memo[m].hash = hash;
            /* + 1: never matches the zeroed table. 0: highBytes has other
               bytes the next time. */
            memo[m].frame = byHighByte ? 0 : g.frame + 1;
        }
    }

    *outW = w;
    *outH = h;

    slot = hash & (TEX_CACHE_SIZE - 1);
    for (i = 0; i < TEX_CACHE_SIZE; i++) {
        TexEntry *e = &texCache[(slot + i) & (TEX_CACHE_SIZE - 1)];
        if (e->id != 0 && e->hash == hash) {
            e->lastFrame = g.frame;
            return e->id;
        }
        if (e->id == 0) {
            if (tile->fmt == G_IM_FMT_CI && tile->siz == G_IM_SIZ_4b) {
                /* decode_texture indexes the palette by tile->palette itself */
                UNSWAP();
                decode_texture(tile, src, stride, w, h, pal - tile->palette * 32);
            } else {
                UNSWAP();
                decode_texture(tile, src, stride, w, h, pal);
            }
#ifdef N64RT_TEX_TRACE
            /* Debug: every texture decoded, with its average colour. */
            {
                unsigned int k, n = (unsigned int)(w * h), sr = 0, sg = 0, sb = 0;
                for (k = 0; k < n; k++) {
                    sr += texRgba[k * 4];
                    sg += texRgba[k * 4 + 1];
                    sb += texRgba[k * 4 + 2];
                }
                plat_log("TEX f%u timg %08x src %08x pal %08x fmt %u siz %u %dx%d tilepal %u tmem %u line %u avg %u %u %u",
                         g.frame, (unsigned)g.timgAddr, (unsigned)load->addr, (unsigned)pal, tile->fmt, tile->siz, w, h,
                         tile->palette, tile->tmem, tile->line, sr / n, sg / n, sb / n);
            }
#endif
            e->id = plat_gfx_tex_create(texRgba, w, h);
            if (e->id == 0) { /* no GPU texture slot or memory */
                *full = 1;
                return 0;
            }
            e->hash = hash;
            e->lastFrame = g.frame;
            return e->id;
        }
    }
    *full = 1;
    return 0; /* cache full */
}
#undef UNSWAP

static void evict_older(unsigned int keepFrames) {
    unsigned int i;
    int freed = 0;
    for (i = 0; i < TEX_CACHE_SIZE; i++) {
        TexEntry *e = &texCache[i];
        if (e->id != 0 && g.frame - e->lastFrame > keepFrames) {
            plat_gfx_tex_destroy(e->id);
            freed++;
        }
    }
    if (freed) {
        /* Open addressing cannot delete single entries safely: rebuild. */
        static TexEntry keep[TEX_CACHE_SIZE];
        unsigned int n = 0, j;
        for (i = 0; i < TEX_CACHE_SIZE; i++)
            if (texCache[i].id != 0 && g.frame - texCache[i].lastFrame <= keepFrames)
                keep[n++] = texCache[i];
        memset(texCache, 0, sizeof(texCache));
        for (j = 0; j < n; j++) {
            unsigned int slot = keep[j].hash & (TEX_CACHE_SIZE - 1);
            while (texCache[slot].id != 0) slot = (slot + 1) & (TEX_CACHE_SIZE - 1);
            texCache[slot] = keep[j];
        }
    }
}

static void evict_textures(void) {
    evict_older(TEX_KEEP_FRAMES);
}

/* ------------------------------------------------------------------ */
/* Draw state derivation                                                */
/* ------------------------------------------------------------------ */

static void update_mvp(void) {
    if (g.mvpDirty) {
        mtx_mul(g.mvp, g.modelview[g.mvTop], g.projection);
        g.mvpDirty = 0;
        if (++mvpSerial == 0) mvpSerial = 1;
    }
}

static unsigned int texSerial = 1; /* counts the draw states */
static void update_draw_state(void) {
    PlatDrawState *d = &g.draw;
    unsigned int oml = g.otherModeL;
    unsigned int cycle = g.otherModeH & (3 << G_MDSFT_CYCLETYPE);
    int zprim = (g.otherModeL & G_ZS_PRIM) != 0;
    int zb = zprim || (g.geometryMode & G_ZBUFFER) != 0;
    /* Blender inputs of the cycle that blends with the framebuffer: the only
       cycle in one-cycle mode, the second in two-cycle mode (where the first
       typically mixes in fog). */
    int bshift = (cycle == G_CYC_2CYCLE) ? 0 : 2;
    unsigned int combineHi, combineLo; /* g's, or as mip_combiner rewrote them */
    int detail;
    unsigned int bp = (oml >> (28 + bshift)) & 3, ba = (oml >> (24 + bshift)) & 3, bm = (oml >> (20 + bshift)) & 3,
                 bb = (oml >> (16 + bshift)) & 3;

    d->tex_id = 0;
    d->tex1_id = 0;
    d->tex_screen = 0;
    /* Detail mode (G_TD_DETAIL with texture LOD on): the first tile is a
       fine grain, blended over the texture only where that is drawn larger
       than life; the texture itself starts at the next tile. Drawn as the
       texture, the grain covered a level's walls. */
    detail = g.texOn && !g.inTexRect && (g.otherModeH & G_TL_LOD) && (g.otherModeH & (3 << 17)) == (2 << 17);
    if (g.texOn) {
        const Tile *tile = &g.tiles[(g.texTile + detail) & 7];
        int w = 0, h = 0;
        TmemLoad from;
        float sw, sh, sx0, sy0;
        if (screenLoads && find_load(tile, &from)->valid && from.screen &&
            (d->tex_id = plat_gfx_screen_tex(from.screen == 2, &sw, &sh, &sx0, &sy0)) != 0) {
            d->tex_screen = from.screen == 1; /* the last frame's does not change while drawing */
            screenRow = from.stride == 0 ? from.sy : -1;
            g.texW = sw;
            g.texH = sh;
            g.texOffS = tile->uls * 0.25f - from.sx - sx0;
            g.texOffT = tile->ult * 0.25f - from.sy - sy0;
            g.texShiftS = tile->shifts;
            g.texShiftT = tile->shiftt;
            d->wrap_s = d->wrap_t = PLAT_WRAP_CLAMP;
        } else if ((d->tex_id = lookup_texture(tile, &w, &h)) != 0) {
            g.texW = (float)w;
            g.texH = (float)h;
            g.texOffS = tile->uls * 0.25f;
            g.texOffT = tile->ult * 0.25f;
            g.texShiftS = tile->shifts;
            g.texShiftT = tile->shiftt;
            d->wrap_s = wrap_mode_for(tile->lrs, tile->uls, tile->masks, tile->cms);
            d->wrap_t = wrap_mode_for(tile->lrt, tile->ult, tile->maskt, tile->cmt);
        }
    }
    d->tex_linear = (g.otherModeH & (3 << G_MDSFT_TEXTFILT)) != G_TF_POINT;
    d->tex_mip = 0;
    combineHi = g.combineHi;
    combineLo = g.combineLo;
#ifndef N64RT_NO_MIPMAPS
    /* Mipmaps (mip_combiner), when the levels are the plain halving chain:
       sharpen and detail modes, and a shifted first level, are not done. */
    if (d->tex_id != 0 && !d->tex_screen && !g.inTexRect && (g.texLevel > 0 || detail) && (g.otherModeH & G_TL_LOD) &&
        (detail || (g.otherModeH & (3 << 17)) == 0) /* G_MDSFT_TEXTDETAIL */ && g.texShiftS == 0 && g.texShiftT == 0) {
        unsigned int hi = combineHi, lo = combineLo;
        int how = mip_combiner(&hi, &lo, cycle == G_CYC_2CYCLE);
        if (how != 0) {
            unsigned int ids[8];
            int n = 1, w0 = (int)g.texW, h0 = (int)g.texH;
            ids[0] = d->tex_id;
            while (n <= g.texLevel && n < 8) {
                const Tile *t = &g.tiles[(g.texTile + detail + n) & 7];
                int wl = 0, hl = 0, ew = w0 >> n, eh = h0 >> n;
                unsigned int id;
                if (t->shifts != n || t->shiftt != n || (ew < 1 && eh < 1)) break;
                id = lookup_texture(t, &wl, &hl);
                if (id == 0 || wl != (ew < 1 ? 1 : ew) || hl != (eh < 1 ? 1 : eh)) break;
                ids[n++] = id;
            }
            if (detail) {
                /* With no smaller level the texture is drawn as it is. */
                combineHi = hi;
                combineLo = lo;
            }
            if (n > 1 || detail) {
                unsigned int mip = 0;
                if (detail && how == 2) {
                    const Tile *t0 = &g.tiles[g.texTile];
                    int gw = 0, gh = 0;
                    PlatGrain gr;
                    memset(&gr, 0, sizeof(gr));
                    gr.id = lookup_texture(t0, &gw, &gh);
                    if (gr.id != 0) {
                        float h = d->tex_linear ? 0.5f : 0.0f;
                        float ks = shift_factor(t0->shifts), kt = shift_factor(t0->shiftt);
                        gr.scale[0] = g.texW * ks / gw;
                        gr.scale[1] = g.texH * kt / gh;
                        gr.offset[0] = ((g.texOffS - h) * ks + h - t0->uls * 0.25f) / gw;
                        gr.offset[1] = ((g.texOffT - h) * kt + h - t0->ult * 0.25f) / gh;
                        gr.wrap_s = wrap_mode_for(t0->lrs, t0->uls, t0->masks, t0->cms);
                        gr.wrap_t = wrap_mode_for(t0->lrt, t0->ult, t0->maskt, t0->cmt);
                        gr.tex_wrap_s = d->wrap_s;
                        gr.tex_wrap_t = d->wrap_t;
                        gr.least = (g.primMinLod & 31) / 32.0f;
                        mip = plat_gfx_tex_grain(ids, n, &gr);
                    }
                }
                if (mip == 0 && n > 1) mip = plat_gfx_tex_mip(ids, n);
                if (mip != 0) {
                    d->tex_id = mip;
                    d->tex_mip = how == 2 ? 1 : -1;
                    combineHi = hi;
                    combineLo = lo;
                }
            }
            {
                static int told;
                if (!told++)
                    plat_log("n64rt gfx: mipmaps at frame %u: %d of %d levels from %dx%d, %s", g.frame, n,
                             g.texLevel + 1, w0, h0, n < 2 ? "not usable" : how == 2 ? "blended" : "nearest level");
            }
        }
    }
#endif
    if (d->tex_id != 0 && combiner_uses_texel1(combineHi, combineLo, cycle == G_CYC_2CYCLE) &&
        (g.otherModeH & G_TL_LOD) && !(g.otherModeH & (2 << 17)) && (g.texLevel == 0 || g.inTexRect)) {
        /* Texture LOD on with one level (a rectangle has no more, whatever
           G_TEXTURE said): the RDP is always at the last level, and reads
           that for TEXEL1 too, not the next tile (angrylion's tcoord.c). The
           game never set the next tile up for this surface: Elmo's undersea
           levels drew their seaweed and ground with whatever was in it.
           Without a second texture the TEV reads the first for both. */
        static int told;
        if (!told++) plat_log("n64rt gfx: one texture level, read for TEXEL1 too, from frame %u", g.frame);
    } else if (d->tex_id != 0 && combiner_uses_texel1(combineHi, combineLo, cycle == G_CYC_2CYCLE)) {
        /* TEXEL1 is the next tile (Dr. Mario 64's panels: colour from one
           texture, transparency from another). Both tiles share the
           primitive's S,T; each applies its own shift and origin. */
        const Tile *tile1 = &g.tiles[(g.texTile + detail + 1) & 7];
        int w1 = 0, h1 = 0;
        unsigned int id1 = lookup_texture(tile1, &w1, &h1);
        if (id1 != 0) {
            float h = d->tex_linear ? 0.5f : 0.0f;
            float k0s = g.inTexRect ? 1.0f : shift_factor(g.texShiftS), k0t = g.inTexRect ? 1.0f : shift_factor(g.texShiftT);
            float k1s = g.inTexRect ? 1.0f : shift_factor(tile1->shifts), k1t = g.inTexRect ? 1.0f : shift_factor(tile1->shiftt);
            float off1s = tile1->uls * 0.25f, off1t = tile1->ult * 0.25f;
            d->tex1_id = id1;
            d->wrap1_s = wrap_mode_for(tile1->lrs, tile1->uls, tile1->masks, tile1->cms);
            d->wrap1_t = wrap_mode_for(tile1->lrt, tile1->ult, tile1->maskt, tile1->cmt);
            d->tex1_scale[0] = g.texW * k1s / (k0s * w1);
            d->tex1_scale[1] = g.texH * k1t / (k0t * h1);
            d->tex1_offset[0] = ((g.texOffS - h) * k1s / k0s + h - off1s) / w1;
            d->tex1_offset[1] = ((g.texOffT - h) * k1t / k0t + h - off1t) / h1;
        } else {
            static int warned;
            if (warned++ < 3) {
                plat_log("n64rt gfx: TEXEL1 tile %d not found (fmt %d siz %d tmem %03x line %d, %d..%d x %d..%d)",
                         (g.texTile + 1) & 7, tile1->fmt, tile1->siz, tile1->tmem, tile1->line, tile1->uls >> 2,
                         tile1->lrs >> 2, tile1->ult >> 2, tile1->lrt >> 2);
            }
        }
    }

    d->combine_hi = combineHi;
    d->combine_lo = combineLo;
    d->two_cycle = (cycle == G_CYC_2CYCLE);
    memcpy(d->prim, g.prim, 4);
    memcpy(d->env, g.env, 4);
    d->prim_lod = combiner_uses_prim_lod(combineHi, combineLo, d->two_cycle) ? g.primLod : 0;
    if (d->prim_lod) {
        static int told;
        if (!told++) plat_log("n64rt gfx: PRIM_LOD_FRAC %d in the combiner at frame %u", d->prim_lod, g.frame);
    }

    d->z_test = zb && (oml & Z_CMP);
    d->z_write = zb && (oml & Z_UPD);
    d->z_decal = (oml & ZMODE_DEC) == ZMODE_DEC;
    d->zmark = PLAT_ZMARK_NONE;
    if (d->z_write && !d->z_test) {
        static int told;
        if (!told++) plat_log("n64rt gfx: depth written without a test at frame %u, other mode %08x", g.frame, oml);
    }
    /* G_ZS_PRIM: every pixel of the primitive, a rectangle's too, has the
       depth G_SETPRIMDEPTH gave (smoke, dust and rain drawn as rectangles;
       the clouds of Hot Wheels Turbo Racing). */
    if (g.otherModeH & G_CK_KEY) {
        static int told;
        if (!told++) plat_log("n64rt gfx: not done: chroma key on at frame %u", g.frame);
    }
    d->z_fixed = zprim && (d->z_test || d->z_write) && g.vpScale[2] > 0.0f;
    if (d->z_fixed) {
        static int told;
        float at = ((float)g.primDepth * (1.0f / 128.0f) - g.vpTrans[2]) / g.vpScale[2];
        d->z_at = at < -1.0f ? -1.0f : at > 1.0f ? 1.0f : at;
        if (!told++) plat_log("n64rt gfx: primitive depth %u at frame %u", g.primDepth, g.frame);
    }
    if (g.inTexRect) {
        /* triangles only */
    } else if (g.zimgAddr && g.cimgAddr == g.zimgAddr) {
        if (!g.zMarked) {
            static int logged;
            if (!logged++) plat_log("n64rt gfx: triangles drawn into the depth buffer (shadow volumes)");
        }
        d->zmark = PLAT_ZMARK;
        g.zMarked = 1;
        g.zMasked = 0;
    } else if (g.zMarked) {
        d->zmark = PLAT_ZMASKED;
        g.zMasked = 1;
    }

    /* Standard translucency: in * a_in + mem * (1 - a_in), forced on. */
    d->blend = (oml & FORCE_BL) && bp == G_BL_CLR_IN && ba == G_BL_A_IN && bm == G_BL_CLR_MEM &&
               bb == G_BL_1MA;

    /* A veil: the fog colour laid over the picture by the fog's own alpha,
       whatever the combiner gives (Banjo-Kazooie's tint while the camera is
       underwater, its fades to black and white; drawn as solid black until
       2026-12-24). Drawn as the primitive colour. */
    if ((oml & FORCE_BL) && bm == G_BL_CLR_MEM && bb == G_BL_1MA && !d->blend) {
        if (bp == G_BL_CLR_FOG && ba == G_BL_A_FOG) {
            static const Gfx veil = gsDPSetCombineMode(G_CC_PRIMITIVE, G_CC_PRIMITIVE);
            d->combine_hi = veil.words.w0 & 0x00FFFFFF;
            d->combine_lo = veil.words.w1;
            d->two_cycle = 0;
            d->tex_id = d->tex1_id = 0;
            memcpy(d->prim, g.fog, 4);
            d->blend = 1;
        } else {
            static unsigned int told;
            if (!(told & (1u << (bp * 4 + ba)))) {
                told |= 1u << (bp * 4 + ba);
                plat_log("n64rt gfx: blend not known, drawn solid: colour %u, alpha %u (other mode %08x)", bp, ba, oml);
            }
        }
    }

    /* Fog: in two-cycle mode the first blender cycle mixes the fog colour in
       by shade alpha (G_RM_FOG_SHADE_A). One-cycle mode has only that cycle,
       and with FORCE_BL it does the same: a racing game's outdoor tracks lost
       their haze without it (2026-12-24). */
    d->fog = 0;
    if ((cycle == G_CYC_2CYCLE || (cycle == G_CYC_1CYCLE && (oml & FORCE_BL))) &&
        ((oml >> 30) & 3) == G_BL_CLR_FOG && ((oml >> 22) & 3) == G_BL_CLR_IN && ((oml >> 18) & 3) == G_BL_1MA) {
        if (((oml >> 26) & 3) == G_BL_A_SHADE) d->fog = 1;
        /* By the fog colour's own alpha (G_RM_FOG_PRIM_A): how Perfect Dark
           darkens people, objects and the gun to the light where they are.
           Ignored until 2026-12-24, they shone in dark places. */
        else if (((oml >> 26) & 3) == G_BL_A_FOG && g.fog[3] != 0) d->fog = 2;
    }
    memcpy(d->fog_color, g.fog, 3);
    d->fog_color[3] = d->fog == 2 ? g.fog[3] : 0;

    d->alpha_test = 0;
    d->alpha_ref = 0;
    if ((oml & 3) == G_AC_THRESHOLD) {
        /* With ALPHA_CVG_SEL and not CVG_X_ALPHA the RDP compares the
           pixel's coverage, not the combiner's alpha: full inside a
           triangle, so the test passes. (Jeopardy!'s title: lit vertices
           with alpha 0, threshold 1, G_RM_AA_ZB_OPA_SURF; all black.) */
        if (!(oml & ALPHA_CVG_SEL) || (oml & CVG_X_ALPHA)) {
            d->alpha_test = 1;
            d->alpha_ref = g.blend[3];
            /* A threshold of 0 passes every pixel, but where coverage comes
               from alpha the see-through ones have none and are not drawn
               (a title's logo came out in a purple box). */
            if (d->alpha_ref == 0 && (oml & CVG_X_ALPHA)) d->alpha_ref = d->blend ? 8 : 128;
        }
    } else if (oml & CVG_X_ALPHA) {
        /* Texture-edge modes: coverage comes from alpha. The RDP draws from
           an eighth on (32) and its video output then blurs what has little
           coverage; half is the edge that leaves (N64RT_EDGE_REF: another). */
        d->alpha_test = 1;
        d->alpha_ref = d->blend ? 8 : N64RT_EDGE_REF;
    } else if (d->blend && !d->z_write) {
        d->alpha_test = 1;
        d->alpha_ref = 1;
    }
    /* A blended surface that writes depth does so where it is all clear, too:
       Hybrid Heaven hides the part of a new fighter that has not come up yet
       behind an invisible box (dropped until 2026-12-27). */
#ifdef N64RT_SCREENSHOTS
    if (d->blend && d->z_write && !d->alpha_test) {
        static unsigned int seen[8];
        static int n;
        int i;
        for (i = 0; i < n && seen[i] != oml; i++) {}
        if (i == n && n < 8) {
            seen[n++] = oml;
            plat_log("n64rt gfx: frame %u: blended and writing depth, other mode %08x", g.frame, oml);
        }
    }
#endif
#ifdef N64RT_EDGE_BLEND
    /* Texture-edge modes: the texel's alpha is the pixel's coverage, which
       the N64 mixes with what is behind it on the way to the screen. Drawn
       solid, the filtered colour of the see-through texels shows as an
       outline (Elmo's Number Journey: hedges edged in blue against the
       sky). */
    if ((oml & CVG_X_ALPHA) && d->alpha_test) {
#ifdef N64RT_EDGE_TRACE
        static int n;
        if (n++ < 6) plat_log("EDGE oml %08x ref %d blend %d cc %08x %08x", oml, d->alpha_ref, d->blend, combineHi, combineLo);
#endif
        d->blend = 1;
    }
#endif

    update_mvp();
    d->ortho = (g.mvp[0][3] == 0.0f && g.mvp[1][3] == 0.0f && g.mvp[2][3] == 0.0f);
    d->persp_a = 1.0f;
    d->persp_b = 0.0f;
    if (g.f3ddkr && d->ortho && g.dkrBillboard) {
        /* F3DDKR billboards: the sprite matrix has no perspective, but the
           vertices are added to a perspective anchor: use that one's. */
        d->ortho = 0;
        d->persp_a = g.dkrPerspA;
        d->persp_b = g.dkrPerspB;
    } else if (!d->ortho) {
        /* Projection = view * perspective. For a standard perspective matrix
           clip z is a linear function of clip w; recover its coefficients.
           (F3DDKR's matrices are the whole transform, its projection is the
           identity: the same holds for the combined matrix.) */
        float (*p)[4] = g.f3ddkr ? g.mvp : g.projection;
        int i, best = 0;
        for (i = 1; i < 3; i++) {
            float a = p[i][3] < 0 ? -p[i][3] : p[i][3];
            float b = p[best][3] < 0 ? -p[best][3] : p[best][3];
            if (a > b) best = i;
        }
        if (p[best][3] != 0.0f) {
            d->persp_a = p[best][2] / p[best][3];
            d->persp_b = p[3][2] - d->persp_a * p[3][3];
        }
        if (g.f3ddkr) {
            g.dkrPerspA = d->persp_a;
            g.dkrPerspB = d->persp_b;
        }
    }

    g.stateDirty = 0;
    if (++texSerial == 0) texSerial = 1;
}

/* ------------------------------------------------------------------ */
/* Geometry                                                             */
/* ------------------------------------------------------------------ */

/* Where a vertex is, once for all the triangles that use it: which planes
   of the view it is outside of, and what else they ask about it. The same
   for the point half way from where it was in the last frame (VC_MID and
   the first five shifted), worked out when first asked for (mid_code). */
#define VC_LEFT 1
#define VC_RIGHT 2
#define VC_BELOW 4
#define VC_ABOVE 8
#define VC_FAR 16     /* past the far plane */
#define VC_NEAR 32    /* before the near plane */
#define VC_CUT 64     /* before it by more than a rounding error, or behind the eye */
#define VC_GUARD 128  /* GUARD times the view away */
#define VC_ODD 256    /* not a number, or infinite */
#define VC_MID 0x8000
#define VC_MID_SHIFT 16
#define VC_VIEW (VC_LEFT | VC_RIGHT | VC_BELOW | VC_ABOVE | VC_FAR)
static unsigned int vtx_code(const LoadedVtx *v) {
    float x = v->x, y = v->y, z = v->z, w = v->w, k, d, aw;
    unsigned int c = 0;
    if (w > 0.0f && w <= 3.4028234e38f && __builtin_fabsf(x) <= w && __builtin_fabsf(y) <= w && __builtin_fabsf(z) <= w)
        return 0;
    if (!(__builtin_isfinite(x) && __builtin_isfinite(y) && __builtin_isfinite(z) && __builtin_isfinite(w)))
        return VC_ODD;
    if (x < -w) c |= VC_LEFT;
    if (x > w) c |= VC_RIGHT;
    if (y < -w) c |= VC_BELOW;
    if (y > w) c |= VC_ABOVE;
    if (z > w) c |= VC_FAR;
    if (z < -w) c |= VC_NEAR;
    d = z + w;
    aw = w < 0.0f ? -w : w;
    if (d < -0.001f * aw || w <= 0.0f) c |= VC_CUT;
    k = GUARD * w;
    if (x < -k || x > k || y < -k || y > k) c |= VC_GUARD;
    return c;
}
/* Its place, or its last one, was changed after loading. */
static void vtx_moved(LoadedVtx *v) { v->code = vtx_code(v); }

static unsigned int mid_code(LoadedVtx *v) {
    if (!(v->code & VC_MID)) {
        const float *p = v->prev;
        float x = v->x + p[0], y = v->y + p[1], z = v->z + p[2], w = v->w + p[3];
        unsigned int c = 0;
        if (x < -w) c |= VC_LEFT;
        if (x > w) c |= VC_RIGHT;
        if (y < -w) c |= VC_BELOW;
        if (y > w) c |= VC_ABOVE;
        if (z > w) c |= VC_FAR;
        v->code |= VC_MID | c << VC_MID_SHIFT;
    }
    return v->code >> VC_MID_SHIFT;
}

static void update_lights(void) {
    int i;
    float (*m)[4] = g.modelview[g.mvTop];
    for (i = 0; i < g.numLights; i++) {
        /* Bring the light direction into model space (transpose of the
           rotation part, since vectors are rows). */
        float lx = g.lights[i].dir[0], ly = g.lights[i].dir[1], lz = g.lights[i].dir[2];
        float x = m[0][0] * lx + m[0][1] * ly + m[0][2] * lz;
        float y = m[1][0] * lx + m[1][1] * ly + m[1][2] * lz;
        float z = m[2][0] * lx + m[2][1] * ly + m[2][2] * lz;
        float len = sqrtf(x * x + y * y + z * z);
        if (len > 0.0f) {
            x /= len;
            y /= len;
            z /= len;
        }
        g.lightDirs[i][0] = x;
        g.lightDirs[i][1] = y;
        g.lightDirs[i][2] = z;
    }
    for (i = 0; i < 2; i++) {
        /* Without gSPLookAt the microcode's defaults: X right, Y up. */
        float lx = g.lookAtSet ? g.lookAt[i][0] : (i == 0 ? 127.0f : 0.0f);
        float ly = g.lookAtSet ? g.lookAt[i][1] : (i == 1 ? 127.0f : 0.0f);
        float lz = g.lookAtSet ? g.lookAt[i][2] : 0.0f;
        float x = m[0][0] * lx + m[0][1] * ly + m[0][2] * lz;
        float y = m[1][0] * lx + m[1][1] * ly + m[1][2] * lz;
        float z = m[2][0] * lx + m[2][1] * ly + m[2][2] * lz;
        float len = sqrtf(x * x + y * y + z * z);
        if (len > 0.0f) {
            x /= len;
            y /= len;
            z /= len;
        }
        g.lookAtDirs[i][0] = x;
        g.lookAtDirs[i][1] = y;
        g.lookAtDirs[i][2] = z;
    }
    g.lightsDirty = 0;
}

#ifdef N64RT_DL_TRACE
static int traceThis; /* debug: this display list is being logged */
#endif

#ifdef N64RT_BIG_TRI_LOG
static unsigned int bigTriVtxCmd; /* debug: the last vertex load's command address */
#endif

/* sqrtf(x * x + y * y + z * z) of a normal's bytes, remembered: the C
   library works it out bit by bit, and normals are nearly all 127 long. */
static float normal_length(int x, int y, int z) {
    static struct {
        int of;
        float len;
    } known[256];
    int n = x * x + y * y + z * z, k = n & 255;
    if (known[k].of != n) {
        known[k].len = sqrtf((float)n);
        known[k].of = n;
    }
    return known[k].len;
}

/* Where n vertices are in the view and in their texture: (x y z 1) times the
   matrix, and s, t times the texture scale. Two numbers at a time (paired
   singles), in the order the C expressions x * m[0][k] + y * m[1][k] +
   z * m[2][k] + m[3][k] have, so the results are the same to the bit. */
static void transform_vertices(const Vtx *src, LoadedVtx *o, int n, float m[4][4], const float *scale) {
    const char *in = (const char *)src;
    char *out = (char *)o;
    __asm__ volatile(
        "mtctr   %[n]\n"
        "lis     0,7\n" /* quantization register 7: 16-bit integers */
        "mtspr   919,0\n"
        "isync\n"
        "psq_l   0,0(%[m]),0,0\n"
        "psq_l   1,8(%[m]),0,0\n"
        "psq_l   2,16(%[m]),0,0\n"
        "psq_l   3,24(%[m]),0,0\n"
        "psq_l   4,32(%[m]),0,0\n"
        "psq_l   5,40(%[m]),0,0\n"
        "psq_l   6,48(%[m]),0,0\n"
        "psq_l   7,56(%[m]),0,0\n"
        "psq_l   8,0(%[scale]),0,0\n"
        "1:\n"
        "dcbt    %[ahead],%[in]\n"
        "psq_l   9,0(%[in]),0,7\n"  /* x y */
        "psq_l   10,4(%[in]),1,7\n" /* z */
        "psq_l   13,8(%[in]),0,7\n" /* s t */
        "ps_muls0 11,0,9\n"
        "ps_muls0 12,1,9\n"
        "ps_mul  13,13,8\n"
        "addi    %[in],%[in],16\n"
        "psq_st  13,16(%[out]),0,0\n"
        "ps_muls1 13,2,9\n"
        "ps_muls1 9,3,9\n"
        "ps_add  11,11,13\n"
        "ps_muls0 13,4,10\n"
        "ps_add  12,12,9\n"
        "ps_muls0 9,5,10\n"
        "ps_add  11,11,13\n"
        "ps_add  12,12,9\n"
        "ps_add  11,11,6\n"
        "ps_add  12,12,7\n"
        "psq_st  11,0(%[out]),0,0\n"
        "psq_st  12,8(%[out]),0,0\n"
        "addi    %[out],%[out],%[size]\n"
        "bdnz    1b\n"
        "li      0,0\n"
        "mtspr   919,0\n"
        : [in] "+b"(in), [out] "+b"(out)
        : [n] "r"(n), [m] "b"(m), [scale] "b"(scale), [ahead] "b"(64), [size] "i"((int)sizeof(LoadedVtx))
        : "r0", "ctr", "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12",
          "fr13", "memory");
}

/* dataAddr: where the game has them (src may be a copy unpacked from there;
   by the copy's address every load looked like the same one, and Diddy Kong
   Racing's sky was matched with its neighbours in the in-between pictures) */
static void load_vertices(const Vtx *src, int n, int v0, unsigned int cmdAddr, unsigned int dataAddr) {
    int i;
    float (*m)[4];
#ifdef N64RT_BIG_TRI_LOG
    bigTriVtxCmd = cmdAddr;
#endif

    float scale[2];

    update_mvp();
    m = g.mvp;
    if ((g.geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) && g.lightsDirty) update_lights();
    scale[0] = g.texScaleS;
    scale[1] = g.texScaleT;
    if (n > MAX_VERTS - v0) n = MAX_VERTS - v0;
    if (n > 0) transform_vertices(src, &g.verts[v0], n, m, scale);

    for (i = 0; i < n; i++) {
        const Vtx_t *v = &src[i].v;
        LoadedVtx *o = &g.verts[v0 + i];

        o->prev = NULL;
        o->code = vtx_code(o);
        o->made = 0;
        if ((g.geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) == (G_LIGHTING | G_TEXTURE_GEN)) {
            /* Environment mapping: the texture coordinates come from the
               normal's direction against the look-at vectors, as the
               microcode computes them (and GLideN64): (dot + 1) * 512, or
               acos(dot) * 1024 / pi for G_TEXTURE_GEN_LINEAR, then scaled
               by gSPTexture like given coordinates. (Perfect Dark's guns.) */
            const Vtx_tn *vn = &src[i].n;
            float nx = vn->n[0], ny = vn->n[1], nz = vn->n[2];
            float len = normal_length(vn->n[0], vn->n[1], vn->n[2]), dx, dy;
            if (len > 0.0f) {
                nx /= len;
                ny /= len;
                nz /= len;
            }
            dx = nx * g.lookAtDirs[0][0] + ny * g.lookAtDirs[0][1] + nz * g.lookAtDirs[0][2];
            dy = nx * g.lookAtDirs[1][0] + ny * g.lookAtDirs[1][1] + nz * g.lookAtDirs[1][2];
            if (dx > 1.0f) dx = 1.0f;
            if (dx < -1.0f) dx = -1.0f;
            if (dy > 1.0f) dy = 1.0f;
            if (dy < -1.0f) dy = -1.0f;
            /* These are texels; given coordinates are 10.5 fixed point
               (emit_vertex divides by 32), hence the * 32. */
            if (g.geometryMode & G_TEXTURE_GEN_LINEAR) {
                o->s = acosf(dx) * 325.94931f * 32.0f * g.texScaleS;
                o->t = acosf(dy) * 325.94931f * 32.0f * g.texScaleT;
            } else {
                o->s = (dx + 1.0f) * 512.0f * 32.0f * g.texScaleS;
                o->t = (dy + 1.0f) * 512.0f * 32.0f * g.texScaleT;
            }
        }

        if (g.geometryMode & G_LIGHTING) {
            const Vtx_tn *vn = &src[i].n;
            /* ambient is stored after the last directional light */
            float r = g.lights[g.numLights].col[0];
            float gr = g.lights[g.numLights].col[1];
            float b = g.lights[g.numLights].col[2];
            float nx = vn->n[0] * (1.0f / 127.0f), ny = vn->n[1] * (1.0f / 127.0f),
                  nz = vn->n[2] * (1.0f / 127.0f);
            int l;
            for (l = 0; l < g.numLights; l++) {
                float dot = nx * g.lightDirs[l][0] + ny * g.lightDirs[l][1] + nz * g.lightDirs[l][2];
                if (dot > 0.0f) {
                    r += dot * g.lights[l].col[0];
                    gr += dot * g.lights[l].col[1];
                    b += dot * g.lights[l].col[2];
                }
            }
            o->r = r > 255.0f ? 255 : (unsigned char)r;
            o->g = gr > 255.0f ? 255 : (unsigned char)gr;
            o->b = b > 255.0f ? 255 : (unsigned char)b;
        } else {
            o->r = v->cn[0];
            o->g = v->cn[1];
            o->b = v->cn[2];
        }
        o->a = v->cn[3];
        if (g.geometryMode & G_FOG) {
            /* The microcode replaces shade alpha with the fog amount, from the
               vertex's depth (-1..1) by the gSPFogPosition factors. A vertex
               behind the viewer (w < 0) gets no fog: the RSP's depth for it
               is negative, so the amount clamps to 0. (Computing z / w there
               gives more than 1, full fog: Snowboard Kids' cliff walls next
               to the camera turned the fog colour.) */
            float f = (o->w > 0.0f ? o->z / o->w : -1.0f) * g.fogMul + g.fogOff;
            o->a = o->w <= 0.0f || f <= 0.0f ? 0 : f >= 255.0f ? 255 : (unsigned char)f;
        }
    }
    if (ip.on) ip_load(cmdAddr, dataAddr, src, v0, i);
#ifdef N64RT_DL_TRACE
    if (traceThis && n > 0)
        plat_log("VTX @%08x n %d first ob %d %d %d clip %.1f %.1f %.1f %.1f", cmdAddr, n, src[0].v.ob[0], src[0].v.ob[1],
                 src[0].v.ob[2], g.verts[v0].x, g.verts[v0].y, g.verts[v0].z, g.verts[v0].w);
#endif
}

static void make_texcoords(LoadedVtx *v) {
    float s = v->s * (1.0f / 32.0f), t = v->t * (1.0f / 32.0f);
    /* With texture perspective correction off, triangle texture
       coordinates count half as much (Dr. Mario 64's menu mascot,
       drawn this way, matches the original only so). */
    if ((g.otherModeH & (1 << G_MDSFT_TEXTPERSP)) == 0) {
        s *= 0.5f;
        t *= 0.5f;
    }
    if (g.texShiftS) s = (g.texShiftS <= 10) ? s / (float)(1 << g.texShiftS) : s * (float)(1 << (16 - g.texShiftS));
    if (g.texShiftT) t = (g.texShiftT <= 10) ? t / (float)(1 << g.texShiftT) : t * (float)(1 << (16 - g.texShiftT));
    /* The N64 puts texel centres on whole coordinates; GX puts them half a
       texel in. Without this, filtered textures are shifted by half a
       texel and their edges pick up the neighbouring or wrapped texels. */
    if (g.draw.tex_linear) {
        s += 0.5f;
        t += 0.5f;
    }
    v->ms = (s - g.texOffS) / g.texW;
    v->mt = (t - g.texOffT) / g.texH;
    v->made = texSerial;
}

static void make_vertex(PlatVtx *o, const LoadedVtx *v) {
    o->x = v->x;
    o->y = v->y;
    o->z = v->z;
    o->w = v->w;
    /* Flat (orthographic) draws past the near plane: the N64 draws them with
       the depth saturated (lens flare rings at z = -1.02
       under a no-near-clipping microcode); the GPU would clip them away.
       Past the far plane the microcode clips, so those stay as they are. */
    if (g.draw.ortho) {
        float lim = v->w * 0.9999f;
        if (o->z < -lim) o->z = -lim;
    }
    *(unsigned int *)&o->r = *(const unsigned int *)&v->r; /* and g, b, a */
    if (g.draw.tex_id != 0) {
        /* Once for all the triangles that share it: two divisions. */
        if (v->made != texSerial) make_texcoords((LoadedVtx *)v);
        o->s = v->ms;
        o->t = v->mt;
    } else {
        o->s = 0.0f;
        o->t = 0.0f;
    }
}

static void emit_vertex(const LoadedVtx *v) { make_vertex(&g.batch[g.batchCount++], v); }

/* A triangle for the in-between pictures. A corner that was not found in
   the last frame moves with the others. */
static void rec_triangle(const LoadedVtx *a, const LoadedVtx *b, const LoadedVtx *c) {
    const LoadedVtx *v[3];
    int i, j, known = 0;
    IpVtx *o;
    if (recCount + 3 > BATCH_VERTS) flush_batch();
    if (ip.nRv + recCount + 3 > IP_RVTX) ip_overflow();
    if (!ip.on) {
        recCount = 0;
        return;
    }
    o = &ip.rv[ip.nRv + recCount];
    recCount += 3;
    v[0] = a, v[1] = b, v[2] = c;
    for (i = 0; i < 3; i++) known += v[i]->prev != NULL;
    for (i = 0; i < 3; i++) {
        const float *p = v[i]->prev;
        if (p == NULL && known > 0) {
            IpFrame *fr = &ip.fr[ip.cur];
            if (fr->nPos < IP_POS) {
                float *o = fr->pos[fr->nPos++], k = 1.0f / known;
                o[0] = v[i]->x, o[1] = v[i]->y, o[2] = v[i]->z, o[3] = v[i]->w;
                for (j = 0; j < 3; j++)
                    if (v[j]->prev != NULL) {
                        o[0] += (v[j]->prev[0] - v[j]->x) * k;
                        o[1] += (v[j]->prev[1] - v[j]->y) * k;
                        o[2] += (v[j]->prev[2] - v[j]->z) * k;
                        o[3] += (v[j]->prev[3] - v[j]->w) * k;
                    }
                p = o;
            }
        }
        LINE_ZERO(&o[i]);
        make_vertex(&o[i].v, v[i]);
        o[i].prev = p;
    }
    if (known > 0 && o[0].prev != NULL && (g.geometryMode & G_CULL_BOTH))
        o[0].prev = (const float *)((unsigned int)o[0].prev | ((g.geometryMode & G_CULL_BOTH) == G_CULL_FRONT ? 2 : 1));
}

/* A triangle out of view now that was in view half way from the last frame
   (the edges of a turning view), facing the right way there. */
static int mid_in_view(const LoadedVtx *a, const LoadedVtx *b, const LoadedVtx *c) {
    const LoadedVtx *v[3];
    float m[3][4] UNINIT, det;
    int i;
    if (a->prev == NULL || b->prev == NULL || c->prev == NULL) return 0;
    if (mid_code((LoadedVtx *)a) & mid_code((LoadedVtx *)b) & mid_code((LoadedVtx *)c) & VC_VIEW) return 0;
    if ((g.geometryMode & G_CULL_BOTH) == 0) return 1;
    if ((g.geometryMode & G_CULL_BOTH) == G_CULL_BOTH) return 0;
    v[0] = a, v[1] = b, v[2] = c;
    for (i = 0; i < 3; i++) {
        m[i][0] = v[i]->x + v[i]->prev[0];
        m[i][1] = v[i]->y + v[i]->prev[1];
        m[i][3] = v[i]->w + v[i]->prev[3];
    }
    det = m[0][0] * (m[1][1] * m[2][3] - m[2][1] * m[1][3]) - m[1][0] * (m[0][1] * m[2][3] - m[2][1] * m[0][3]) +
          m[2][0] * (m[0][1] * m[1][3] - m[1][1] * m[0][3]);
    switch (g.geometryMode & G_CULL_BOTH) {
        case G_CULL_FRONT: return det < 0.0f;
        default: return det > 0.0f;
    }
}

/* A triangle seen from its hidden side now that showed the other in the last
   frame: somewhere on the way it is still there (mid_draw sees where). */
static int was_shown(const LoadedVtx *a, const LoadedVtx *b, const LoadedVtx *c) {
    const float *p = a->prev, *q = b->prev, *s = c->prev;
    float det;
    if (p == NULL || q == NULL || s == NULL || (g.geometryMode & G_CULL_BOTH) == G_CULL_BOTH) return 0;
    det = p[0] * (q[1] * s[3] - s[1] * q[3]) - q[0] * (p[1] * s[3] - s[1] * p[3]) + s[0] * (p[1] * q[3] - q[1] * p[3]);
    return (g.geometryMode & G_CULL_BOTH) == G_CULL_FRONT ? det < 0.0f : det > 0.0f;
}
/* It is not drawn, but may be in the in-between pictures. */
static void hidden_triangle(const LoadedVtx *a, const LoadedVtx *b, const LoadedVtx *c) {
    stats.culled++;
    if (ip.on && ip.prevOk && g.cimgWidth > 64 && was_shown(a, b, c)) {
        if (g.stateDirty) update_draw_state();
        rec_triangle(a, b, c);
    }
}

static void lerp_vtx(LoadedVtx *o, const LoadedVtx *p, const LoadedVtx *q, float t) {
    o->x = p->x + (q->x - p->x) * t;
    o->y = p->y + (q->y - p->y) * t;
    o->z = p->z + (q->z - p->z) * t;
    o->w = p->w + (q->w - p->w) * t;
    o->s = p->s + (q->s - p->s) * t;
    o->t = p->t + (q->t - p->t) * t;
    o->r = (unsigned char)(p->r + (q->r - p->r) * t + 0.5f);
    o->g = (unsigned char)(p->g + (q->g - p->g) * t + 0.5f);
    o->b = (unsigned char)(p->b + (q->b - p->b) * t + 0.5f);
    o->a = (unsigned char)(p->a + (q->a - p->a) * t + 0.5f);
    o->prev = NULL;
    o->made = 0;
}

/* Clipping in software. A triangle that crosses the near plane is cut
   there, as the RSP does (it clips to the near plane). It went to the GPU
   whole, to be clipped there: Dolphin does that exactly, but the Wii's own
   GPU does not with vertices close to or behind the eye, and drew huge
   stretched triangles (Perfect Dark's intro flyover and cutscenes, on the
   Wii only). Triangles reaching far past the view's sides (GUARD times the
   view) are cut too, a long way off screen, so the GPU never clips.
   A cut point on an edge two triangles share must come out the same in
   both, to the last bit, or the triangles do not meet and the Wii's GPU
   draws the gap as a thin line along the edge (Pilotwings 64's sky, Goemon's
   ground: Wii only). Neighbouring triangles run along a shared edge in
   opposite directions, so each cut is worked out from the edge's inside end
   whichever way the triangle runs. */
static float eyeW; /* the smallest w drawn past the near plane (clip_and_emit's near 2) */
static float clip_dist(const LoadedVtx *v, int plane) {
    switch (plane) {
        case -1: return v->w - eyeW;
        case 0: return v->z + v->w;
        case 1: return GUARD * v->w + v->x;
        case 2: return GUARD * v->w - v->x;
        case 3: return GUARD * v->w + v->y;
        case 4: return GUARD * v->w - v->y;
        default: return v->w - v->z; /* the far plane (Fast3D) */
    }
}

static void clip_and_emit(const LoadedVtx *a, const LoadedVtx *b, const LoadedVtx *c, int near, int far) {
    LoadedVtx buf[2][10] UNINIT;
    int n = 3, i, plane, cur = 0;
    buf[0][0] = *a;
    buf[0][1] = *b;
    buf[0][2] = *c;
    for (plane = near == 2 ? -1 : near ? 0 : 1; plane < (far ? 6 : 5); plane++) {
        const LoadedVtx *in = buf[cur];
        LoadedVtx *out = buf[cur ^ 1];
        int m = 0, outside = 0;
        float d[10] UNINIT;
        /* near 2: the part past the near plane instead (its other side), as
           far as the eye */
        int flip = plane == 0 && near == 2;
        for (i = 0; i < n; i++) {
            d[i] = clip_dist(&in[i], plane);
            if (flip) d[i] = -d[i];
            if (d[i] < 0.0f) outside++;
        }
        if (outside == 0) continue;
        if (outside == n) return;
        for (i = 0; i < n; i++) {
            int j = (i + 1) % n;
            if (d[i] >= 0.0f) out[m++] = in[i];
            if ((d[i] >= 0.0f) != (d[j] >= 0.0f)) {
                /* From the end in front of the plane either way, so both
                   parts meet at the same point. */
                int fromI = flip ? d[i] < 0.0f : d[i] >= 0.0f;
                if (fromI) lerp_vtx(&out[m++], &in[i], &in[j], d[i] / (d[i] - d[j]));
                else lerp_vtx(&out[m++], &in[j], &in[i], d[j] / (d[j] - d[i]));
            }
        }
        n = m;
        cur ^= 1;
    }
    if (n < 3) return;
    if (g.batchCount + 3 * (n - 2) > BATCH_VERTS) flush_batch();
    for (i = 1; i + 1 < n; i++) {
        emit_vertex(&buf[cur][0]);
        emit_vertex(&buf[cur][i]);
        emit_vertex(&buf[cur][i + 1]);
    }
}

#ifdef N64RT_SMALL_TARGETS
/* Drawing into a small image in the game's own memory (64 pixels wide or
   less, not a frame buffer), done by the CPU in the N64's own formats: a game
   may draw a vehicle's shadow into a 32 x 32 8-bit texture, or a building
   from above to a 64 x 64 depth buffer, which it then reads as the height of
   the roof and walls (collisions). One flat colour
   (the primitive one), no texture. */
static int small_target(void) {
    return g.cimgAddr != 0 && g.cimgWidth <= 64 && shownFb[1] != 0 && !is_shown_fb(g.cimgAddr);
}

/* A depth of 18 bits as the RDP stores it: 3 bits of exponent (how many
   ones it starts with), 11 of mantissa, 2 of slope (left 0). */
static unsigned short small_depth(float z) {
    unsigned int v = z <= 0.0f ? 0 : z >= 262143.0f ? 0x3FFFF : (unsigned int)z, e = 0;
    while (e < 7 && (v & (0x20000u >> e))) e++;
    return (unsigned short)((e << 13) | (((v >> (e < 6 ? 6 - e : 0)) & 0x7FF) << 2));
}

static void small_fill(int x0, int y0, int x1, int y1) {
    int x, y;
    if (x0 < gameScissor[0]) x0 = gameScissor[0];
    if (y0 < gameScissor[1]) y0 = gameScissor[1];
    if (x1 >= gameScissor[2]) x1 = gameScissor[2] - 1;
    if (y1 >= gameScissor[3]) y1 = gameScissor[3] - 1;
    if (x1 >= (int)g.cimgWidth) x1 = (int)g.cimgWidth - 1;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++) {
            unsigned int at = (unsigned int)y * g.cimgWidth + (unsigned int)x;
            if (g.cimgSiz == G_IM_SIZ_16b)
                ((unsigned short *)(0x80000000u | g.cimgAddr))[at] =
                    (unsigned short)(g.fillColor >> ((at & 1) ? 0 : 16));
            else if (g.cimgSiz == G_IM_SIZ_8b)
                ((unsigned char *)(0x80000000u | g.cimgAddr))[at] = (unsigned char)(g.fillColor >> (24 - (at & 3) * 8));
        }
}

static void small_triangle(const LoadedVtx *a, const LoadedVtx *b, const LoadedVtx *c) {
    /* The RDP's eight coverage samples in a pixel: any of them inside draws it. */
    static const float sub[8][2] = { { 0, 0 },    { .5f, 0 },    { .25f, .25f }, { .75f, .25f },
                                     { 0, .5f },  { .5f, .5f },  { .25f, .75f }, { .75f, .75f } };
    const LoadedVtx *v[3];
    float x[3], y[3], z[3], area, minX, maxX, minY, maxY;
    int depth = (g.geometryMode & G_ZBUFFER) && (g.otherModeL & (Z_CMP | Z_UPD)) && g.zimgAddr != 0;
    int i, k, px, py, x0, y0, x1, y1;
    v[0] = a, v[1] = b, v[2] = c;
    for (i = 0; i < 3; i++) {
        if (v[i]->w <= 0.0f) return;
        x[i] = v[i]->x / v[i]->w * g.vpScale[0] + g.vpTrans[0];
        y[i] = g.vpTrans[1] - v[i]->y / v[i]->w * g.vpScale[1];
        /* vpScale and vpTrans hold a quarter of the viewport's numbers; its
           depth runs to 1023, 32 times that is 15 bits, 8 times that 18. */
        z[i] = (v[i]->z / v[i]->w * g.vpScale[2] + g.vpTrans[2]) * 4.0f * 32.0f * 8.0f;
    }
    area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
    if (area == 0.0f) return;
    minX = maxX = x[0];
    minY = maxY = y[0];
    for (i = 1; i < 3; i++) {
        if (x[i] < minX) minX = x[i];
        if (x[i] > maxX) maxX = x[i];
        if (y[i] < minY) minY = y[i];
        if (y[i] > maxY) maxY = y[i];
    }
    if (maxX < 0.0f || maxY < 0.0f || minX > 64.0f || minY > 4096.0f) return;
    x0 = minX > (float)gameScissor[0] ? (int)minX : gameScissor[0];
    y0 = minY > (float)gameScissor[1] ? (int)minY : gameScissor[1];
    x1 = maxX < (float)gameScissor[2] ? (int)maxX : gameScissor[2] - 1;
    y1 = maxY < (float)gameScissor[3] ? (int)maxY : gameScissor[3] - 1;
    if (x1 >= (int)g.cimgWidth) x1 = (int)g.cimgWidth - 1;
    if (x1 >= gameScissor[2]) x1 = gameScissor[2] - 1;
    if (y1 >= gameScissor[3]) y1 = gameScissor[3] - 1;
    for (py = y0; py <= y1; py++)
        for (px = x0; px <= x1; px++) {
            unsigned int at = (unsigned int)py * g.cimgWidth + (unsigned int)px;
            float w1 = 0.0f, w2 = 0.0f;
            for (k = 0; k < 8; k++) {
                float sx = px + sub[k][0] - x[0], sy = py + sub[k][1] - y[0];
                w1 = (sx * (y[2] - y[0]) - (x[2] - x[0]) * sy) / area;
                w2 = ((x[1] - x[0]) * sy - sx * (y[1] - y[0])) / area;
                if (w1 >= 0.0f && w2 >= 0.0f && w1 + w2 <= 1.0f) break;
            }
            if (k == 8) continue;
            if (depth) {
                unsigned short *zb = (unsigned short *)(0x80000000u | g.zimgAddr) + at;
                unsigned short nz = small_depth(z[0] + (z[1] - z[0]) * w1 + (z[2] - z[0]) * w2);
                if ((g.otherModeL & Z_CMP) && nz > (*zb & 0xFFFC)) continue;
                if (g.otherModeL & Z_UPD) *zb = nz;
            }
            if (g.cimgSiz == G_IM_SIZ_8b) ((unsigned char *)(0x80000000u | g.cimgAddr))[at] = g.prim[0];
        }
}
#endif

/* Test script line "noflatcut" (plat_wii.c): triangles reaching past the
   near plane under a no-near-clipping microcode lose the part past it
   (draw_triangle), to compare. */
int n64rt_no_flat_cut;

static int drawingLine; /* draw_line's own two triangles */

/* How far a decal may be from the surface it lies on, as the N64 has it:
   by the change of the triangle's depth from a pixel to the next (|dz/dx| +
   |dz/dy|, the RDP's delta z), the next power of two up, and more in the
   nearer part of the depth range, where the stored depth is finer
   (angrylion's zbuffer.c; the surface's own delta z, which counts too, is
   taken as the decal's: they lie on each other). The result is 1 + the
   power, in steps of 2^-14 of z/w (plat.h, z_decal). A fixed distance
   (0.004, until 2026-12-27) was 16 times that on a wall seen from the front:
   Hybrid Heaven's light on the wall was drawn over the ladder before it. */
#define DECAL_MAX 9
extern const int n64rt_decals_both_sides __attribute__((weak)); /* gfx_gx.c */
static int decal_reach(const LoadedVtx *a, const LoadedVtx *b, const LoadedVtx *c) {
    /* z = A x + B y + C w through the three corners, also for a corner
       behind the eye. */
    float ma = b->y * c->w - c->y * b->w, mb = a->y * c->w - c->y * a->w, mc = a->y * b->w - b->y * a->w;
    float det = a->x * ma - b->x * mb + c->x * mc, dx, dy, units, near;
    int n, k = 0, least;
    if (!(__builtin_fabsf(det) > 1e-12f)) return g.draw.z_decal;
    dx = (a->z * ma - b->z * mb + c->z * mc) / det;
    dy = (a->x * (b->z * c->w - c->z * b->w) - b->x * (a->z * c->w - c->z * a->w) +
          c->x * (a->z * b->w - b->z * a->w)) / det;
    units = (__builtin_fabsf(dx) * (2.0f / SCREEN_W) + __builtin_fabsf(dy) * (2.0f / SCREEN_H)) * 16384.0f;
    near = a->w > 0.0f && b->w > 0.0f && c->w > 0.0f ? a->z / a->w : -1.0f;
    if (near > -1.0f && b->z < near * b->w) near = b->z / b->w;
    if (near > -1.0f && c->z < near * c->w) near = c->z / c->w;
    if (&n64rt_decals_both_sides && n64rt_decals_both_sides && near > -1.0f) {
        /* These games' decals also stand off the surface they mark, and a
           reach too far shows: the middle corner's depth, not the nearest's,
           which can be far outside the picture (Hybrid Heaven's box in the
           VS menu: a line across all of it, where the N64 draws the part at
           the figure). */
        float za = a->z / a->w, zb = b->z / b->w, zc = c->z / c->w;
        float low = za < zb ? za : zb, high = za < zb ? zb : za;
        near = zc < low ? low : zc > high ? high : zc;
    }
    least = near < 0.0f ? 4 : near < 0.5f ? 3 : near < 0.75f ? 2 : 0;
    n = units < 32768.0f ? (int)units : 32768;
    if (least > 0) n *= 2;
    while (n > 0) {
        n >>= 1;
        k++;
    }
    if (k < least) k = least;
    return 1 + (k < DECAL_MAX ? k : DECAL_MAX);
}

static void draw_triangle(int i0, int i1, int i2) {
    const LoadedVtx *a, *b, *c;
    unsigned int any, all; /* what is true of a corner, of every corner */
    int far;
    if (i0 >= MAX_VERTS || i1 >= MAX_VERTS || i2 >= MAX_VERTS) return;
    a = &g.verts[i0];
    b = &g.verts[i1];
    c = &g.verts[i2];

    stats.tris++;
    /* A vertex that is not a number (NaN) or infinite, from a division by
       zero in the transform: every clip test is false for it, so it went
       to the GPU, which Dolphin's renderers quietly drop but the Wii's own
       draws as a huge triangle across the screen. The RSP's fixed point
       never makes one. Dropped. */
    any = a->code | b->code | c->code;
    all = a->code & b->code & c->code;
    if (any & VC_ODD) {
        static unsigned int told;
        stats.nonFinite++;
        if (told < 20) {
            told++;
            plat_log("n64rt gfx: frame %u: triangle with a vertex not a number dropped: (%g %g %g %g) (%g %g %g %g) "
                     "(%g %g %g %g)",
                     g.frame, a->x, a->y, a->z, a->w, b->x, b->y, b->z, b->w, c->x, c->y, c->z, c->w);
        }
        return;
    }
    /* Entirely outside one clip plane: drop early. That includes the far
       plane: the microcode rejects a triangle wholly past it, but draws one
       that only crosses it, with depth saturated (the GX side keeps room for
       that part). */
    if (all & VC_VIEW) {
        stats.clipped++;
        if (ip.on && ip.prevOk && g.cimgWidth > 64 && mid_in_view(a, b, c)) {
            if (g.stateDirty) update_draw_state();
            rec_triangle(a, b, c);
        }
        return;
    }

    if (g.geometryMode & G_CULL_BOTH) {
        /* Which way the triangle faces on screen, from its homogeneous
           coordinates: det[x y w] has the sign of the screen-space cross
           product (b-a)x(c-a) times w_a*w_b*w_c, and the right sign for the
           drawn part of a triangle that reaches behind the viewer. Dividing
           by w first gave a meaningless sign there, and could cull such a
           triangle wrongly. The RSP clips first, then culls what is left. */
        float det = a->x * (b->y * c->w - c->y * b->w) - b->x * (a->y * c->w - c->y * a->w) +
                    c->x * (a->y * b->w - b->y * a->w);
        float cross = -det;
        switch (g.geometryMode & G_CULL_BOTH) {
            case G_CULL_FRONT:
                if (cross <= 0.0f) { hidden_triangle(a, b, c); return; }
                break;
            case G_CULL_BACK:
                if (cross >= 0.0f) { hidden_triangle(a, b, c); return; }
                break;
            default:
                stats.culled++;
                return;
        }
    }

    /* G_SHADING_SMOOTH off: the whole triangle has the colour of the vertex
       the command names first; the alpha (fog) still runs from corner to
       corner. Without it the red start line of Snowboard Kids 2's training
       course, which shares its corners with the snow, bled across the snow
       (2026-12-24; glide64mk2 does the same, angrylion shows it right).
       Not for Diddy Kong Racing's own triangle command. */
    if (!(g.geometryMode & G_SHADING_SMOOTH) && (g.geometryMode & G_SHADE) && !drawingLine && !g.f3ddkr &&
        (a->r != b->r || a->g != b->g || a->b != b->b || a->r != c->r || a->g != c->g || a->b != c->b)) {
        static LoadedVtx flat[2];
        flat[0] = *b;
        flat[1] = *c;
        flat[0].r = flat[1].r = a->r;
        flat[0].g = flat[1].g = a->g;
        flat[0].b = flat[1].b = a->b;
        b = &flat[0];
        c = &flat[1];
        flatShaded++;
    }

#ifdef N64RT_SMALL_TARGETS
    if (small_target()) {
        small_triangle(a, b, c);
        return;
    }
#endif
    if (g.stateDirty) update_draw_state();
    if (g.draw.z_decal && !g.draw.ortho && !g.draw.z_fixed) {
        int reach = decal_reach(a, b, c);
        if (reach != g.draw.z_decal) {
            flush_batch();
            g.draw.z_decal = reach;
        }
    }
    stats.drawn++;
#ifdef N64RT_BIG_TRI_LOG
    /* Debug (Perfect Dark's stray triangles, Wii only): from the test
       frame N64RT_BIG_TRI_LOG on, log triangles that cover much of the
       screen (over 40% of its width and height) or reach behind the eye,
       a few a frame, to compare a Wii run's with Dolphin's. */
    {
        extern unsigned int plat_test_frame(void);
        static unsigned int logFrame, logged;
        unsigned int f = plat_test_frame();
        if (f >= N64RT_BIG_TRI_LOG && f < N64RT_BIG_TRI_LOG + 300) {
            int behind = a->w <= 0.0f || b->w <= 0.0f || c->w <= 0.0f, big = 0;
            if (f != logFrame) logFrame = f, logged = 0;
            if (!behind) {
                float ax = a->x / a->w, bx = b->x / b->w, cx = c->x / c->w;
                float ay = a->y / a->w, by = b->y / b->w, cy = c->y / c->w;
                float w = (ax > bx ? (ax > cx ? ax : cx) : (bx > cx ? bx : cx)) -
                          (ax < bx ? (ax < cx ? ax : cx) : (bx < cx ? bx : cx));
                float h = (ay > by ? (ay > cy ? ay : cy) : (by > cy ? by : cy)) -
                          (ay < by ? (ay < cy ? ay : cy) : (by < cy ? by : cy));
                big = w > 0.8f && h > 0.8f;
            }
            if ((big || behind) && logged < 40) {
                logged++;
                plat_log("BIGTRI %u %s vtx@%08x (%.4g %.4g %.4g %.4g) (%.4g %.4g %.4g %.4g) (%.4g %.4g %.4g %.4g) "
                         "rgba %02x%02x%02x %02x%02x%02x %02x%02x%02x tex %d",
                         f, behind ? "behind" : "big", bigTriVtxCmd, a->x, a->y, a->z, a->w, b->x, b->y, b->z, b->w,
                         c->x, c->y, c->z, c->w, a->r, a->g, a->b, b->r, b->g, b->b, c->r, c->g, c->b, g.texOn);
            }
        }
    }
#endif
    if (any & VC_NEAR) stats.pastNear++;
    if (any & VC_FAR) stats.pastFar++;
    /* Fast3D cuts triangles at the far plane: Pilotwings 64's sea ends
       there, and from high up all of it in view lies past it (the sky shows
       instead). F3DEX2 does not: depth saturates there (Snowboard Kids 2,
       Harvest Moon 64), so the GX side keeps room past it. */
    far = g.fast3d && !g.draw.ortho && (any & VC_FAR);
    if (g.texOn && g.draw.tex_id == 0) stats.texMissing++;
    /* Triangles into a small image in other memory (a texture the game
       renders, 32 x 32 say) would land on the screen's
       corner: the GPU draws into the one picture. Left out. */
    if (g.cimgWidth <= 64 && shownFb[1] != 0 && !is_shown_fb(g.cimgAddr)) return;
    if (ip.on) rec_triangle(a, b, c);
    /* Not for flat (orthographic) draws, nor what is only a rounding error
       past the plane: Perfect Dark draws its menu pieces on the near plane,
       and cut there they vanished (the menu background's blur). */
/* N64RT_NO_NEAR_CLIP (debug): leave the cutting to the GPU, to compare. */
#ifndef N64RT_NO_NEAR_CLIP
    if (!g.draw.ortho && (any & VC_CUT)) {
#else
    if (0) {
#endif
#ifdef N64RT_UCODE_NON
        /* The game's microcode does no near clipping (F3DEX2.NoN, and the
           Fast3D of Perfect Dark and Pilotwings 64 among others: the last of
           its clip planes is w > 0, not z > -w; PORTING.md, "a black hole in a wall"): what
           lies between the eye and the near plane is drawn, its depth
           saturated at the plane by the RDP. The GPU would cut that part
           away, so it is drawn by itself with its depth at the plane
           (at_near); the rest is drawn as usual. Seen without it: a
           HUD arrow (at w 19, the near plane at 52) missing, and in the
           shooters a hole in any wall the player stands close to
           (2026-12-24). Until then the near part was drawn flat and only for triangles wholly in front of the eye. It
           ends a little in front of the eye: the Wii's GPU draws wild
           triangles from vertices at w near 0. */
        if (!n64rt_no_flat_cut) {
            float wn = g.draw.persp_a > -1.0f ? -g.draw.persp_b / (g.draw.persp_a + 1.0f) : 0.0f;
            eyeW = wn > 0.0f && wn < 1e6f ? wn * 0.01f : 0.001f;
            clip_and_emit(a, b, c, 1, far);
            if (a->w > eyeW || b->w > eyeW || c->w > eyeW) {
                flush_batch();
                g.draw.at_near = 1;
                clip_and_emit(a, b, c, 2, 0);
                flush_batch();
                g.draw.at_near = 0;
                stats.flatCut++;
            }
            return;
        }
#endif
        clip_and_emit(a, b, c, 1, far);
        return;
    }
    if (!g.draw.ortho && (far || (any & VC_GUARD))) {
        clip_and_emit(a, b, c, 0, far);
        return;
    }
    if (g.batchCount + 3 > BATCH_VERTS) flush_batch();
    emit_vertex(a);
    emit_vertex(b);
    emit_vertex(c);
}

/* A game that reads the depth of the drawn picture (plat_gfx_peek_depth) and
   also clears it within a frame reads the rectangle here, before it goes:
   Perfect Dark clears it before drawing the gun, and its lights lost their
   glare when all their depths were read at the end of the task. */
extern void n64rt_gfx_depth_clearing(int ulx, int uly, int lrx, int lry) __attribute__((weak));

/* A rectangle of the depth buffer set to the farthest (fill_rect). */
static void depth_clear(int ulx, int uly, int lrx, int lry) {
    PlatDrawState st;
    PlatVtx q[6];
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    float px[4], py[4];
    int i;

    flush_batch();
    {
        static int logged;
        if (!logged++) plat_log("n64rt gfx: depth cleared in the middle of a frame");
    }
    if (n64rt_gfx_depth_clearing) n64rt_gfx_depth_clearing(ulx, uly, lrx, lry);
    px[0] = px[3] = ulx * (2.0f / SCREEN_W) - 1.0f;
    px[1] = px[2] = lrx * (2.0f / SCREEN_W) - 1.0f;
    py[0] = py[1] = 1.0f - uly * (2.0f / SCREEN_H);
    py[2] = py[3] = 1.0f - lry * (2.0f / SCREEN_H);
    memset(q, 0, sizeof(q));
    for (i = 0; i < 6; i++) {
        q[i].x = px[order[i]];
        q[i].y = py[order[i]];
        q[i].z = q[i].w = 1.0f;
    }
    memset(&st, 0, sizeof(st));
    st.zmark = PLAT_ZFAR;
    st.ortho = 1;
    out_viewport(0, 0, SCREEN_W, SCREEN_H);
    out_draw(&st, q, 6, q, 6);
    out_viewport(g.vpTrans[0] - g.vpScale[0], g.vpTrans[1] - g.vpScale[1], g.vpScale[0] * 2.0f, g.vpScale[1] * 2.0f);
    depthWritten = 0;
}

static void fill_rect(int ulx, int uly, int lrx, int lry) {
    PlatDrawState saved;
    PlatVtx q[6];
    unsigned char rgba[4];
    float x0, y0, x1, y1;
    int i;
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    float px[4], py[4];

    /* Depth buffer clears are done by the platform at frame end. Perfect
       Dark's second player (top and bottom split) sets the depth image one
       player's screen before the buffer it clears, so a fill of the
       cleared-depth value (G_MAXFBZ, 0xfffc) inside the depth buffer's span
       is one too (it drew a white rectangle over the view). A clear after
       something wrote depth in this frame is drawn (depth only): Rugrats
       clears it before drawing its spinner with a second camera, which was
       hidden behind the board's walls. */
#ifdef N64RT_SMALL_TARGETS
    if (small_target()) {
        if ((g.otherModeH & (3 << G_MDSFT_CYCLETYPE)) == G_CYC_FILL) small_fill(ulx, uly, lrx, lry);
        return;
    }
#endif
    if (g.cimgAddr == g.zimgAddr) {
        if (depthWritten && (g.fillColor >> 16) == 0xfffc &&
            (g.otherModeH & (3 << G_MDSFT_CYCLETYPE)) == G_CYC_FILL)
            depth_clear(ulx, uly, lrx + 1, lry + 1);
        return;
    }
    if (g.zimgAddr && g.cimgAddr > g.zimgAddr && g.cimgAddr < g.zimgAddr + 640 * 480 * 2 &&
        (g.fillColor >> 16) == 0xfffc && (g.otherModeH & (3 << G_MDSFT_CYCLETYPE)) == G_CYC_FILL)
        return;

    flush_batch();
    saved = g.draw;

    if ((g.otherModeH & (3 << G_MDSFT_CYCLETYPE)) == G_CYC_FILL) {
        put5551(rgba, g.fillColor >> 16);
        rgba[3] = 255;
        lrx++;
        lry++;
    } else {
        memcpy(rgba, g.prim, 4);
    }

    x0 = ulx * (2.0f / SCREEN_W) - 1.0f;
    x1 = lrx * (2.0f / SCREEN_W) - 1.0f;
    y0 = 1.0f - uly * (2.0f / SCREEN_H);
    y1 = 1.0f - lry * (2.0f / SCREEN_H);
    px[0] = x0; py[0] = y0;
    px[1] = x1; py[1] = y0;
    px[2] = x1; py[2] = y1;
    px[3] = x0; py[3] = y1;
    for (i = 0; i < 6; i++) {
        q[i].x = px[order[i]];
        q[i].y = py[order[i]];
        q[i].z = 0.0f;
        q[i].w = 1.0f;
        q[i].s = q[i].t = 0.0f;
        q[i].r = rgba[0];
        q[i].g = rgba[1];
        q[i].b = rgba[2];
        q[i].a = rgba[3];
    }

    if ((g.otherModeH & (3 << G_MDSFT_CYCLETYPE)) == G_CYC_FILL) {
        memset(&g.draw, 0, sizeof(g.draw));
        /* combiner: output = SHADE */
        {
            static const Gfx shadeOnly = gsDPSetCombineMode(G_CC_SHADE, G_CC_SHADE);
            g.draw.combine_hi = shadeOnly.words.w0 & 0x00FFFFFF;
            g.draw.combine_lo = shadeOnly.words.w1;
        }
    } else {
        /* In one- and two-cycle mode a filled rectangle goes through the
           combiner and blender like any primitive (Dr. Mario 64 dims its
           character portraits with translucent ones). No texture. */
        int savedTexOn = g.texOn;
        g.texOn = 0;
        g.stateDirty = 1;
        update_draw_state();
        g.texOn = savedTexOn;
        g.stateDirty = 1;
        if (!g.draw.z_fixed) g.draw.z_test = g.draw.z_write = g.draw.z_decal = 0;
        g.draw.fog = 0;
    }
    g.draw.zmark = PLAT_ZMARK_NONE;
    g.draw.ortho = 1;

    out_viewport(0, 0, SCREEN_W, SCREEN_H);
    out_draw(&g.draw, q, 6, q, 6);
    out_viewport(g.vpTrans[0] - g.vpScale[0], g.vpTrans[1] - g.vpScale[1], g.vpScale[0] * 2.0f,
                      g.vpScale[1] * 2.0f);

    g.draw = saved;
}

/* Raw RDP triangles (Fast3D's G_RDPHALF_CONT: the RSP passes each word pair
   straight to the RDP). Perfect Dark draws its skies this way: edge walker
   coefficients (Y of the three vertices, X and slope of the three edges) and
   per-pixel steps of shade and texture, computed by the game itself. They
   are drawn here as screen triangles; a textured one is cut into a grid of
   small ones with its exact (perspective) texture coordinates at every
   corner. */
#define OP_RAW_RDP 0x1B2
static unsigned int rawRdp[2 * 22];
static int rawRdpN;

/* Component k (0-3) of a block whose integer halves are in words wi, wi+1
   and fractions in wf, wf+1 (16 bits each, two per word). */
static float rdp_attr(const unsigned int *w, int wi, int wf, int k) {
    unsigned int iw = w[wi + (k >> 1)], fw = w[wf + (k >> 1)];
    int ip = (short)((k & 1) ? (iw & 0xFFFF) : (iw >> 16));
    unsigned int fp = (k & 1) ? (fw & 0xFFFF) : (fw >> 16);
    return (float)ip + (float)fp * (1.0f / 65536.0f);
}

static void rdp_triangle(const unsigned int *w) {
    enum { N = 8 };
    static PlatVtx q[4 * 3 * N * N];
    int type = (w[0] >> 24) & 0x3F, shade = type & 4, tex = type & 2, i, j, f, n = 0;
    int tile = (w[0] >> 16) & 7;
    float yl = (float)(((int)(w[0] << 18)) >> 18) * 0.25f;
    float ym = (float)(((int)((w[1] >> 16) << 18)) >> 18) * 0.25f;
    float yh = (float)(((int)(w[1] << 18)) >> 18) * 0.25f;
    float xl = (int)w[2] * (1.0f / 65536.0f), dxldy = (int)w[3] * (1.0f / 65536.0f);
    float xh = (int)w[4] * (1.0f / 65536.0f), dxhdy = (int)w[5] * (1.0f / 65536.0f);
    float xm = (int)w[6] * (1.0f / 65536.0f), dxmdy = (int)w[7] * (1.0f / 65536.0f);
    const unsigned int *sh = w + 8, *tx = w + 8 + (shade ? 16 : 0);
    /* The major edge, M and all the start values are given for the top of the
       scanline yh is in (the walker starts there), not for yh itself; only xl
       is at its vertex. Taken at yh, a nearly level edge (hundreds of pixels
       a line: a sky's horizon) was that much of a line off sideways, and one
       player's sky covered part of another's view (2026-12-25). */
    float y0 = __builtin_floorf(yh);
    float trap[2][4], c[8], dcdx[8], dcde[8];
    PlatDrawState saved;
    int savedTexOn = g.texOn, savedTile = g.texTile, fill;
    unsigned char rgba[4] = { 0, 0, 0, 0 };

    if (yl <= yh) return;
    /* The outline as the RDP fills it, line by line between two edges: the
       major edge H and M from the top to ym, H and L from there to the
       bottom. Two trapezoids, two triangles each: a fan from the top corner
       filled a wedge outside the shape where L is nearly level: at up to
       1878 pixels a line it ends far off sideways within a quarter line. */
    if (ym < yh) ym = yh;
    if (ym > yl) ym = yl;
    trap[0][0] = xh + dxhdy * (yh - y0), trap[0][1] = xm + dxmdy * (yh - y0);
    trap[0][2] = xh + dxhdy * (ym - y0), trap[0][3] = xm + dxmdy * (ym - y0);
    trap[1][0] = trap[0][2], trap[1][1] = xl;
    trap[1][2] = xh + dxhdy * (yl - y0), trap[1][3] = xl + dxldy * (yl - ym);
    for (i = 0; i < 4; i++) {
        c[i] = shade ? rdp_attr(sh, 0, 4, i) : 0.0f;
        dcdx[i] = shade ? rdp_attr(sh, 2, 6, i) : 0.0f;
        dcde[i] = shade ? rdp_attr(sh, 8, 12, i) : 0.0f;
        c[4 + i] = tex && i < 3 ? rdp_attr(tx, 0, 4, i) : 0.0f;
        dcdx[4 + i] = tex && i < 3 ? rdp_attr(tx, 2, 6, i) : 0.0f;
        dcde[4 + i] = tex && i < 3 ? rdp_attr(tx, 8, 12, i) : 0.0f;
    }

    flush_batch();
    saved = g.draw;
    fill = (g.otherModeH & (3 << G_MDSFT_CYCLETYPE)) == G_CYC_FILL;
    if (fill) {
        static const Gfx shadeOnly = gsDPSetCombineMode(G_CC_SHADE, G_CC_SHADE);
        put5551(rgba, g.fillColor >> 16);
        rgba[3] = 255;
        memset(&g.draw, 0, sizeof(g.draw));
        g.draw.combine_hi = shadeOnly.words.w0 & 0x00FFFFFF;
        g.draw.combine_lo = shadeOnly.words.w1;
    } else {
        g.texOn = tex ? 1 : 0;
        g.texTile = tile;
        g.stateDirty = 1;
        update_draw_state();
    }
    g.draw.z_test = g.draw.z_write = g.draw.z_decal = 0;
    g.draw.fog = 0;
    g.draw.zmark = PLAT_ZMARK_NONE;
    g.draw.ortho = 1;

    /* The four triangles, each a grid. */
    for (f = 0; f < 4; f++) {
        const float *t = trap[f >> 1];
        float top = f < 2 ? yh : ym, bottom = f < 2 ? ym : yl;
        float ax = t[0], ay = top, bx = (f & 1) ? t[3] : t[1], by = (f & 1) ? bottom : top;
        float cx = (f & 1) ? t[2] : t[3], cy = bottom;
        if (bottom <= top) continue;
        for (i = 0; i < N; i++)
            for (j = 0; j < N - i; j++) {
                int tri, nt = (i + j < N - 1) ? 2 : 1;
                for (tri = 0; tri < nt; tri++) {
                    static const int ui[2][3] = { { 0, 1, 0 }, { 1, 1, 0 } }, vi[2][3] = { { 0, 0, 1 }, { 0, 1, 1 } };
                    int k;
                    PlatVtx *first = &q[n];
                    for (k = 0; k < 3; k++) {
                        float u = (float)(i + ui[tri][k]) / N, v = (float)(j + vi[tri][k]) / N;
                        float x = ax + (bx - ax) * u + (cx - ax) * v, y = ay + (by - ay) * u + (cy - ay) * v;
                        float a[8], dx = x - (xh + dxhdy * (y - y0)), dy = y - y0;
                        PlatVtx *o = &q[n++];
                        int m;
                        for (m = 0; m < 8; m++) a[m] = c[m] + dcde[m] * dy + dcdx[m] * dx;
                        o->x = x * (2.0f / SCREEN_W) - 1.0f;
                        o->y = 1.0f - y * (2.0f / SCREEN_H);
                        o->z = 0.0f;
                        o->w = 1.0f;
                        if (shade) {
                            o->r = (unsigned char)(a[0] < 0 ? 0 : a[0] > 255 ? 255 : a[0]);
                            o->g = (unsigned char)(a[1] < 0 ? 0 : a[1] > 255 ? 255 : a[1]);
                            o->b = (unsigned char)(a[2] < 0 ? 0 : a[2] > 255 ? 255 : a[2]);
                            o->a = (unsigned char)(a[3] < 0 ? 0 : a[3] > 255 ? 255 : a[3]);
                        } else {
                            o->r = rgba[0]; o->g = rgba[1]; o->b = rgba[2]; o->a = rgba[3];
                        }
                        o->s = o->t = 0.0f;
                        if (tex && g.draw.tex_id) {
                            /* S and T are texels times 32 (s10.5), with
                               perspective divided by W, whose 0x7FFF counts
                               as one half: at 32767 / W the clouds of
                               Perfect Dark's skies came out
                               twice too large and faint. */
                            float sc = (g.otherModeH & G_TP_PERSP) && a[6] > 1.0f ? 65534.0f / a[6] : 1.0f;
                            o->s = (a[4] * sc * (1.0f / 32.0f) - g.texOffS) / g.texW;
                            o->t = (a[5] * sc * (1.0f / 32.0f) - g.texOffT) / g.texH;
                        }
                    }
                    /* Far from the origin (W small near the horizon) the
                       GPU's texture coordinates lose their precision: a
                       repeating texture is moved by a whole, even number of
                       its sizes (even: right for a mirrored one too). */
                    if (tex && g.draw.tex_id) {
                        const Tile *tl = &g.tiles[tile];
                        float ds = (tl->cms & G_TX_CLAMP) ? 0.0f : 2.0f * __builtin_floorf(first[0].s * 0.5f);
                        float dt = (tl->cmt & G_TX_CLAMP) ? 0.0f : 2.0f * __builtin_floorf(first[0].t * 0.5f);
                        for (k = 0; k < 3; k++) {
                            first[k].s -= ds;
                            first[k].t -= dt;
                        }
                    }
                }
            }
    }
    out_viewport(0, 0, SCREEN_W, SCREEN_H);
    out_draw(&g.draw, q, n, q, n);
    out_viewport(g.vpTrans[0] - g.vpScale[0], g.vpTrans[1] - g.vpScale[1], g.vpScale[0] * 2.0f,
                 g.vpScale[1] * 2.0f);
    stats.drawn += n / 3;
    g.draw = saved;
    g.texOn = savedTexOn;
    g.texTile = savedTile;
    g.stateDirty = 1;
}

/* One word pair of a raw RDP command; a triangle (0x08-0x0F) is drawn when
   all its words are in. Other commands are not passed this way here. */
static void raw_rdp(unsigned int hi, unsigned int lo) {
    int type, need;
    if (rawRdpN == 0) {
        type = (hi >> 24) & 0x3F;
        if (type < 0x08 || type > 0x0F) return;
    }
    rawRdp[rawRdpN++] = hi;
    rawRdp[rawRdpN++] = lo;
    type = (rawRdp[0] >> 24) & 0x3F;
    need = 2 * (4 + ((type & 4) ? 8 : 0) + ((type & 2) ? 8 : 0) + ((type & 1) ? 2 : 0));
    if (rawRdpN >= need) {
        rdp_triangle(rawRdp);
        rawRdpN = 0;
    }
}

/* Textured screen rectangle (G_TEXRECT): 2D sprites, text, logos. Coordinates
   are 10.2 fixed point, s/t are S10.5, the steps S5.10. */
static void tex_rect(unsigned int w0, unsigned int w1, unsigned int st, unsigned int dsdt, int flip) {
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    PlatDrawState saved;
    PlatVtx q[6];
    float ulx = ((w1 >> 12) & 0xFFF) * 0.25f, uly = (w1 & 0xFFF) * 0.25f;
    float lrx = ((w0 >> 12) & 0xFFF) * 0.25f, lry = (w0 & 0xFFF) * 0.25f;
    float s0 = (short)(st >> 16) * (1.0f / 32.0f), t0 = (short)(st & 0xFFFF) * (1.0f / 32.0f);
    float dsdx = (short)(dsdt >> 16) * (1.0f / 1024.0f), dtdy = (short)(dsdt & 0xFFFF) * (1.0f / 1024.0f);
    float s1, t1, px[4], py[4], ps[4], pt[4], halfS, halfT;
    int savedTexOn = g.texOn, savedTile = g.texTile, copy, i;

    copy = (g.otherModeH & (3 << G_MDSFT_CYCLETYPE)) == G_CYC_COPY;
    if (copy || (g.otherModeH & (3 << G_MDSFT_CYCLETYPE)) == G_CYC_FILL) {
        /* Copy mode steps 4 texels per "pixel group" and includes the last
           row and column. */
        dsdx *= 0.25f;
        lrx += 1.0f;
        lry += 1.0f;
    }
    /* The coordinates are unsigned: a rectangle partly left of the screen
       has its left edge wrapped past the right one (Diddy Kong Racing's
       scrolling menu text: 1016 to 0), and the RDP draws nothing. Drawn as
       a quad it stretched across the whole screen. */
    if (lrx <= ulx || lry <= uly) return;
    /* A copy into memory that is not a frame buffer (see G_SETCIMG): how
       far down it reaches, clipped to the scissor as on the RDP. */
    if (g.cimgAddr != 0 && !is_shown_fb(g.cimgAddr)) {
        int bottom = (int)(lry + 0.999f);
        if (bottom > gameScissor[3]) bottom = gameScissor[3];
        if (bottom > offscreenDrawn) offscreenDrawn = bottom;
    }

    flush_batch();
    g.texOn = 1;
    g.texTile = (w1 >> 24) & 7;
    g.stateDirty = 1;
    g.inTexRect = 1;
    update_draw_state();
    g.inTexRect = 0;
    saved = g.draw;

    if (flip) {
        s1 = s0 + (lry - uly) * dsdx;
        t1 = t0 + (lrx - ulx) * dtdy;
    } else {
        s1 = s0 + (lrx - ulx) * dsdx;
        t1 = t0 + (lry - uly) * dtdy;
    }
    /* Where each pixel samples. The RDP samples a rectangle's pixel at its
       top-left corner, s0 + x * dsdx, and its bilinear filter puts texel k at
       k (k + 0.5 on the GPU). The GPU samples at the pixel's centre,
       s0 + (x + 0.5) * dsdx. So the GPU's coordinates move by
       0.5 - 0.5 * dsdx: at one texel per pixel, none. (It was 0.5, which
       blended each pixel with the texel below and right of it: Pilotwings
       64's text had the next row of its font sheet as dotted lines under
       the letters.) */
    halfS = g.draw.tex_linear && !copy ? 0.5f - 0.5f * dsdx : 0.0f;
    halfT = g.draw.tex_linear && !copy ? 0.5f - 0.5f * dtdy : 0.0f;
    /* At one texel per pixel the RDP's filter lands on whole texels: the
       picture is the texture itself. The GPU draws at twice the lines (and
       columns, on a 640-wide screen), so its first sub-row samples a quarter
       texel above the first row and blends in the row above it, which a
       wrapping tile takes from the texture's far edge (Goemon's background
       mountains: dark lines across the sky at the top of each strip).
       Point sampling gives the RDP's picture exactly. */
    if (g.draw.tex_linear && !copy && (dsdx == 1.0f || dsdx == -1.0f) && (dtdy == 1.0f || dtdy == -1.0f)) {
        g.draw.tex_linear = 0;
        halfS = halfT = 0.0f;
    }
    px[0] = ulx; py[0] = uly; ps[0] = s0; pt[0] = t0;
    px[1] = lrx; py[1] = uly; ps[1] = flip ? s0 : s1; pt[1] = flip ? t1 : t0;
    px[2] = lrx; py[2] = lry; ps[2] = s1; pt[2] = t1;
    px[3] = ulx; py[3] = lry; ps[3] = flip ? s1 : s0; pt[3] = flip ? t0 : t1;
    for (i = 0; i < 6; i++) {
        int k = order[i];
        q[i].x = px[k] * (2.0f / SCREEN_W) - 1.0f;
        q[i].y = 1.0f - py[k] * (2.0f / SCREEN_H);
        q[i].z = 0.0f;
        q[i].w = 1.0f;
        q[i].s = g.draw.tex_id ? (ps[k] + halfS - g.texOffS) / g.texW : 0.0f;
        q[i].t = g.draw.tex_id ? (pt[k] + halfT - g.texOffT) / g.texH : 0.0f;
        /* A rectangle has no vertices: the RDP's shade colour is zero for it
           (Pilotwings 64 draws its black screen border as rectangles
           combined from SHADE). */
        q[i].r = q[i].g = q[i].b = q[i].a = 0;
    }

    g.draw.ortho = 1;
    if (!g.draw.z_fixed || copy) g.draw.z_test = g.draw.z_write = g.draw.z_decal = g.draw.z_fixed = 0;
    if (copy) {
        /* Copy mode bypasses the combiner and blender: texels go straight to
           the screen, with alpha compare deciding which are drawn. */
        static const Gfx decal = gsDPSetCombineMode(G_CC_DECALRGBA, G_CC_DECALRGBA);
        g.draw.combine_hi = decal.words.w0 & 0x00FFFFFF;
        g.draw.combine_lo = decal.words.w1;
        g.draw.two_cycle = 0;
        g.draw.blend = 0;
        g.draw.tex_linear = 0;
        g.draw.alpha_test = (g.otherModeL & 3) != 0;
        g.draw.alpha_ref = 128;
    }

#ifdef N64RT_TEXRECT_TRACE
    {
        extern unsigned int plat_test_frame(void);
        if (plat_test_frame() == N64RT_TEXRECT_TRACE)
            plat_log("TEXRECT %d,%d-%d,%d tile %d tex %u %dx%d fmt %d siz %d pal %d cyc %d omL %08x cc %06x %08x prim %02x%02x%02x%02x blend %d atest %d ref %d st %.1f,%.1f d %.3f %.3f",
                     (int)ulx, (int)uly, (int)lrx, (int)lry, (w1 >> 24) & 7, g.draw.tex_id, (int)g.texW, (int)g.texH,
                     g.tiles[(w1 >> 24) & 7].fmt, g.tiles[(w1 >> 24) & 7].siz, g.tiles[(w1 >> 24) & 7].palette,
                     (g.otherModeH >> G_MDSFT_CYCLETYPE) & 3, g.otherModeL, g.draw.combine_hi, g.draw.combine_lo,
                     g.draw.prim[0], g.draw.prim[1], g.draw.prim[2], g.draw.prim[3], g.draw.blend, g.draw.alpha_test,
                     g.draw.alpha_ref, s0, t0, dsdx, dtdy);
    }
#endif
    out_viewport(0, 0, SCREEN_W, SCREEN_H);
    out_draw(&g.draw, q, 6, q, 6);
    out_viewport(g.vpTrans[0] - g.vpScale[0], g.vpTrans[1] - g.vpScale[1], g.vpScale[0] * 2.0f,
                      g.vpScale[1] * 2.0f);
    stats.drawn += 2;

    g.draw = saved;
    g.texOn = savedTexOn;
    g.texTile = savedTile;
    g.stateDirty = 1;
}

/* ------------------------------------------------------------------ */
/* Command handlers                                                     */
/* ------------------------------------------------------------------ */


static void cmd_matrix(unsigned int w0, unsigned int w1) {
    float m[4][4];
    unsigned int params = (w0 & 0xFF) ^ G_MTX_PUSH;

    mtx_from_n64(m, seg_addr(w1));
#ifdef N64RT_DL_TRACE
    if (traceThis) {
        int r;
        for (r = 0; r < 4; r++) plat_log("MTX r%d %.3f %.3f %.3f %.3f", r, m[r][0], m[r][1], m[r][2], m[r][3]);
    }
#endif

    if (params & G_MTX_PROJECTION) {
        if (params & G_MTX_LOAD) {
            memcpy(g.projection, m, sizeof(m));
        } else {
            mtx_mul(g.projection, m, g.projection);
        }
    } else {
        if ((params & G_MTX_PUSH) && g.mvTop < MTX_STACK - 1) {
            memcpy(g.modelview[g.mvTop + 1], g.modelview[g.mvTop], sizeof(m));
            g.mvTop++;
        }
        if (params & G_MTX_LOAD) {
            memcpy(g.modelview[g.mvTop], m, sizeof(m));
        } else {
            mtx_mul(g.modelview[g.mvTop], m, g.modelview[g.mvTop]);
        }
        g.lightsDirty = 1;
    }
    g.mvpDirty = 1;
    state_changed(); /* ortho/perspective classification may change */
}

static void cmd_moveword(unsigned int w0, unsigned int w1) {
    unsigned int index = (w0 >> 16) & 0xFF, offset = w0 & 0xFFFF;
    switch (index) {
        case G_MW_SEGMENT:
            g.segments[(offset >> 2) & 0xF] = w1 & 0x00FFFFFF;
            break;
        case G_MW_NUMLIGHT:
            g.numLights = w1 / 24;
            if (g.numLights > MAX_LIGHTS) g.numLights = MAX_LIGHTS;
            g.lightsDirty = 1;
            break;
        case G_MW_LIGHTCOL: {
            unsigned int light = offset / 24;
            if (light <= MAX_LIGHTS && (offset % 24) == 0) {
                g.lights[light].col[0] = w1 >> 24;
                g.lights[light].col[1] = w1 >> 16;
                g.lights[light].col[2] = w1 >> 8;
            }
            break;
        }
        case G_MW_FOG:
            g.fogMul = (float)(short)(w1 >> 16);
            g.fogOff = (float)(short)(w1 & 0xFFFF);
            break;
        default: /* clip ratios, perspnorm: not needed */
            break;
    }
}

static void cmd_movemem(unsigned int w0, unsigned int w1) {
    unsigned int index = w0 & 0xFF, offset = ((w0 >> 8) & 0xFF) * 8;
    const void *data = seg_addr(w1);
    switch (index) {
        case G_MV_VIEWPORT: {
            const Vp_t *vp = (const Vp_t *)data;
            int i;
            flush_batch();
            for (i = 0; i < 3; i++) {
                g.vpScale[i] = vp->vscale[i] * 0.25f;
                g.vpTrans[i] = vp->vtrans[i] * 0.25f;
            }
            out_viewport(g.vpTrans[0] - g.vpScale[0], g.vpTrans[1] - g.vpScale[1], g.vpScale[0] * 2.0f,
                              g.vpScale[1] * 2.0f);
            break;
        }
        case G_MV_LIGHT: {
            /* offsets 0 and 24 are the look-at vectors; lights follow */
            int light = (int)(offset / 24) - 2;
            if (light < 0 && offset % 24 == 0) {
                const Light_t *l = (const Light_t *)data;
                int k = (int)(offset / 24);
                g.lookAt[k][0] = l->dir[0];
                g.lookAt[k][1] = l->dir[1];
                g.lookAt[k][2] = l->dir[2];
                g.lookAtSet = 1;
                g.lightsDirty = 1;
                break;
            }
            if (light >= 0 && light <= MAX_LIGHTS) {
                const Light_t *l = (const Light_t *)data;
                g.lights[light].col[0] = l->col[0];
                g.lights[light].col[1] = l->col[1];
                g.lights[light].col[2] = l->col[2];
                g.lights[light].dir[0] = l->dir[0];
                g.lights[light].dir[1] = l->dir[1];
                g.lights[light].dir[2] = l->dir[2];
                g.lightsDirty = 1;
            }
            break;
        }
        case G_MV_MATRIX: {
            /* gSPForceMatrix: the game's own product of model and projection,
               used until the next matrix load, while the model matrix loaded
               before it still turns the lights (Donald Duck: Goin' Quackers
               scales its characters only in this one). In F3DEX 1.x it
               comes in quarters. */
            unsigned int len = (((w0 >> 19) & 0x1F) + 1) * 8, part;
            if (offset + len > 64) break;
            memcpy((char *)g.forced + offset, data, len);
            for (part = offset / 16; part < (offset + len) / 16; part++) g.forcedParts |= 1 << part;
            if (g.forcedParts == 15) {
                g.forcedParts = 0;
                state_changed();
                mtx_from_n64(g.mvp, g.forced);
                g.mvpDirty = 0;
                mvpSerial++;
            }
            break;
        }
        default:
            break;
    }
}

static void cmd_settile(unsigned int w0, unsigned int w1) {
    Tile *t = &g.tiles[(w1 >> 24) & 7];
    state_changed();
    t->fmt = (w0 >> 21) & 7;
    t->siz = (w0 >> 19) & 3;
    t->line = (w0 >> 9) & 0x1FF;
    t->tmem = w0 & 0x1FF;
    t->palette = (w1 >> 20) & 0xF;
    t->cmt = (w1 >> 18) & 3;
    t->maskt = (w1 >> 14) & 0xF;
    t->shiftt = (w1 >> 10) & 0xF;
    t->cms = (w1 >> 8) & 3;
    t->masks = (w1 >> 4) & 0xF;
    t->shifts = w1 & 0xF;
}

static void cmd_load(unsigned int op, unsigned int w0, unsigned int w1) {
    Tile *t = &g.tiles[(w1 >> 24) & 7];
    unsigned int uls = (w0 >> 12) & 0xFFF, ult = w0 & 0xFFF;
    unsigned int lrs = (w1 >> 12) & 0xFFF, lrt = w1 & 0xFFF;
    unsigned int bytesPerTexel16 = (g.timgSiz == G_IM_SIZ_4b) ? 8 : (16u << (g.timgSiz - 1)); /* x16 */
    unsigned int words, i, slot = 0, oldest = ~0u;
    TmemLoad *load;

    /* A texture out of a frame buffer whose picture is still only on the GPU
       (see G_SETCIMG): read it back first. */
    if (pendingFb && g.timgAddr && op != G_LOADTLUT) {
        unsigned int a = (unsigned int)g.timgAddr & 0x00FFFFFF;
        if (a >= pendingFb && a < pendingFb + pendingFbWidth * SCREEN_H * 2) {
            static int logged;
            if (logged++ < 4)
                plat_log("n64rt gfx: frame buffer %06x read back for a texture at %06x", pendingFb, a);
            flush_batch();
            plat_gfx_read_back((unsigned short *)(0x80000000u | pendingFb),
                               pendingFbWidth < (unsigned)SCREEN_W ? (int)pendingFbWidth : SCREEN_W,
                               gameScissor[3] < SCREEN_H ? gameScissor[3] : SCREEN_H, (int)pendingFbWidth);
            pendingFb = 0;
        }
    }
    static unsigned int loadSerial, serial[MAX_LOADS];

    state_changed();

    if (op == G_LOADTLUT) {
        /* The palette starts at entry (uls, ult) of the texture image: games
           usually point the image at the palette itself, Perfect Dark at the
           texture with its palette after it (entries 696 on). Entries uls..lrs
           go to TMEM from the tile's address on; other palettes stay as
           earlier loads left them (BattleTanx loads its team colours'
           palettes once and picks one per tank by the tile's palette
           number). */
        const unsigned char *src = g.timgAddr ? g.timgAddr + ((uls >> 2) + (ult >> 2) * g.timgWidth) * 2 : NULL;
        int first = (int)t->tmem - 256, count = (int)(lrs >> 2) - (int)(uls >> 2) + 1;
        if (src == NULL || count <= 0) return;
        if (first < 0) { /* below the palette half: only what reaches into it counts */
            src += -first * 2;
            count += first;
            first = 0;
        }
        if (first + count > 256) count = 256 - first;
        if (count <= 0) return;
        memcpy(g.tlut + first * 2, src, (unsigned int)count * 2);
        g.tlutLoaded = 1;
        g.tlutSerial++;
        return;
    }

    if (op == G_LOADBLOCK) {
        /* lrs = number of texels - 1; TMEM holds them back to back. */
        words = ((lrs + 1) * bytesPerTexel16 / 16 + 7) / 8;
    } else {
        unsigned int rows = ((lrt - ult) >> 2) + 1;
        words = rows * (t->line ? t->line : 1);
    }
    if (words == 0) words = 1;

    /* A load replaces what it overlaps. An earlier load that starts below
       this one keeps its words below it, as TMEM does (Tony Hawk's Pro
       Skater loads 1 KB at word 0 for a texture that uses half of it, then a
       second texture at word 0x40; dropping the first left the board's spray
       untextured, a white quad). Others are dropped. Then reuse a free slot,
       else the oldest one. */
    for (i = 0; i < MAX_LOADS; i++) {
        TmemLoad *l = &g.loads[i];
        if (l->valid && l->tmem < t->tmem + words && t->tmem < l->tmem + l->words) {
            if (l->tmem < t->tmem)
                l->words = t->tmem - l->tmem;
            else
                l->valid = 0;
        }
    }
    for (i = 0; i < MAX_LOADS; i++) {
        if (!g.loads[i].valid) { slot = i; break; }
        if (serial[i] < oldest) { oldest = serial[i]; slot = i; }
    }
    load = &g.loads[slot];
    serial[slot] = ++loadSerial;

    load->valid = (g.timgAddr != NULL);
    load->tmem = t->tmem;
    load->words = words;
    load->lineBytes = t->line * 8;
    load->noSwap = 0;
    load->screen = 0;
    if (op == G_LOADBLOCK) {
        load->addr = g.timgAddr;
        load->stride = 0;
        /* With dxt 0 the RDP does not swap the 32-bit halves of odd rows as
           it loads; the image is then stored pre-swapped (the sprite
           library's SP_TEXSHUF), and sampling swaps them back. */
        load->noSwap = (w1 & 0xFFF) == 0;
        /* A row of the picture (Perfect Dark's full-screen effects: until
           2026-12-24 they showed whatever the frame buffer's memory held, an
           old picture over the new one). The image's width is any: the row
           is found by the frame buffer's. */
        if (g.timgSiz == G_IM_SIZ_16b && g.cimgSiz == G_IM_SIZ_16b && lrs < g.cimgWidth && is_shown_fb(g.cimgAddr)) {
            unsigned int a = (unsigned int)g.timgAddr & 0x00FFFFFF, size = g.cimgWidth * 2 * (unsigned int)SCREEN_H, fb = 0;
            if (a >= g.cimgAddr && a < g.cimgAddr + size) {
                fb = pictureBegun ? g.cimgAddr : 0;
                load->screen = 1;
            }
#ifdef N64RT_LAST_PICTURE
            else {
                fb = shown_fb_at(a, size);
                load->screen = 2;
                if (fb != 0 && !plat_gfx_last_ready()) {
                    /* The effect's first frame: the picture was not kept as a
                       texture. Load the row from the frame buffer's memory,
                       filled from the one on screen. Only that row: a frame
                       buffer can be shorter than the screen (220 lines), and
                       what follows it is the game's. */
                    unsigned int row = (a - fb) / 2 / g.cimgWidth;
                    plat_gfx_read_shown_row((unsigned short *)(0x80000000u | fb) + row * g.cimgWidth,
                                            (int)g.cimgWidth, SCREEN_H, (int)row);
                    fb = 0;
                }
            }
#endif
            if (fb != 0) {
                a = (a - fb) / 2;
                screenLoads = 1;
                load->sx = (int)(a % g.cimgWidth);
                load->sy = (int)(a / g.cimgWidth);
            } else {
                load->screen = 0;
            }
        }
    } else { /* G_LOADTILE: a rectangle out of an image timgWidth texels wide */
        unsigned int stride = (g.timgWidth * bytesPerTexel16) / 16;
        load->addr = g.timgAddr + (ult >> 2) * stride + ((uls >> 2) * bytesPerTexel16) / 16;
        load->stride = stride;
        if (g.timgSiz == G_IM_SIZ_16b && g.cimgSiz == G_IM_SIZ_16b && g.timgWidth == g.cimgWidth &&
            is_shown_fb(g.cimgAddr)) {
            unsigned int a = (unsigned int)g.timgAddr & 0x00FFFFFF, size = stride * (unsigned int)SCREEN_H, fb = 0;
            if (a >= g.cimgAddr && a < g.cimgAddr + size) {
                fb = pictureBegun ? g.cimgAddr : 0;
                load->screen = 1;
            } else {
                fb = shown_fb_at(a, size);
                load->screen = 2;
                /* Opt-in: some games put pictures of their own into a frame
                   buffer that is not in use. */
                if (fb != 0) {
                    static int told;
                    if (!told++)
                        plat_log("n64rt gfx: a texture out of a frame buffer shown before, frame %u", g.frame);
                }
#ifndef N64RT_LAST_PICTURE
                fb = 0;
#endif
            }
            if (fb != 0) {
                a = (a - fb) / 2;
                screenLoads = 1;
                load->sx = (int)(a % g.timgWidth + (uls >> 2));
                load->sy = (int)(a / g.timgWidth + (ult >> 2));
            } else {
                load->screen = 0;
            }
        }
    }
}

/* The draws shown through the depth-buffer marks (PLAT_ZMASKED) end when
   the render mode changes after one of them. */
static void end_zmask(unsigned int newModeL) {
    if (g.zMasked && newModeL != g.otherModeL) g.zMarked = g.zMasked = 0;
}

static void set_other_mode(int high, unsigned int w0, unsigned int w1) {
    unsigned int len = (w0 & 0xFF) + 1;
    unsigned int shift = 32 - ((w0 >> 8) & 0xFF) - len;
    unsigned int mask = ((len >= 32) ? 0xFFFFFFFFu : ((1u << len) - 1)) << shift;
    state_changed();
    if (high) {
        g.otherModeH = (g.otherModeH & ~mask) | (w1 & mask);
    } else {
        end_zmask((g.otherModeL & ~mask) | (w1 & mask));
        g.otherModeL = (g.otherModeL & ~mask) | (w1 & mask);
    }
}

static void set_color(unsigned char *dst, unsigned int w1) {
    state_changed();
    dst[0] = w1 >> 24;
    dst[1] = w1 >> 16;
    dst[2] = w1 >> 8;
    dst[3] = w1;
}

static void modify_vertex(unsigned int w0, unsigned int w1) {
    unsigned int where = (w0 >> 16) & 0xFF, idx = (w0 & 0xFFFF) / 2;
    LoadedVtx *v;
    if (idx >= MAX_VERTS) return;
    v = &g.verts[idx];
    switch (where) {
        case G_MWO_POINT_RGBA:
            v->r = w1 >> 24;
            v->g = w1 >> 16;
            v->b = w1 >> 8;
            v->a = w1;
            break;
        case G_MWO_POINT_ST:
            v->s = (float)(short)(w1 >> 16);
            v->t = (float)(short)(w1 & 0xFFFF);
            v->made = 0;
            break;
        case G_MWO_POINT_XYSCREEN: {
            /* A new place on the screen, in quarter pixels; depth and w stay
               (flames and light flashes: four vertices at one point, each
               then moved to a corner of the sprite). The
               microcode judged by the first place whether the vertex is in
               view: one that was not stays, so a triangle wholly off the
               screen is still dropped. */
            float sx = (float)(short)(w1 >> 16) * 0.25f, sy = (float)(short)(w1 & 0xFFFF) * 0.25f;
            static int told;
            if (!told++) plat_log("n64rt gfx: vertex moved on the screen at frame %u", g.frame);
            if (!(v->w > 0.0f) || g.vpScale[0] == 0.0f || g.vpScale[1] == 0.0f) break;
            if (v->x < -v->w || v->x > v->w || v->y < -v->w || v->y > v->w) break;
            v->x = (sx - g.vpTrans[0]) / g.vpScale[0] * v->w;
            v->y = (g.vpTrans[1] - sy) / g.vpScale[1] * v->w;
            v->prev = NULL;
            vtx_moved(v);
            break;
        }
        default: { /* G_MWO_POINT_ZSCREEN: no game here is known to use it */
            static int told;
            if (!told++) plat_log("n64rt gfx: not done: vertex word %02x changed at frame %u", where, g.frame);
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Interpreter loop                                                     */
/* ------------------------------------------------------------------ */

#define DL_STACK 18

void n64rt_gfx_set_microcode(int ucode) {
    g.s2dex = ucode == N64RT_UCODE_S2DEX;
    g.f3dex1 = ucode == N64RT_UCODE_F3DEX || ucode == N64RT_UCODE_FAST3D || ucode == N64RT_UCODE_F3DDKR;
    g.f3dex1 = g.f3dex1 || ucode == N64RT_UCODE_F3DPD || ucode == N64RT_UCODE_F3DTRI4;
    g.fast3d = ucode == N64RT_UCODE_FAST3D || ucode == N64RT_UCODE_F3DDKR || ucode == N64RT_UCODE_F3DPD ||
               ucode == N64RT_UCODE_F3DTRI4;
    g.f3ddkr = ucode == N64RT_UCODE_F3DDKR;
    g.f3dpd = ucode == N64RT_UCODE_F3DPD;
    g.f3dtri4 = ucode == N64RT_UCODE_F3DTRI4;
}

/* F3DPD, Rare's Fast3D for Perfect Dark (the decomp's gbi.h and gbiex.h;
   GLideN64's F3DPD). Fast3D's commands, except:
     0x04 vertices: 12 bytes each (x, y, z, flags, colour, s, t); the colour
                  byte is an offset into the colour table; n = bits 20-23 + 1,
                  first = bits 16-19
     0x07 colour table (G_COL): copied from memory, 4 bytes per entry (a
                  colour, or a normal when lighting is on)
     0xB1 four triangles (G_TRI4): indices 0-15 in nibbles, x and y in w1,
                  z in w0; a triangle with all three 0 is skipped */
static void pd_vertices(unsigned int w0, unsigned int w1, unsigned int cmdAddr) {
    const unsigned char *src = (const unsigned char *)seg_addr(w1);
    int n = ((w0 >> 20) & 0xF) + 1, v0 = (w0 >> 16) & 0xF, i;
    Vtx tmp[16];
    for (i = 0; i < n; i++, src += 12) {
        Vtx_t *v = &tmp[i].v;
        const unsigned char *c = g.pdColours + (src[7] & 0xFC);
        v->ob[0] = (short)((src[0] << 8) | src[1]);
        v->ob[1] = (short)((src[2] << 8) | src[3]);
        v->ob[2] = (short)((src[4] << 8) | src[5]);
        v->flag = 0;
        v->tc[0] = (short)((src[8] << 8) | src[9]);
        v->tc[1] = (short)((src[10] << 8) | src[11]);
        v->cn[0] = c[0];
        v->cn[1] = c[1];
        v->cn[2] = c[2];
        v->cn[3] = c[3];
    }
    if (v0 + n > 16) n = 16 - v0;
    if (n > 0) load_vertices(tmp, n, v0, cmdAddr, (unsigned int)seg_addr(w1));
#ifdef N64RT_DL_TRACE
    if (traceThis) {
        for (i = 0; i < n; i++)
            plat_log("PDV %d ob %d %d %d rgba %02x%02x%02x%02x clip %.2f %.2f %.2f %.2f", v0 + i, tmp[i].v.ob[0],
                     tmp[i].v.ob[1], tmp[i].v.ob[2], tmp[i].v.cn[0], tmp[i].v.cn[1], tmp[i].v.cn[2], tmp[i].v.cn[3],
                     g.verts[v0 + i].x, g.verts[v0 + i].y, g.verts[v0 + i].z, g.verts[v0 + i].w);
    }
#endif
}

static void pd_colours(unsigned int w0, unsigned int w1) {
    unsigned int len = w0 & 0xFFFF;
    if (len > sizeof(g.pdColours)) len = sizeof(g.pdColours);
    memcpy(g.pdColours, seg_addr(w1), len);
}

static void pd_tri4(unsigned int w0, unsigned int w1) {
    int i;
    for (i = 0; i < 4; i++) {
        int x = (w1 >> (i * 8)) & 0xF, y = (w1 >> (i * 8 + 4)) & 0xF, z = (w0 >> (i * 4)) & 0xF;
        if (x == 0 && y == 0 && z == 0) continue;
        draw_triangle(x, y, z);
    }
}

/* F3DDKR, Rare's Fast3D for Diddy Kong Racing (the decomp's f3ddkr.h; the
   high-level emulation in GLideN64 and Rice agrees). Fast3D's commands, except:
     0x01 matrix: loaded into slot (w0 >> 22) & 3 and made current; it is the
                  whole transform (model, view and projection)
     0x04 vertices: 10 bytes each (x, y, z, r, g, b, a); n = bits 19-23 + 1;
                  bit 16 appends them after the last load
     0x05 triangles: a list in memory, 16 bytes each (flags, three vertex
                  indices, three texture coordinates); n = bits 4-15
     0x07 display list: run for a number of commands (bits 16-23), no end
     move word 0x02: billboarding on/off; 0x0A: the current matrix slot.
   Returns 1 when it handled the command. */
static void dkr_select_matrix(int slot) {
    state_changed(); /* perspective or not, and its depth range, come from the matrix */
    memcpy(g.modelview[g.mvTop], g.dkrMtx[slot & 3], sizeof(g.dkrMtx[0]));
    mtx_identity(g.projection);
    g.mvpDirty = 1;
}

static void dkr_vertices(unsigned int w0, unsigned int w1, unsigned int cmdAddr) {
    const unsigned char *src = (const unsigned char *)seg_addr(w1);
    int n = ((w0 >> 19) & 0x1F) + 1, v0, i;
    Vtx tmp[32];
    if (w0 & 0x10000) {
        if (g.dkrBillboard) g.dkrNextVtx = 1;
    } else {
        g.dkrNextVtx = 0;
    }
    v0 = g.dkrNextVtx + ((w0 >> 9) & 0x1F);
    for (i = 0; i < n; i++, src += 10) {
        Vtx_t *v = &tmp[i].v;
        v->ob[0] = (short)((src[0] << 8) | src[1]);
        v->ob[1] = (short)((src[2] << 8) | src[3]);
        v->ob[2] = (short)((src[4] << 8) | src[5]);
        v->flag = 0;
        v->tc[0] = v->tc[1] = 0;
        v->cn[0] = src[6];
        v->cn[1] = src[7];
        v->cn[2] = src[8];
        v->cn[3] = src[9];
    }
    if (v0 + n > MAX_VERTS) n = MAX_VERTS - v0;
    if (n <= 0) return;
    load_vertices(tmp, n, v0, cmdAddr, (unsigned int)seg_addr(w1));
#ifdef N64RT_DL_TRACE
    if (traceThis) {
        char al[100];
        int q;
        for (q = 0; q < n && q < 32; q++) {
            unsigned a = g.verts[v0 + q].a;
            al[q * 3] = "0123456789abcdef"[a >> 4];
            al[q * 3 + 1] = "0123456789abcdef"[a & 15];
            al[q * 3 + 2] = ' ';
        }
        al[q * 3] = 0;
        plat_log("DKRA %s zw %.3f", al, g.verts[v0].z / g.verts[v0].w);
    }
    if (traceThis)
        plat_log("DKRV v0 %d n %d a %d fogmode %d mul %.0f off %.0f first ob %d %d %d rgba %02x%02x%02x%02x clip %.1f %.1f %.1f %.1f", v0, n, g.verts[v0].a, (g.geometryMode & G_FOG) != 0, g.fogMul, g.fogOff,
                 tmp[0].v.ob[0], tmp[0].v.ob[1], tmp[0].v.ob[2], tmp[0].v.cn[0], tmp[0].v.cn[1], tmp[0].v.cn[2],
                 tmp[0].v.cn[3], g.verts[v0].x, g.verts[v0].y, g.verts[v0].z, g.verts[v0].w);
#endif
    if (g.dkrBillboard) {
        /* Vertex 0 (the anchor) is added to each vertex after the transform,
           before the perspective divide, all four components (as GLideN64
           does): the billboard matrix gives the sprite's corners w = 0. */
        float ax = g.verts[0].x, ay = g.verts[0].y, az = g.verts[0].z, aw = g.verts[0].w;
        for (i = v0; i < v0 + n; i++) {
            g.verts[i].x += ax;
            g.verts[i].y += ay;
            g.verts[i].z += az;
            g.verts[i].w += aw;
            {
                /* the same for where they were, for the in-between pictures */
                const float *own = g.verts[i].prev, *anchor = g.verts[0].prev;
                IpFrame *fr = &ip.fr[ip.cur];
                g.verts[i].prev = NULL;
                if (ip.on && own != NULL && anchor != NULL && fr->nPos < IP_POS) {
                    float *was = fr->pos[fr->nPos++];
                    int k;
                    for (k = 0; k < 4; k++) was[k] = own[k] + anchor[k];
                    g.verts[i].prev = was;
                }
            }
            vtx_moved(&g.verts[i]);
        }
    }
    g.dkrNextVtx = v0 + n;
}

static void dkr_triangles(unsigned int w0, unsigned int w1) {
    const unsigned char *t = (const unsigned char *)seg_addr(w1);
    int n = (w0 >> 4) & 0xFFF, i, k;
    unsigned int savedMode = g.geometryMode;
    /* Texturing is switched by the triangle command itself (bit 16), and the
       triangles' coordinates are used as they are: the game's G_TEXTURE says
       off, scale 0. */
    int tex = (w0 >> 16) & 1;
    if (g.texOn != tex || g.texScaleS != 1.0f || g.texScaleT != 1.0f) {
        state_changed();
        g.texOn = tex;
        g.texScaleS = g.texScaleT = 1.0f;
    }
    for (i = 0; i < n; i++, t += 16) {
        int idx[3] = { t[1], t[2], t[3] };
        for (k = 0; k < 3; k++) {
            LoadedVtx *v;
            if (idx[k] >= MAX_VERTS) break;
            v = &g.verts[idx[k]];
            v->s = (short)((t[4 + k * 4] << 8) | t[5 + k * 4]) * g.texScaleS;
            v->t = (short)((t[6 + k * 4] << 8) | t[7 + k * 4]) * g.texScaleT;
            v->made = 0;
        }
        if (k < 3) continue;
#ifdef N64RT_DL_TRACE
        if (traceThis && i == 0)
            plat_log("DKRT n %d tex %d bb %d first %02x %d %d %d v0clip %.1f %.1f %.1f %.1f v1clip %.1f %.1f %.1f %.1f tex_id %d",
                     n, tex, g.dkrBillboard, t[0], idx[0], idx[1], idx[2], g.verts[idx[0]].x, g.verts[idx[0]].y,
                     g.verts[idx[0]].z, g.verts[idx[0]].w, g.verts[idx[1]].x, g.verts[idx[1]].y, g.verts[idx[1]].z,
                     g.verts[idx[1]].w, (int)g.draw.tex_id);
#endif
        g.geometryMode = (savedMode & ~G_CULL_BOTH) | ((t[0] & 0x40) ? 0 : G_CULL_BACK);
        draw_triangle(idx[0], idx[1], idx[2]);
    }
    g.geometryMode = savedMode;
    g.dkrNextVtx = 0;
}

/* F3DEX 1.x (F3DEX, F3DLX, used by Snowboard Kids): the same RSP model as
   F3DEX2 with different command numbers and encodings. Each command is
   rewritten into its F3DEX2 form (values from the 1.x branch of gbi.h) and
   then runs through the normal interpreter. Returns the F3DEX2 command
   number, or -1 for a command that has nothing to do here. */
#define F3DEX1_VTX 0x04
#define F3DEX1_MTX 0x01
#define F3DEX1_MOVEMEM 0x03
#define F3DEX1_DL 0x06
#define F3DEX1_TRI1 0xBF
#define F3DEX1_CULLDL 0xBE
#define F3DEX1_POPMTX 0xBD
#define F3DEX1_MOVEWORD 0xBC
#define F3DEX1_TEXTURE 0xBB
#define F3DEX1_SETOTHERMODE_H 0xBA
#define F3DEX1_SETOTHERMODE_L 0xB9
#define F3DEX1_ENDDL 0xB8
#define F3DEX1_SETGEOMETRYMODE 0xB7
#define F3DEX1_CLEARGEOMETRYMODE 0xB6
#define F3DEX1_LINE3D 0xB5
#define F3DEX1_RDPHALF_1 0xB4
#define F3DEX1_RDPHALF_2 0xB3
#define F3DEX1_MODIFYVTX 0xB2
#define F3DEX1_TRI2 0xB1
#define F3DEX1_BRANCH_Z 0xB0
#define F3DEX1_LOAD_UCODE 0xAF

/* Geometry mode bits that moved between the two formats. */
static unsigned int f3dex1_geometry(unsigned int m) {
    unsigned int out = m & ~(0x00000200u | 0x00001000u | 0x00002000u);
    if (m & 0x00000200u) out |= G_SHADING_SMOOTH; /* 1.x: 0x200 */
    if (m & 0x00001000u) out |= G_CULL_FRONT;     /* 1.x: 0x1000 */
    if (m & 0x00002000u) out |= G_CULL_BACK;      /* 1.x: 0x2000 */
    return out;
}

static int f3dex1_translate(unsigned int *pw0, unsigned int *pw1) {
    unsigned int w0 = *pw0, w1 = *pw1, op = w0 >> 24;
    if (op == 0xC0) return G_NOOP; /* F3DEX2's is 0x00 */
    if (op > 0xC0) return op;   /* RDP commands: identical */
    switch (op) {
        case F3DEX1_VTX: {
            unsigned int n = (w0 >> 10) & 0x3F, v0 = ((w0 >> 16) & 0xFF) / 2;
            if (g.fast3d) { /* (n - 1) << 20 | v0 << 16 | byte length; 16 vertices */
                n = ((w0 >> 20) & 0xF) + 1;
                v0 = (w0 >> 16) & 0xF;
            }
            *pw0 = (G_VTX << 24) | (n << 12) | (((v0 + n) & 0x7F) << 1);
            return G_VTX;
        }
        case F3DEX1_MTX: {
            unsigned int p = (w0 >> 16) & 0xFF, q = 0;
            if (p & 0x01) q |= G_MTX_PROJECTION; /* 1.x: projection 1, load 2, push 4 */
            if (p & 0x02) q |= G_MTX_LOAD;
            if (p & 0x04) q |= G_MTX_PUSH;
            *pw0 = (G_MTX << 24) | (((64 - 1) / 8) << 19) | (q ^ G_MTX_PUSH);
            return G_MTX;
        }
        case F3DEX1_MOVEMEM: {
            unsigned int index = (w0 >> 16) & 0xFF, len = w0 & 0xFFFF, offset;
            if (index == 0x80) { /* viewport */
                *pw0 = (G_MOVEMEM << 24) | (((len - 1) / 8 & 0x1F) << 19) | G_MV_VIEWPORT;
                return G_MOVEMEM;
            }
            if (index == 0x84 || index == 0x82) offset = index == 0x84 ? 0 : 24; /* look-at x, y */
            else if (index >= 0x86 && index <= 0x94) offset = ((index - 0x86) / 2 + 2) * 24; /* lights 0..7 */
            else if (index >= 0x98 && index <= 0x9E && !(index & 1)) { /* forced matrix: quarters 9E 98 9A 9C */
                offset = index == 0x9E ? 0 : (index - 0x96) / 2 * 16;
                *pw0 = (G_MOVEMEM << 24) | (((len - 1) / 8 & 0x1F) << 19) | ((offset / 8) << 8) | G_MV_MATRIX;
                return G_MOVEMEM;
            }
            else return -1; /* texture attributes */
            *pw0 = (G_MOVEMEM << 24) | (((len - 1) / 8 & 0x1F) << 19) | ((offset / 8) << 8) | G_MV_LIGHT;
            return G_MOVEMEM;
        }
        case F3DEX1_DL: return G_DL;
        case F3DEX1_TRI1:
            /* Fast3D names the vertex a flat triangle takes its colour from
               in the top byte; F3DEX's macros put that one first. */
            if (g.fast3d && ((w1 >> 24) == 1 || (w1 >> 24) == 2)) {
                unsigned int v0 = (w1 >> 16) & 0xFF, v1 = (w1 >> 8) & 0xFF, v2 = w1 & 0xFF;
                w1 = (w1 >> 24) == 1 ? (v1 << 16) | (v2 << 8) | v0 : (v2 << 16) | (v0 << 8) | v1;
            }
            if (g.fast3d) { /* vertex indices times 10, not 2 */
                *pw0 = (G_TRI1 << 24) | ((((w1 >> 16) & 0xFF) / 10 * 2) << 16) | ((((w1 >> 8) & 0xFF) / 10 * 2) << 8) |
                       ((w1 & 0xFF) / 10 * 2);
                return G_TRI1;
            }
            *pw0 = (G_TRI1 << 24) | (w1 & 0x00FFFFFF);
            return G_TRI1;
        case F3DEX1_TRI2: return g.fast3d ? -1 : G_TRI2;
        case F3DEX1_POPMTX:
            if (w1 & 1) return -1; /* the projection has no stack */
            *pw1 = 64;
            return G_POPMTX;
        case F3DEX1_MOVEWORD: {
            unsigned int index = w0 & 0xFF, offset = (w0 >> 8) & 0xFFFF;
            if (index == G_MW_NUMLIGHT) {
                /* 1.x counts the ambient light too: ((n + 1) * 32) | 0x80000000 */
                unsigned int n = (w1 & 0x7FFFFFFF) / 32;
                *pw1 = (n ? n - 1 : 0) * 24;
            } else if (index == G_MW_LIGHTCOL) {
                if (offset % 32) return -1; /* the second copy of each colour */
                offset = offset / 32 * 24;
            }
            *pw0 = (G_MOVEWORD << 24) | (index << 16) | offset;
            return G_MOVEWORD;
        }
        case F3DEX1_TEXTURE:
            *pw0 = (G_TEXTURE << 24) | (w0 & 0x00FFFFFF);
            return G_TEXTURE;
        case F3DEX1_SETOTHERMODE_H:
        case F3DEX1_SETOTHERMODE_L: {
            unsigned int shift = (w0 >> 8) & 0xFF, len = w0 & 0xFF, cmd;
            if (len == 0 || shift + len > 32) return -1;
            cmd = op == F3DEX1_SETOTHERMODE_H ? G_SETOTHERMODE_H : G_SETOTHERMODE_L;
            *pw0 = (cmd << 24) | ((32 - shift - len) << 8) | (len - 1);
            return cmd;
        }
        case F3DEX1_ENDDL: return G_ENDDL;
        case F3DEX1_SETGEOMETRYMODE:
            *pw0 = (G_GEOMETRYMODE << 24) | 0x00FFFFFF;
            *pw1 = f3dex1_geometry(w1);
            return G_GEOMETRYMODE;
        case F3DEX1_CLEARGEOMETRYMODE:
            *pw0 = (G_GEOMETRYMODE << 24) | (~f3dex1_geometry(w1) & 0x00FFFFFF);
            *pw1 = 0;
            return G_GEOMETRYMODE;
        case F3DEX1_RDPHALF_1: return G_RDPHALF_1;
        case F3DEX1_MODIFYVTX: return g.fast3d ? OP_RAW_RDP : G_MODIFYVTX; /* Fast3D: RDPHALF_CONT */
        case F3DEX1_BRANCH_Z: return g.fast3d ? -1 : G_BRANCH_Z;
        /* Fast3D: RDPHALF_2 sends the last word pair as CONT does
           (a sky may end a triangle so; texture rectangles take
           theirs before this). */
        case F3DEX1_RDPHALF_2: return g.fast3d ? OP_RAW_RDP : -1;
        case 0x00: /* G_SPNOOP */
        case F3DEX1_CULLDL:
        case F3DEX1_LINE3D:
        case F3DEX1_LOAD_UCODE:
        default:
            return -1;
    }
}

/* Records a frame buffer the game has presented (osViSwapBuffer). The list
   keeps the four shown last, newest first: games move their frame buffers
   (Perfect Dark between its title and the cutscenes). With the first four
   kept for good, every frame drawn into the new ones was taken for a
   picture in other memory and read back pixel by pixel: 8-16 frames a
   second in Perfect Dark's opening cutscenes, on the Wii and in Dolphin. */
void n64rt_gfx_note_framebuffer(const void *fb) {
    unsigned int a = (unsigned int)fb & 0x00FFFFFF;
    int i;
    if (shownFb[0] == a) return;
    for (i = 1; i < 3 && shownFb[i] != a; i++) {}
    for (; i > 0; i--) shownFb[i] = shownFb[i - 1];
    shownFb[0] = a;
}


/* A task that drew into a colour image that is not one of the frame buffers:
   copy the picture into that memory, as the RDP would have drawn it there. */
static void read_back_if_offscreen(void) {
    int i, w, h;
    /* Until two frame buffers have been shown, the one being drawn may be the
       other frame buffer (double buffering). */
    if (shownFb[1] == 0 || g.cimgAddr == 0 || g.cimgSiz != G_IM_SIZ_16b) return;
    for (i = 0; i < 4; i++)
        if (shownFb[i] == g.cimgAddr) return;
    w = g.cimgWidth < SCREEN_W ? (int)g.cimgWidth : SCREEN_W;
    h = SCREEN_H;
    i = taskScissorY1 > 0 ? taskScissorY1 : gameScissor[3];
    if (i > 0 && i < h) h = i;
    plat_gfx_read_back((unsigned short *)(0x80000000u | g.cimgAddr), w, h, (int)g.cimgWidth);
    {
        static unsigned int logged[8];
        for (i = 0; i < 8 && logged[i] != 0 && logged[i] != g.cimgAddr; i++) {}
        if (i < 8 && logged[i] == 0) {
            logged[i] = g.cimgAddr;
            plat_log("n64rt gfx: picture drawn into memory at %06x (%d wide, %d lines) read back", g.cimgAddr,
                     (int)g.cimgWidth, h);
        }
    }
}

#ifdef N64RT_LINE_UCODE
/* L3DEX's lines (gSPLine3D, gSPLineW3D), from when a list loads that
   microcode until its end; F3DEX itself has none. N64RT_LINE_UCODE is the
   physical address of the game's L3DEX text. A line is a strip of constant
   width on the screen: 1.5 pixels and half a pixel for each unit of wd. */
static int lineUcode;

static void draw_line(int i0, int i1, int wd) {
    /* The last four places of the vertex buffer: F3DEX 1.x has 32. */
    enum { T = MAX_VERTS - 4 };
    LoadedVtx e[2];
    unsigned int mode = g.geometryMode;
    float half = (1.5f + 0.5f * (float)wd) * 0.5f, d0, d1, dx, dy, len, sx = g.vpScale[0], sy = g.vpScale[1];
    int i;
    if (i0 >= T || i1 >= T || sx == 0.0f || sy == 0.0f) return;
    e[0] = g.verts[i0];
    e[1] = g.verts[i1];
    /* Cut at the near plane, so that both ends have a place on the screen. */
    d0 = e[0].z + e[0].w;
    d1 = e[1].z + e[1].w;
    if ((d0 <= 0.0f || e[0].w <= 0.0f) && (d1 <= 0.0f || e[1].w <= 0.0f)) return;
    if (d0 <= 0.0f || d1 <= 0.0f) {
        LoadedVtx *out = d0 <= 0.0f ? &e[0] : &e[1];
        const LoadedVtx *in = d0 <= 0.0f ? &e[1] : &e[0];
        float dOut = d0 <= 0.0f ? d0 : d1, dIn = d0 <= 0.0f ? d1 : d0;
        float t = dIn / (dIn - dOut) * 0.999f;
        out->x = in->x + (out->x - in->x) * t;
        out->y = in->y + (out->y - in->y) * t;
        out->z = in->z + (out->z - in->z) * t;
        out->w = in->w + (out->w - in->w) * t;
        out->s = in->s + (out->s - in->s) * t;
        out->t = in->t + (out->t - in->t) * t;
        out->r = (unsigned char)(in->r + (out->r - in->r) * t);
        out->g = (unsigned char)(in->g + (out->g - in->g) * t);
        out->b = (unsigned char)(in->b + (out->b - in->b) * t);
        out->a = (unsigned char)(in->a + (out->a - in->a) * t);
    }
    if (e[0].w <= 0.0f || e[1].w <= 0.0f) return;
    dx = (e[1].x / e[1].w - e[0].x / e[0].w) * sx;
    dy = (e[1].y / e[1].w - e[0].y / e[0].w) * sy;
    len = sqrtf(dx * dx + dy * dy);
    if (len > 0.0f) {
        float t = dx;
        dx = -dy / len * half / sx;
        dy = t / len * half / sy;
    } else {
        dx = half / sx;
        dy = 0.0f;
    }
    for (i = 0; i < 4; i++) {
        LoadedVtx *v = &g.verts[T + i];
        float side = (i & 1) ? 1.0f : -1.0f;
        *v = e[i >> 1];
        v->x += dx * side * v->w;
        v->y += dy * side * v->w;
        v->prev = NULL;
        v->made = 0;
        vtx_moved(v);
    }
    g.geometryMode &= ~G_CULL_BOTH; /* a line has no back */
    drawingLine = 1;
    draw_triangle(T, T + 1, T + 2);
    draw_triangle(T + 1, T + 3, T + 2);
    drawingLine = 0;
    g.geometryMode = mode;
}
#endif

/* Where a frame's time goes, for the log: microseconds in display lists and
   in in-between pictures (both CPU, other threads' share included). */
static unsigned int usLists;
static void run_list(Gfx *list);
void n64rt_gfx_run(Gfx *list) {
    unsigned int from = plat_time_us();
    run_list(list);
    usLists += plat_time_us() - from;
}

static void run_list(Gfx *list) {
    static int initialised;
    const Gfx *stack[DL_STACK];
    const Gfx *cmd = list, *dlFrom = NULL;
    int budget;
    int sp = 0;
    int left[DL_STACK + 1]; /* F3DDKR: commands left in a counted list (-1: until its end) */

    taskScissorY1 = 0;
    if (taskFb != 0) prevTaskFb = taskFb;
    taskFb = 0;
    trisBeforeTask = stats.tris;
    if (!initialised) {
        int i;
        initialised = 1;
        for (i = 0; i < MAX_VERTS; i++) vtx_moved(&g.verts[i]);
        g.screenW = 320;
        g.screenH = 240;
    }
    if (viSizeW != 0 && (viSizeW != g.screenW || viSizeH != g.screenH)) {
        g.screenW = viSizeW;
        g.screenH = viSizeH;
        plat_gfx_set_screen(viSizeW, viSizeH);
        g.stateDirty = 1;
    }
    if (initialised == 1) {
        initialised = 2;
        mtx_identity(g.projection);
        mtx_identity(g.modelview[0]);
        g.mvpDirty = 1;
        g.vpScale[0] = g.vpTrans[0] = SCREEN_W / 2;
        g.vpScale[1] = g.vpTrans[1] = SCREEN_H / 2;
        g.texScaleS = g.texScaleT = 1.0f;
        /* Texture perspective correction on until the game says otherwise:
           Harvest Moon 64 never sets it and draws as if it were on. */
        g.otherModeH = G_TP_PERSP;
        g.stateDirty = 1;
    }
    /* The RSP task starts with an empty matrix stack. */
    g.mvTop = 0;
    g.zMarked = g.zMasked = 0;
    left[0] = -1;
#ifdef N64RT_LINE_UCODE
    lineUcode = 0;
#endif
#ifdef N64RT_DL_TRACE
    /* Debug: log every command (and matrix) of the display lists that start
       on the first test-script frame at or after N64RT_DL_TRACE (the frame
       numbers of `shot` lines; test builds only). Decided per list: the
       frame can change while a list is being drawn. */
    {
        extern unsigned int plat_test_frame(void);
        static int traceFrame = -1;
        int f = (int)plat_test_frame();
        if (f >= N64RT_DL_TRACE && traceFrame < 0) traceFrame = f;
        traceThis = traceFrame >= 0 && traceFrame == f;
    }
#endif

    for (budget = 0;; budget++) {
        unsigned int w0, w1, op;
        if (budget >= 4000000) {
            /* A list that never ends: it reached memory that is not a
               display list. Stopped, so that the game waits a frame instead
               of for ever. */
            static int logged;
            if (logged++ < 4) plat_log("n64rt gfx: display list %08x stopped after %d commands", (unsigned)list, budget);
            flush_batch();
            return;
        }
        if (g.f3ddkr) {
            /* A counted display list (F3DDKR 0x07) returns after its last command. */
            while (sp > 0 && left[sp] == 0) cmd = stack[--sp];
            if (left[sp] > 0) left[sp]--;
        }
        w0 = cmd->words.w0;
        w1 = cmd->words.w1;
        op = w0 >> 24;
        cmd++;
        stats.cmds++;
        stats.ops[op]++;
#ifdef N64RT_DL_TRACE
        {
            /* Debug: log every command of the first frame whose game tick is at
               least N64RT_DL_TRACE. */
            if (traceThis)
                plat_log("DL %p %08x %08x", (void *)(cmd - 1), w0, w1);
        }
#endif

        if (g.f3ddkr) {
            int done = 1;
            switch (op) {
                case 0x01: /* matrix into a slot */
                    if ((w0 & 0xFFFF) == 64) {
                        int slot = (w0 >> 22) & 3;
                        mtx_from_n64(g.dkrMtx[slot], seg_addr(w1));
                        dkr_select_matrix(slot);
                    }
                    break;
                case 0x04:
                    dkr_vertices(w0, w1, (unsigned int)(cmd - 1));
                    break;
                case 0x05:
                    dkr_triangles(w0, w1);
                    break;
                case 0x07: /* display list of a given length */
                    if (sp < DL_STACK) {
                        stack[sp++] = cmd;
                        left[sp] = (w0 >> 16) & 0xFF;
                        cmd = (const Gfx *)seg_addr(w1);
                    }
                    break;
                case 0xBC: /* move word */
                    if ((w0 & 0xFF) == 0x02) {
                        if (g.dkrBillboard != (int)(w1 & 1)) state_changed();
                        g.dkrBillboard = w1 & 1;
                    } else if ((w0 & 0xFF) == 0x0A) {
                        dkr_select_matrix((w1 >> 6) & 3);
                    } else {
                        done = 0;
                    }
                    break;
                default:
                    done = 0;
                    break;
            }
            if (done) continue;
        }
        if (g.f3dpd && (op == 0x04 || op == 0x07 || op == 0xB1)) {
            if (op == 0x04) pd_vertices(w0, w1, (unsigned int)(cmd - 1));
            else if (op == 0x07) pd_colours(w0, w1);
            else pd_tri4(w0, w1);
            continue;
        }
        if (g.f3dtri4 && op == 0xB1) {
            pd_tri4(w0, w1);
            continue;
        }
        if (g.f3dex1) {
            int op2;
#ifdef N64RT_LINE_UCODE
            if (op == F3DEX1_LOAD_UCODE) lineUcode = (w1 & 0x00FFFFFF) == N64RT_LINE_UCODE;
            if (op == F3DEX1_LINE3D && lineUcode) {
                draw_line(((w1 >> 16) & 0xFF) / 2, ((w1 >> 8) & 0xFF) / 2, w1 & 0xFF);
                continue;
            }
#endif
            op2 = f3dex1_translate(&w0, &w1);
            if (op2 < 0) {
                stats.f3dex1Skipped++;
                continue;
            }
            op = op2;
        }
        if (g.s2dex && (op <= 0x0B || (op >= 0xC1 && op <= 0xC4) || op == 0xDA || op == 0xDC || op == 0xB0 ||
                        op == 0xB1)) {
            /* S2DEX object and background commands: not implemented yet. (Its
               numbers overlap F3DEX2's geometry commands.) */
            stats.s2dexSkipped++;
            continue;
        }

        switch (op) {
            case G_TEXRECT:
            case G_TEXRECTFLIP: {
                /* The texture coordinates follow in two more commands. */
                unsigned int st = cmd[0].words.w1, dsdt = cmd[1].words.w1;
                cmd += 2;
                tex_rect(w0, w1, st, dsdt, op == G_TEXRECTFLIP);
                break;
            }
            case G_NOOP:
                if ((w0 & 0xFFFFFF) == IP_ORIGIN) {
                    ip.org[1] = w1 != IP_NO_ORIGIN;
                    ip.org[0] = ip.org[1] ? (short)(w1 >> 16) : 0;
                    ip.org[2] = ip.org[1] ? (short)w1 : 0;
                    mvpSerial++;
                }
                break;
            case G_SPNOOP:
            case G_RDPLOADSYNC:
            case G_RDPPIPESYNC:
            case G_RDPTILESYNC:
            case G_RDPFULLSYNC:
            case G_SETKEYR:
            case G_SETKEYGB:
            case G_SETCONVERT:
            case G_RDPHALF_1:
                g.rdpHalf1 = w1;
                break;
            case G_SETPRIMDEPTH: {
                unsigned int depth = (w1 >> 16) & 0x7FFF;
                if (depth != g.primDepth) {
                    if (g.otherModeL & G_ZS_PRIM) state_changed();
                    g.primDepth = depth;
                }
                break;
            }
            case G_BRANCH_Z: {
                /* gSPBranchLessZ: jump to the display list given by the
                   preceding G_RDPHALF_1 when the vertex's screen depth is at
                   most w1 (16.16, the viewport's 0..0x3FF depth range). Games
                   use it to pick a model's level of detail by distance. */
                const LoadedVtx *v = &g.verts[((w0 & 0xFFF) >> 1) % MAX_VERTS];
                if (v->w > 0.0f) {
                    float zs = v->z / v->w * (g.vpScale[2] * 4.0f) + g.vpTrans[2] * 4.0f;
                    if (zs <= (float)w1 * (1.0f / 65536.0f)) cmd = (const Gfx *)seg_addr(g.rdpHalf1);
                }
                break;
            }
            case OP_RAW_RDP:
                raw_rdp(g.rdpHalf1, w1);
                break;
            case G_RDPHALF_2:
            case G_CULLDL:
            case G_LOAD_UCODE:
                break;

            case G_VTX: {
                int n = (w0 >> 12) & 0xFF;
                int v0 = ((w0 >> 1) & 0x7F) - n;
                if (v0 >= 0) load_vertices((const Vtx *)seg_addr(w1), n, v0, (unsigned int)(cmd - 1), (unsigned int)seg_addr(w1));
                break;
            }
            case G_MODIFYVTX:
                modify_vertex(w0, w1);
                break;
            case G_TRI1:
                draw_triangle(((w0 >> 16) & 0xFF) / 2, ((w0 >> 8) & 0xFF) / 2, (w0 & 0xFF) / 2);
                break;
            case G_TRI2:
            case G_QUAD:
                draw_triangle(((w0 >> 16) & 0xFF) / 2, ((w0 >> 8) & 0xFF) / 2, (w0 & 0xFF) / 2);
                draw_triangle(((w1 >> 16) & 0xFF) / 2, ((w1 >> 8) & 0xFF) / 2, (w1 & 0xFF) / 2);
                break;

            case G_MTX:
                cmd_matrix(w0, w1);
                break;
            case G_POPMTX: {
                unsigned int n = w1 / 64;
                while (n-- && g.mvTop > 0) g.mvTop--;
                g.mvpDirty = 1;
                g.lightsDirty = 1;
                state_changed();
                break;
            }
            case G_GEOMETRYMODE:
                state_changed();
                g.geometryMode = (g.geometryMode & (w0 & 0x00FFFFFF)) | w1;
                break;
            case G_TEXTURE:
                state_changed();
                g.texTile = (w0 >> 8) & 7;
                g.texLevel = (w0 >> 11) & 7;
                g.texOn = (w0 & 0xFF) != 0;
                g.texScaleS = (float)(w1 >> 16) * (1.0f / 65536.0f);
                g.texScaleT = (float)(w1 & 0xFFFF) * (1.0f / 65536.0f);
                break;
            case G_MOVEWORD:
                cmd_moveword(w0, w1);
                break;
            case G_MOVEMEM:
                cmd_movemem(w0, w1);
                break;

            case G_DL:
                if (((w0 >> 16) & 0xFF) == G_DL_PUSH) {
                    if (sp < DL_STACK) {
                        stack[sp++] = cmd;
                    } else {
                        /* Most likely a list that ran past the end of its
                           buffer into the one that calls it (BattleTanx
                           with four players): drawn again and again. */
                        static int logged;
                        if (logged++ < 4)
                            plat_log("n64rt gfx: display lists nested deeper than %d (call from %08x to %08x)", DL_STACK,
                                     (unsigned)(cmd - 1), (unsigned)w1);
                    }
                }
                left[sp] = -1;
                dlFrom = cmd - 1;
                cmd = (const Gfx *)seg_addr(w1);
                if (((unsigned int)cmd & 0x00FFFFFF) < 0x10000) {
                    /* No display list lives in the first 64 KB: an unset
                       segment (or an address the game never gave the RSP).
                       The call is skipped. */
                    static int logged;
                    if (logged++ < 4)
                        plat_log("n64rt gfx: display list call to %08x (from %08x) lands at %08x; segments %x %x %x %x %x %x %x %x %x",
                                 (unsigned)w1, (unsigned)dlFrom, (unsigned)cmd, g.segments[0], g.segments[1],
                                 g.segments[2], g.segments[3], g.segments[4], g.segments[5], g.segments[6],
                                 g.segments[7], g.segments[8]);
                    cmd = dlFrom + 1;
                    if (((w0 >> 16) & 0xFF) == G_DL_PUSH && sp > 0) sp--;
                }
                break;
            case G_ENDDL:
                if (sp == 0) {
                    flush_batch();
                    read_back_if_offscreen();
                    return;
                }
                cmd = stack[--sp];
                break;

            case G_SETOTHERMODE_L:
                set_other_mode(0, w0, w1);
                break;
            case G_SETOTHERMODE_H:
                set_other_mode(1, w0, w1);
                break;
            case G_RDPSETOTHERMODE:
                state_changed();
                end_zmask(w1);
                g.otherModeH = w0 & 0x00FFFFFF;
                g.otherModeL = w1;
                break;
            case G_SETCOMBINE:
                state_changed();
                g.combineHi = w0 & 0x00FFFFFF;
                g.combineLo = w1;
                break;

            case G_SETTIMG:
                g.timgFmt = (w0 >> 21) & 7;
                g.timgSiz = (w0 >> 19) & 3;
                g.timgWidth = (w0 & 0xFFF) + 1;
                g.timgAddr = (const unsigned char *)seg_addr(w1);
                break;
            case G_SETTILE:
                cmd_settile(w0, w1);
                break;
            case G_SETTILESIZE: {
                Tile *t = &g.tiles[(w1 >> 24) & 7];
                state_changed();
                t->uls = (w0 >> 12) & 0xFFF;
                t->ult = w0 & 0xFFF;
                t->lrs = (w1 >> 12) & 0xFFF;
                t->lrt = w1 & 0xFFF;
                break;
            }
            case G_LOADBLOCK:
            case G_LOADTILE:
            case G_LOADTLUT:
                cmd_load(op, w0, w1);
                break;

            case G_SETSCISSOR: {
                int x0 = ((w0 >> 12) & 0xFFF) >> 2, y0 = (w0 & 0xFFF) >> 2;
                int x1 = ((w1 >> 12) & 0xFFF) >> 2, y1 = (w1 & 0xFFF) >> 2;
                flush_batch();
                /* A scissor over a whole colour image gives the frame's size
                   (Perfect Dark switches between 576x480 for its intro and
                   320x240 for its menus; the VI stretches either across the
                   screen). */
                if (!viSized && x0 == 0 && y0 == 0 && x1 == (int)g.cimgWidth && x1 >= 256 && y1 >= 200 &&
                    (x1 != g.screenW || y1 != g.screenH)) {
                    g.screenW = x1;
                    g.screenH = y1;
                    plat_gfx_set_screen(x1, y1);
                    g.stateDirty = 1;
                }
                out_scissor(x0, y0, x1, y1);
                break;
            }
            case G_FILLRECT:
                fill_rect(((w1 >> 12) & 0xFFF) >> 2, (w1 & 0xFFF) >> 2, ((w0 >> 12) & 0xFFF) >> 2,
                          (w0 & 0xFFF) >> 2);
                break;
            case G_SETFILLCOLOR:
                g.fillColor = w1;
                break;
            case G_SETFOGCOLOR:
                set_color(g.fog, w1);
                break;
            case G_SETBLENDCOLOR:
                set_color(g.blend, w1);
                break;
            case G_SETPRIMCOLOR:
                set_color(g.prim, w1);
                g.primMinLod = (w0 >> 8) & 0xFF;
                g.primLod = w0 & 0xFF;
                break;
            case G_SETENVCOLOR:
                set_color(g.env, w1);
                break;
            case G_SETCIMG:
                /* Through the segment table: Diddy Kong Racing gives both
                   images as segment addresses (0x01000000, 0x02000000), whose
                   low bits alone are equal (0), so every filled rectangle
                   looked like a depth clear and was dropped (the file
                   select's highlight). */
                state_changed();
                {
                    unsigned int to = (unsigned int)seg_addr(w1) & 0x00FFFFFF;
                    /* Drawing into other memory in the middle of a list.
                       Leaving a frame buffer: its picture so far is only on
                       the GPU; it is read back into the frame buffer's
                       memory if the list then loads a texture from there
                       (cmd_load). Banjo-Kazooie's pause menu copies the last
                       frame into the depth buffer's memory with texture
                       rectangles and draws it back behind the menu.
                       Returning to a frame buffer: what was drawn into the
                       other memory is read back there. The screen is not
                       restored: such copies cover it with the same picture. */
                    if (to != g.cimgAddr && shownFb[1] != 0 && g.cimgAddr != 0) {
                        if (is_shown_fb(g.cimgAddr) && !is_shown_fb(to)) {
                            /* (Only while the GPU has that picture. Once it is
                               shown the memory may be something else: after
                               a level change in Perfect Dark, the new
                               level's first texture from the old frame
                               buffer's place had a picture written over the
                               models there, 2026-12-26.) */
                            pendingFb = g.cimgSiz == G_IM_SIZ_16b && pictureFb == g.cimgAddr ? g.cimgAddr : 0;
                            pendingFbWidth = g.cimgWidth;
                            offscreenDrawn = 0;
                        } else if (!is_shown_fb(g.cimgAddr) && is_shown_fb(to)) {
                            flush_batch();
                            if (offscreenDrawn > 0 && g.cimgSiz == G_IM_SIZ_16b)
                                plat_gfx_read_back((unsigned short *)(0x80000000u | g.cimgAddr),
                                                   g.cimgWidth < (unsigned)SCREEN_W ? (int)g.cimgWidth : SCREEN_W,
                                                   offscreenDrawn < SCREEN_H ? offscreenDrawn : SCREEN_H,
                                                   (int)g.cimgWidth);
                            pendingFb = 0;
                            offscreenDrawn = 0;
                        }
                    }
                    g.cimgAddr = to;
                    if (taskFb == 0 && is_shown_fb(to)) {
                        taskFb = to;
                        if (prevTaskFb != 0 && to != prevTaskFb && trisBeforeTask > 0 && n64rt_gfx_frame_unshown != NULL) {
                            flush_batch();
                            n64rt_gfx_frame_unshown();
                        }
                        pictureFb = to;
                    }
                }
                g.cimgWidth = (w0 & 0xFFF) + 1;
                g.cimgSiz = (w0 >> 19) & 3;
                break;
            case G_SETZIMG:
                g.zimgAddr = (unsigned int)seg_addr(w1) & 0x00FFFFFF;
                break;

            default:
                if (!unknownSeen[op]) {
                    unknownSeen[op] = 1;
                    plat_log("n64rt gfx: unhandled display list command 0x%02x (w0 %08x w1 %08x) at %08x, list %08x, last call at %08x (%08x %08x)",
                             op, (unsigned)w0, (unsigned)w1, (unsigned)(cmd - 1), (unsigned)list, (unsigned)dlFrom,
                             dlFrom ? (unsigned)dlFrom->words.w0 : 0, dlFrom ? (unsigned)dlFrom->words.w1 : 0);
                }
                break;
        }
    }
}

/* The game shows a frame buffer whose picture was copied out already, and has
   started no display task since (`tasks` of them): the N64 goes on showing
   it. Here it is gone from the GPU, and the copy came out black. Both
   BattleTanx games show their last picture again when the next one is not
   ready in time (2026-12-26). A picture of another buffer drawn meanwhile is
   shown early, at this swap, as before: only its own swap then finds nothing
   new. (Leaving it for its own swap put every picture up when the next task
   started, not at the game's even swaps.) */
int n64rt_gfx_is_repeat(const void *fb, unsigned int tasks) {
    static int told;
    unsigned int a = (unsigned int)fb & 0x00FFFFFF, last = swappedFb;
    swappedFb = a;
    if (tasks != 0 || copiedFb == 0) return 0;
    if (a == copiedFb || a == last) return 1;
    if (told++ < 5)
        plat_log("n64rt gfx: frame %u: frame buffer %06x shown with nothing drawn since %06x (last swap to %06x)", g.frame, a,
                 copiedFb, last);
    return 0;
}

void n64rt_gfx_swap(int wait) {
    flush_batch();
    copiedFb = pictureFb;
    pictureFb = 0;
    pendingFb = 0;
    pictureBegun = screenLoads = 0;
    screenCopyOld = 1;
#ifdef N64RT_KEEP_EMPTY
    if (!frameDrew && plat_gfx_keep_frame()) return;
    frameDrew = 0;
#endif
    if (n64rt_opt_interp && ip.ready == 0) ip_setup();
    if (!n64rt_opt_interp) pace_reset();
    if (ip.ready > 0 && (n64rt_opt_interp || ip.on)) {
        unsigned int now = plat_gfx_retrace_count();
        int mids = n64rt_opt_interp ? pace_frame(now - ip.lastSwap) : 0;
        ip.lastSwap = now;
        if (!ip.on || !ip.prevOk) mids = 0;
        ip_finish();
        plat_gfx_end_frame_interp(wait, mids, ip_draw_mid);
        ip.prevOk = ip.on;
        ip.cur ^= 1;
    } else {
        plat_gfx_end_frame(wait);
    }
    depthWritten = 0;
    g.frame++;
#ifndef N64RT_STATS_EVERY
#define N64RT_STATS_EVERY 300 /* frames per line; 1 to see where a slow stretch comes from */
#endif
    if ((g.frame % N64RT_STATS_EVERY) == N64RT_STATS_EVERY / 2) {
        char line[200];
        unsigned int i, n = 0;
        static const char hex[] = "0123456789abcdef";
        plat_log("n64rt gfx: frame %u: %u cmds, %u tris (%u clipped, %u culled, %u drawn, %u missing texture, %u past near, %u past far, %u S2DEX skipped, %u F3DEX1 skipped, %u not a number)",
                 g.frame, stats.cmds, stats.tris, stats.clipped, stats.culled, stats.drawn, stats.texMissing, stats.pastNear, stats.pastFar, stats.s2dexSkipped, stats.f3dex1Skipped, stats.nonFinite);
        if (flatShaded)
            plat_log("n64rt gfx: frame %u: %u triangles shaded flat so far", g.frame, flatShaded);
        if (stats.flatCut)
            plat_log("n64rt gfx: frame %u: %u triangles past the near plane split (the part past it at its depth)", g.frame,
                     stats.flatCut);
        for (i = 0; i < 256 && n < sizeof(line) - 12; i++) {
            if (stats.ops[i]) {
                unsigned int c = stats.ops[i] > 9999 ? 9999 : stats.ops[i];
                line[n++] = hex[i >> 4];
                line[n++] = hex[i & 15];
                line[n++] = ':';
                if (c >= 1000) line[n++] = '0' + c / 1000;
                if (c >= 100) line[n++] = '0' + (c / 100) % 10;
                if (c >= 10) line[n++] = '0' + (c / 10) % 10;
                line[n++] = '0' + c % 10;
                line[n++] = ' ';
            }
        }
        line[n] = 0;
        plat_log("n64rt gfx: ops %s", line);
        {
            static unsigned int behind0, wait0;
            unsigned int behind = plat_gpu_behind_us, waited = plat_gpu_wait_us;
            plat_log("n64rt gfx: time a frame (us): lists %u, in-between %u, GPU done %u after the CPU, waited for it %u",
                     usLists / N64RT_STATS_EVERY, usMidDraw / N64RT_STATS_EVERY,
                     (behind - behind0) / N64RT_STATS_EVERY, (waited - wait0) / N64RT_STATS_EVERY);
            usLists = usMidDraw = 0;
            behind0 = behind;
            wait0 = waited;
        }
        if (pace.stops) {
            plat_log("n64rt gfx: in-between: stopped %u times to keep the game's pace (last 300 frames)", pace.stops);
            pace.stops = 0;
        }
        if (ip.on || ip.pictures) {
            plat_log("n64rt gfx: in-between: %u of %u loads matched, %u pictures (last 300 frames)", ip.matched,
                     ip.loads, ip.pictures);
            plat_log("n64rt gfx: in-between: %u loads moved as their matrix, %u camera cuts (%u in a view), %u spinning",
                     ip.byMtx, ip.cuts, ip.viewCuts, ip.spun);
            ip.matched = ip.loads = ip.pictures = ip.byMtx = ip.cuts = ip.viewCuts = ip.spun = 0;
        }
    }
    memset(&stats, 0, sizeof(stats));
    if ((g.frame % 60) == 0) evict_textures();
    /* Everything is re-derived at the first draw of the next frame. */
    g.stateDirty = 1;
    ip_begin_frame();
}

