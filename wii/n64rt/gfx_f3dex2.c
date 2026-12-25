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
} LoadedVtx;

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
    LoadedVtx verts[MAX_VERTS];
    unsigned int geometryMode;
    unsigned int segments[16];
    float texScaleS, texScaleT;
    int texOn, texTile, texLevel; /* G_TEXTURE: on, tile, mipmap levels past the first */
    float vpScale[3], vpTrans[3];
    unsigned int rdpHalf1; /* operand for G_BRANCH_Z */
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
    const float *batchPrev[BATCH_VERTS];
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
   (G_VTX) is matched with the same load in the previous frame: by the G_VTX
   command's address, failing that the vertex data's address, failing that
   the vertex data itself (games that rebuild their vertex lists every frame,
   such as Harvest Moon 64, put them somewhere else each time), taking among
   repeated uses (a model drawn several times) the one nearest on screen.
   When the frame is presented, the recording is drawn once more (twice for a
   20-a-second game) with each matched vertex part way between its previous
   and its current position, and those pictures are shown on the retraces
   before the game's own. The game itself is untouched; it is shown one
   retrace later than without. Vertices with no match (new objects, a camera
   cut, 2D rectangles) are drawn where the game put them. */
#define IP_POS 32768   /* vertices loaded per frame */
#define IP_LOADS 6144  /* G_VTX commands per frame */
#define IP_HASH 2048
#define IP_RVTX 65536  /* vertices drawn per frame */
#define IP_RECS 8192   /* draws, viewport and scissor changes per frame */
#define IP_SEARCH 48   /* candidates looked at per load */
#define IP_SEARCH_DATA 256 /* by contents: many identical pieces (floor tiles) */
#define IP_NEAR 0.35f  /* farther than this (screen halves) is not the same thing */

typedef struct {
    unsigned int keyA, keyB, keyC; /* G_VTX command address, vertex data address, vertex data hash */
    int pos, nextA, nextB, nextC;
    short n;
    unsigned char taken;
    float cx, cy, cw; /* where it is: centre on screen, depth */
} IpLoad;

typedef struct {
    float (*pos)[4];
    IpLoad *loads;
    int *headA, *headB, *headC;
    int nPos, nLoads;
} IpFrame;

enum { IP_DRAW, IP_VIEWPORT, IP_SCISSOR };
typedef struct {
    int kind, first, n;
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
    PlatVtx *rv;
    const float **rp;
    int nRv;
    float vp[4]; /* the viewport as last set */
    unsigned int lastSwap, periods[4], periodIdx;
    unsigned int loads, matched, pictures; /* statistics */
} ip;

#define IP_ABS(v) ((v) < 0.0f ? -(v) : (v))

static unsigned int ip_hash(unsigned int k) { return ((k >> 3) ^ (k >> 13) ^ (k >> 21)) & (IP_HASH - 1); }

static void ip_setup(void) {
    unsigned int frameBytes = IP_POS * 16 + IP_LOADS * sizeof(IpLoad) + 3 * IP_HASH * sizeof(int);
    unsigned int total = 2 * frameBytes + IP_RECS * sizeof(IpRec) + IP_RVTX * (sizeof(PlatVtx) + sizeof(float *));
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
    }
    ip.recs = (IpRec *)m;
    m += IP_RECS * sizeof(IpRec);
    ip.rv = (PlatVtx *)m;
    m += IP_RVTX * sizeof(PlatVtx);
    ip.rp = (const float **)m;
    ip.ready = 1;
    plat_log("n64rt gfx: in-between frames ready (%u KB)", total / 1024);
}

/* Stop recording this frame: it gets no in-between pictures. */
static void ip_overflow(void) {
    ip.on = 0;
    ip.prevOk = 0;
}

static void ip_begin_frame(void) {
    IpFrame *c;
    ip.on = n64rt_opt_interp && ip.ready > 0;
    if (!ip.on) {
        ip.prevOk = 0;
        return;
    }
    c = &ip.fr[ip.cur];
    c->nPos = c->nLoads = 0;
    memset(c->headA, 0xFF, IP_HASH * sizeof(int));
    memset(c->headB, 0xFF, IP_HASH * sizeof(int));
    memset(c->headC, 0xFF, IP_HASH * sizeof(int));
    ip.nRecs = ip.nRv = 0;
    /* The GPU's viewport carries over from the last frame. */
    ip.recs[0].kind = IP_VIEWPORT;
    memcpy(ip.recs[0].a, ip.vp, sizeof(ip.vp));
    ip.nRecs = 1;
}

/* which: 0 by command address, 1 by data address, 2 by data contents */
static int ip_find(const IpFrame *p, unsigned int key, int which, const IpLoad *l) {
    const int *heads = which == 0 ? p->headA : which == 1 ? p->headB : p->headC;
    int j = heads[ip_hash(key)];
    int best = -1, tries = 0, maxTries = which == 2 ? IP_SEARCH_DATA : IP_SEARCH;
    float bestD = IP_NEAR;
    while (j >= 0 && tries < maxTries) {
        const IpLoad *m = &p->loads[j];
        unsigned int mk = which == 0 ? m->keyA : which == 1 ? m->keyB : m->keyC;
        if (mk == key && m->n == l->n && !m->taken) {
            float d = IP_ABS(m->cx - l->cx) + IP_ABS(m->cy - l->cy) +
                      2.0f * IP_ABS(m->cw - l->cw) / (IP_ABS(m->cw) + IP_ABS(l->cw) + 1.0f);
            tries++;
            if (d < bestD) {
                bestD = d;
                best = j;
            }
        }
        j = which == 0 ? m->nextA : which == 1 ? m->nextB : m->nextC;
    }
    return best;
}

/* After a G_VTX: remember where its vertices are, and find them last frame. */
static unsigned int hash_bytes(unsigned int h, const unsigned char *p, unsigned int n);
static void ip_load(unsigned int cmdAddr, const Vtx *data, int v0, int n) {
    unsigned int dataAddr = (unsigned int)data, dataHash = hash_bytes(2166136261u, (const unsigned char *)data, n * sizeof(Vtx));
    IpFrame *c = &ip.fr[ip.cur], *p = &ip.fr[ip.cur ^ 1];
    IpLoad *l;
    float sx = 0.0f, sy = 0.0f, sw = 0.0f, aw = 0.0f;
    int i, h, best = -1;

    if (n <= 0) return;
    if (c->nLoads >= IP_LOADS || c->nPos + n > IP_POS) {
        ip_overflow();
        return;
    }
    l = &c->loads[c->nLoads];
    l->keyA = cmdAddr;
    l->keyB = dataAddr;
    l->keyC = dataHash;
    l->pos = c->nPos;
    l->n = n;
    l->taken = 0;
    for (i = 0; i < n; i++) {
        const LoadedVtx *v = &g.verts[v0 + i];
        float *o = c->pos[c->nPos + i];
        o[0] = v->x;
        o[1] = v->y;
        o[2] = v->z;
        o[3] = v->w;
        sx += v->x;
        sy += v->y;
        sw += v->w;
        aw += IP_ABS(v->w);
    }
    if (aw <= 0.0f) aw = 1.0f;
    l->cx = sx / aw;
    l->cy = sy / aw;
    l->cw = sw / n;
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
    if (best >= 0) {
        IpLoad *m = &p->loads[best];
        m->taken = 1;
        ip.matched++;
        for (i = 0; i < n; i++) g.verts[v0 + i].prev = p->pos[m->pos + i];
    }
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

static void out_draw(const PlatDrawState *st, const PlatVtx *v, const float *const *prev, int n) {
    PlatDrawState again;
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
    plat_gfx_draw(st, v, n);
    if (st->z_write && n > 0) depthWritten = 1;
#ifdef N64RT_KEEP_EMPTY
    if (n > 0) frameDrew = 1;
#endif
    if (ip.on && n > 0) {
        IpRec *r;
        int i;
        if (ip.nRv + n > IP_RVTX) {
            ip_overflow();
            return;
        }
        r = ip_rec(IP_DRAW);
        if (r == NULL) return;
        r->first = ip.nRv;
        r->n = n;
        r->st = *st;
        memcpy(&ip.rv[ip.nRv], v, n * sizeof(PlatVtx));
        for (i = 0; i < n; i++) ip.rp[ip.nRv + i] = prev ? prev[i] : NULL;
        ip.nRv += n;
    }
}

/* Draw the recorded frame k/of of the way from the previous one to it. */
static void ip_draw_mid(int k, int of) {
    static PlatVtx tmp[BATCH_VERTS];
    float f = (float)k / (float)of;
    int i, j;
    for (i = 0; i < ip.nRecs; i++) {
        const IpRec *r = &ip.recs[i];
        switch (r->kind) {
            case IP_VIEWPORT:
                plat_gfx_viewport(r->a[0], r->a[1], r->a[2], r->a[3]);
                break;
            case IP_SCISSOR:
                plat_gfx_scissor((int)r->a[0], (int)r->a[1], (int)r->a[2], (int)r->a[3]);
                break;
            default: {
                int n = r->n > BATCH_VERTS ? BATCH_VERTS : r->n;
                for (j = 0; j < n; j++) {
                    const float *p = ip.rp[r->first + j];
                    tmp[j] = ip.rv[r->first + j];
                    if (p) {
                        tmp[j].x = p[0] + (tmp[j].x - p[0]) * f;
                        tmp[j].y = p[1] + (tmp[j].y - p[1]) * f;
                        tmp[j].z = p[2] + (tmp[j].z - p[2]) * f;
                        tmp[j].w = p[3] + (tmp[j].w - p[3]) * f;
                    }
                }
                plat_gfx_draw(&r->st, tmp, n);
                break;
            }
        }
    }
    /* Leave the GPU's viewport as the game's frame left it. */
    plat_gfx_viewport(ip.vp[0], ip.vp[1], ip.vp[2], ip.vp[3]);
    ip.pictures++;
}


static void flush_batch(void) {
    if (g.batchCount > 0) {
        out_draw(&g.draw, g.batch, g.batchPrev, g.batchCount);
        g.batchCount = 0;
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
    float tmp[4][4];
    int i, j;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            tmp[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
    memcpy(out, tmp, sizeof(tmp));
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
#define TEX_CACHE_SIZE 1024 /* power of two */
#define TEX_KEEP_FRAMES 120

typedef struct {
    unsigned int hash;
    unsigned int id; /* 0 = empty */
    unsigned int lastFrame;
} TexEntry;

static TexEntry texCache[TEX_CACHE_SIZE];
static unsigned char texRgba[MAX_TEXELS * 4];

static unsigned int hash_bytes(unsigned int h, const unsigned char *p, unsigned int n) {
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
        if (ca == 2 || cb == 2 || cc == 2 || cc == 9 || cd == 2 || aa == 2 || ab == 2 || ac == 2 || ad == 2) return 1;
        /* The second cycle of two-cycle mode reads the next tile as TEXEL0
           (see setup_tev in gfx_gx.c). */
        if (twoCycle && cyc == 1 &&
            (ca == 1 || cb == 1 || cc == 1 || cc == 8 || cd == 1 || aa == 1 || ab == 1 || ac == 1 || ad == 1))
            return 1;
    }
    return 0;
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
#ifdef N64RT_TLUT_ANY_FORMAT
    /* The other way round: with TLUT mode on, the RDP looks every 4- and
       8-bit texel up in the palette, whatever the tile's format (Elmo's
       Letter Adventure's menu labels are I4 tiles drawn so; read as
       intensities they came out grey). Opt-in until every game has been
       checked with it (PORTING.md). */
    else if (tile->fmt != G_IM_FMT_CI && tile->fmt != G_IM_FMT_YUV &&
             (tile->siz == G_IM_SIZ_4b || tile->siz == G_IM_SIZ_8b) &&
             ((g.otherModeH >> G_MDSFT_TEXTLUT) & 3) != 0) {
        asIntensity = *tile;
        asIntensity.fmt = G_IM_FMT_CI;
        tile = &asIntensity;
    }
#endif
    TmemLoad found;
    const TmemLoad *load = find_load(tile, &found);
    int w = tile_extent(tile->lrs, tile->uls, tile->masks, tile->cms);
    int h = tile_extent(tile->lrt, tile->ult, tile->maskt, tile->cmt);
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
        if (memo[m].frame == g.frame + 1 && memo[m].addr == load->addr && memo[m].pal == pal &&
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
            memo[m].frame = g.frame + 1; /* + 1: never matches the zeroed table */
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
    }
}

static void update_draw_state(void) {
    PlatDrawState *d = &g.draw;
    unsigned int oml = g.otherModeL;
    unsigned int cycle = g.otherModeH & (3 << G_MDSFT_CYCLETYPE);
    int zb = (g.geometryMode & G_ZBUFFER) != 0;
    /* Blender inputs of the cycle that blends with the framebuffer: the only
       cycle in one-cycle mode, the second in two-cycle mode (where the first
       typically mixes in fog). */
    int bshift = (cycle == G_CYC_2CYCLE) ? 0 : 2;
    unsigned int combineHi, combineLo; /* g's, or as mip_combiner rewrote them */
    unsigned int bp = (oml >> (28 + bshift)) & 3, ba = (oml >> (24 + bshift)) & 3, bm = (oml >> (20 + bshift)) & 3,
                 bb = (oml >> (16 + bshift)) & 3;

    d->tex_id = 0;
    d->tex1_id = 0;
    d->tex_screen = 0;
    if (g.texOn) {
        const Tile *tile = &g.tiles[g.texTile];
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
    if (d->tex_id != 0 && !d->tex_screen && !g.inTexRect && g.texLevel > 0 && (g.otherModeH & G_TL_LOD) &&
        (g.otherModeH & (3 << 17)) == 0 /* G_MDSFT_TEXTDETAIL */ && g.texShiftS == 0 && g.texShiftT == 0) {
        unsigned int hi = combineHi, lo = combineLo;
        int how = mip_combiner(&hi, &lo, cycle == G_CYC_2CYCLE);
        if (how != 0) {
            unsigned int ids[8];
            int n = 1, w0 = (int)g.texW, h0 = (int)g.texH;
            ids[0] = d->tex_id;
            while (n <= g.texLevel && n < 8) {
                const Tile *t = &g.tiles[(g.texTile + n) & 7];
                int wl = 0, hl = 0, ew = w0 >> n, eh = h0 >> n;
                unsigned int id;
                if (t->shifts != n || t->shiftt != n || (ew < 1 && eh < 1)) break;
                id = lookup_texture(t, &wl, &hl);
                if (id == 0 || wl != (ew < 1 ? 1 : ew) || hl != (eh < 1 ? 1 : eh)) break;
                ids[n++] = id;
            }
            if (n > 1) {
                unsigned int mip = plat_gfx_tex_mip(ids, n);
                if (mip != 0) {
                    d->tex_id = mip;
                    d->tex_mip = how == 2 ? n - 1 : -(n - 1);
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
    if (d->tex_id != 0 && combiner_uses_texel1(combineHi, combineLo, cycle == G_CYC_2CYCLE)) {
        /* TEXEL1 is the next tile (Dr. Mario 64's panels: colour from one
           texture, transparency from another). Both tiles share the
           primitive's S,T; each applies its own shift and origin. */
        const Tile *tile1 = &g.tiles[(g.texTile + 1) & 7];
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

    d->z_test = zb && (oml & Z_CMP);
    d->z_write = zb && (oml & Z_UPD);
    d->z_decal = (oml & ZMODE_DEC) == ZMODE_DEC;
    d->zmark = PLAT_ZMARK_NONE;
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
        /* Texture-edge modes: coverage comes from alpha. */
        d->alpha_test = 1;
        d->alpha_ref = d->blend ? 8 : 128;
    } else if (d->blend) {
        d->alpha_test = 1;
        d->alpha_ref = 1;
    }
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
}

/* ------------------------------------------------------------------ */
/* Geometry                                                             */
/* ------------------------------------------------------------------ */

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

static void load_vertices(const Vtx *src, int n, int v0, unsigned int cmdAddr) {
    int i;
    float (*m)[4];
#ifdef N64RT_BIG_TRI_LOG
    bigTriVtxCmd = cmdAddr;
#endif

    update_mvp();
    m = g.mvp;
    if ((g.geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) && g.lightsDirty) update_lights();

    for (i = 0; i < n && v0 + i < MAX_VERTS; i++) {
        const Vtx_t *v = &src[i].v;
        LoadedVtx *o = &g.verts[v0 + i];
        float x = v->ob[0], y = v->ob[1], z = v->ob[2];

        o->x = x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0];
        o->y = x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1];
        o->z = x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2];
        o->w = x * m[0][3] + y * m[1][3] + z * m[2][3] + m[3][3];

        o->prev = NULL;
        o->s = v->tc[0] * g.texScaleS;
        o->t = v->tc[1] * g.texScaleT;
        if ((g.geometryMode & (G_LIGHTING | G_TEXTURE_GEN)) == (G_LIGHTING | G_TEXTURE_GEN)) {
            /* Environment mapping: the texture coordinates come from the
               normal's direction against the look-at vectors, as the
               microcode computes them (and GLideN64): (dot + 1) * 512, or
               acos(dot) * 1024 / pi for G_TEXTURE_GEN_LINEAR, then scaled
               by gSPTexture like given coordinates. (Perfect Dark's guns.) */
            const Vtx_tn *vn = &src[i].n;
            float nx = vn->n[0], ny = vn->n[1], nz = vn->n[2];
            float len = sqrtf(nx * nx + ny * ny + nz * nz), dx, dy;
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
    if (ip.on) ip_load(cmdAddr, src, v0, i);
#ifdef N64RT_DL_TRACE
    if (traceThis && n > 0)
        plat_log("VTX @%08x n %d first ob %d %d %d clip %.1f %.1f %.1f %.1f", cmdAddr, n, src[0].v.ob[0], src[0].v.ob[1],
                 src[0].v.ob[2], g.verts[v0].x, g.verts[v0].y, g.verts[v0].z, g.verts[v0].w);
#endif
}

static void emit_vertex(const LoadedVtx *v) {
    PlatVtx *o = &g.batch[g.batchCount];
    g.batchPrev[g.batchCount++] = v->prev;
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
    o->r = v->r;
    o->g = v->g;
    o->b = v->b;
    o->a = v->a;
    if (g.draw.tex_id != 0) {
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
        o->s = (s - g.texOffS) / g.texW;
        o->t = (t - g.texOffT) / g.texH;
    } else {
        o->s = 0.0f;
        o->t = 0.0f;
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
#define GUARD 2.0f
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

static int beyond_guard(const LoadedVtx *v) {
    float k = GUARD * v->w;
    return v->x < -k || v->x > k || v->y < -k || v->y > k;
}

static void clip_and_emit(const LoadedVtx *a, const LoadedVtx *b, const LoadedVtx *c, int near, int far) {
    LoadedVtx buf[2][10];
    int n = 3, i, plane, cur = 0;
    buf[0][0] = *a;
    buf[0][1] = *b;
    buf[0][2] = *c;
    for (plane = near == 2 ? -1 : near ? 0 : 1; plane < (far ? 6 : 5); plane++) {
        const LoadedVtx *in = buf[cur];
        LoadedVtx *out = buf[cur ^ 1];
        int m = 0, outside = 0;
        float d[10];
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

static int past_near(const LoadedVtx *v) {
    float d = v->z + v->w, aw = v->w < 0.0f ? -v->w : v->w;
    return d < -0.001f * aw || v->w <= 0.0f;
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

static void draw_triangle(int i0, int i1, int i2) {
    const LoadedVtx *a, *b, *c;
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
    if (!(__builtin_isfinite(a->x) && __builtin_isfinite(a->y) && __builtin_isfinite(a->z) &&
          __builtin_isfinite(a->w) && __builtin_isfinite(b->x) && __builtin_isfinite(b->y) &&
          __builtin_isfinite(b->z) && __builtin_isfinite(b->w) && __builtin_isfinite(c->x) &&
          __builtin_isfinite(c->y) && __builtin_isfinite(c->z) && __builtin_isfinite(c->w))) {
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
    if ((a->x < -a->w && b->x < -b->w && c->x < -c->w) || (a->x > a->w && b->x > b->w && c->x > c->w) ||
        (a->y < -a->w && b->y < -b->w && c->y < -c->w) || (a->y > a->w && b->y > b->w && c->y > c->w) ||
        (a->z > a->w && b->z > b->w && c->z > c->w)) {
        stats.clipped++;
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
                if (cross <= 0.0f) { stats.culled++; return; }
                break;
            case G_CULL_BACK:
                if (cross >= 0.0f) { stats.culled++; return; }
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
    if (a->z < -a->w || b->z < -b->w || c->z < -c->w) stats.pastNear++;
    if (a->z > a->w || b->z > b->w || c->z > c->w) stats.pastFar++;
    /* Fast3D cuts triangles at the far plane: Pilotwings 64's sea ends
       there, and from high up all of it in view lies past it (the sky shows
       instead). F3DEX2 does not: depth saturates there (Snowboard Kids 2,
       Harvest Moon 64), so the GX side keeps room past it. */
    far = g.fast3d && !g.draw.ortho && (a->z > a->w || b->z > b->w || c->z > c->w);
    if (g.texOn && g.draw.tex_id == 0) stats.texMissing++;
    /* Triangles into a small image in other memory (a texture the game
       renders, 32 x 32 say) would land on the screen's
       corner: the GPU draws into the one picture. Left out. */
    if (g.cimgWidth <= 64 && shownFb[1] != 0 && !is_shown_fb(g.cimgAddr)) return;
    /* Not for flat (orthographic) draws, nor what is only a rounding error
       past the plane: Perfect Dark draws its menu pieces on the near plane,
       and cut there they vanished (the menu background's blur). */
/* N64RT_NO_NEAR_CLIP (debug): leave the cutting to the GPU, to compare. */
#ifndef N64RT_NO_NEAR_CLIP
    if (!g.draw.ortho && (past_near(a) || past_near(b) || past_near(c))) {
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
    if (!g.draw.ortho && (far || beyond_guard(a) || beyond_guard(b) || beyond_guard(c))) {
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
    out_draw(&st, q, NULL, 6);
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
        g.draw.z_test = g.draw.z_write = g.draw.z_decal = 0;
        g.draw.fog = 0;
    }
    g.draw.zmark = PLAT_ZMARK_NONE;
    g.draw.ortho = 1;

    out_viewport(0, 0, SCREEN_W, SCREEN_H);
    out_draw(&g.draw, q, NULL, 6);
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
    static PlatVtx q[3 * 3 * N * N];
    int type = (w[0] >> 24) & 0x3F, shade = type & 4, tex = type & 2, i, j, f, n = 0;
    int tile = (w[0] >> 16) & 7;
    float yl = (float)(((int)(w[0] << 18)) >> 18) * 0.25f;
    float ym = (float)(((int)((w[1] >> 16) << 18)) >> 18) * 0.25f;
    float yh = (float)(((int)(w[1] << 18)) >> 18) * 0.25f;
    float xl = (int)w[2] * (1.0f / 65536.0f), dxldy = (int)w[3] * (1.0f / 65536.0f);
    float xh = (int)w[4] * (1.0f / 65536.0f), dxhdy = (int)w[5] * (1.0f / 65536.0f);
    float xm = (int)w[6] * (1.0f / 65536.0f), dxmdy = (int)w[7] * (1.0f / 65536.0f);
    const unsigned int *sh = w + 8, *tx = w + 8 + (shade ? 16 : 0);
    float px[5], py[5], c[8], dcdx[8], dcde[8];
    PlatDrawState saved;
    int savedTexOn = g.texOn, savedTile = g.texTile, fill;
    unsigned char rgba[4] = { 0, 0, 0, 0 };

    if (yl <= yh) return;
    /* The outline: the major edge H from the top to the bottom, the other
       side M then L. */
    px[0] = xh;                       py[0] = yh;
    px[1] = xm;                       py[1] = yh;
    px[2] = xl;                       py[2] = ym;
    px[3] = xl + dxldy * (yl - ym);   py[3] = yl;
    px[4] = xh + dxhdy * (yl - yh);   py[4] = yl;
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

    /* Three triangles of the outline (some may be empty), each a grid. */
    for (f = 0; f < 3; f++) {
        float ax = px[0], ay = py[0], bx = px[f + 1], by = py[f + 1], cx = px[f + 2], cy = py[f + 2];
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
                        float a[8], dx = x - (xh + dxhdy * (y - yh)), dy = y - yh;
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
    out_draw(&g.draw, q, NULL, n);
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
    g.draw.z_test = g.draw.z_write = g.draw.z_decal = 0;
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
    out_draw(&g.draw, q, NULL, 6);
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
            break;
        default: /* screen-space position edits are not used by this game */
            break;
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
    if (n > 0) load_vertices(tmp, n, v0, cmdAddr);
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
    load_vertices(tmp, n, v0, cmdAddr);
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
            g.verts[i].prev = NULL;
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
            else return -1; /* texture attributes, forced matrix */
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
    }
    g.geometryMode &= ~G_CULL_BOTH; /* a line has no back */
    drawingLine = 1;
    draw_triangle(T, T + 1, T + 2);
    draw_triangle(T + 1, T + 3, T + 2);
    drawingLine = 0;
    g.geometryMode = mode;
}
#endif

void n64rt_gfx_run(Gfx *list) {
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
        initialised = 1;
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
            case G_SPNOOP:
            case G_RDPLOADSYNC:
            case G_RDPPIPESYNC:
            case G_RDPTILESYNC:
            case G_RDPFULLSYNC:
            case G_SETKEYR:
            case G_SETKEYGB:
            case G_SETCONVERT:
            case G_SETPRIMDEPTH:
            case G_RDPHALF_1:
                g.rdpHalf1 = w1;
                break;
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
                if (v0 >= 0) load_vertices((const Vtx *)seg_addr(w1), n, v0, (unsigned int)(cmd - 1));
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
                    if (sp < DL_STACK) stack[sp++] = cmd;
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
                            pendingFb = g.cimgSiz == G_IM_SIZ_16b ? g.cimgAddr : 0;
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

void n64rt_gfx_swap(int wait) {
    flush_batch();
    pictureBegun = screenLoads = 0;
    screenCopyOld = 1;
#ifdef N64RT_KEEP_EMPTY
    if (!frameDrew && plat_gfx_keep_frame()) return;
    frameDrew = 0;
#endif
    if (n64rt_opt_interp && ip.ready == 0) ip_setup();
    if (ip.ready > 0 && (n64rt_opt_interp || ip.on)) {
        /* How many retraces the game takes per frame, over the last four:
           one in-between picture at 30 frames a second, two at 20, none at
           60 or when the game is slower than 20. */
        unsigned int now = plat_gfx_retrace_count(), sum, i, mids = 0;
        ip.periods[ip.periodIdx++ & 3] = now - ip.lastSwap;
        ip.lastSwap = now;
        for (sum = 0, i = 0; i < 4; i++) sum += ip.periods[i];
        sum = (sum + 2) / 4;
        if (ip.on && ip.prevOk && n64rt_opt_interp && (sum == 2 || sum == 3)) mids = sum - 1;
        plat_gfx_end_frame_interp(wait, mids, ip_draw_mid);
        ip.prevOk = ip.on;
        ip.cur ^= 1;
    } else {
        plat_gfx_end_frame(wait);
    }
    depthWritten = 0;
    g.frame++;
    if ((g.frame % 300) == 150) {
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
        if (ip.on || ip.pictures) {
            plat_log("n64rt gfx: in-between: %u of %u loads matched, %u pictures (last 300 frames)", ip.matched,
                     ip.loads, ip.pictures);
            ip.matched = ip.loads = ip.pictures = 0;
        }
    }
    memset(&stats, 0, sizeof(stats));
    if ((g.frame % 60) == 0) evict_textures();
    /* Everything is re-derived at the first draw of the next frame. */
    g.stateDirty = 1;
    ip_begin_frame();
}

