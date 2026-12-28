/* See gpu_test.h. The display list's words are what the car's devg-carmine.so (B1107-501-1121A) writes in
 * carmine_ctx_scaled_blit (0xc920, 0xbe40); their names are the MB86297A manual's (6.5). */
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __QNXNTO__
#include <sys/mman.h>
#endif
#include "cp_log.h"
#include "gpu_test.h"
#include "rgb_mailbox.h"

#define TAG "gputest"

#define PIC_W 960
#define PIC_H 360
#define TEX_W 1024                      /* 16-bit texels in a row of the source: 2048 bytes */
#define TEX_H 512
#define OUT_W 640                       /* 32-bit pixels: two Y, one Cb, one Cr */
#define OUT_H 480
#define GF_ARGB8888 0x1420u
#define DISP_ARGB8888 0x20000005u       /* the driver's name for it, in its surface at +4 */
#define SURF_2D_TARGET 0x20u            /* at +28: the driver's own drawing, not libffb's */

/* RegTexture Base's last word: FMT << 16 | BPP */
#define TEX_RGBA8 0x00050002u
#define TEX_LA16 0x00020005u
/* BLDTU01: the colour is the texture's colour, or its alpha in R, G and B */
#define OP_COLOUR 0x00202020u
#define OP_ALPHA 0x00202022u
/* COLMASK: written components; the rest as the driver has it. Pixel in memory (R in bits 31-24): Cb A, Y0 B, Cr G, Y1 R */
#define MASK_ALL 0x0000ff0fu
#define MASK_CHROMA 0x0000ff05u
#define MASK_Y0 0x0000ff02u
#define MASK_Y1 0x0000ff08u

typedef struct {
    int (*create)(gf_handle *surf, gf_handle dev, int w, int h, unsigned format, const void *palette, unsigned flags);
    gf_surface_get_info_fn info;
    gf_surface_free_fn free;
    gf_dev_select_zone_fn zone;
    int (*ctx_create)(gf_handle *ctx);
    void (*ctx_free)(gf_handle ctx);
    int (*ctx_surface)(gf_handle ctx, gf_handle surf);
    void (*ctx_fgcolor)(gf_handle ctx, unsigned colour);
    int (*begin)(gf_handle ctx);
    void (*end)(gf_handle ctx);
    int (*rect)(gf_handle ctx, int x1, int y1, int x2, int y2);
    int (*scaled)(gf_handle ctx, gf_handle src, gf_handle dst, int sx1, int sy1, int sx2, int sy2, int dx1, int dy1,
                  int dx2, int dy2);
    int (*finish)(gf_handle ctx);
} gpt_api;
static gpt_api G;

/* The driver's display list, between gf_draw_begin and gf_draw_end (which hold the lock all processes draw under). */
typedef struct {
    volatile uint32_t *base;
    volatile int *left, *used;
    uint32_t mdr0, colmask, blend, own, fb, fb_w;
} gpt_list;

typedef struct {
    uint32_t mask, op, fmt, tex_w;
    int32_t s0, s1, t0, t1;             /* 1.0 is 65536: the whole texture */
} gpt_quad;

#ifdef __QNXNTO__
/* gf_context -> +8 the driver's context: +52 / +56 the target's address and width, +64 MDR0, +72 blending, +76 COLMASK,
 * +104 the list, +112 a list of its own, +140 / +144 where the words left and used are counted. */
static int list_get(gf_handle ctx, gpt_list *l)
{
    const volatile uint32_t *c = ctx, *p = (const volatile uint32_t *)c[2];
    if (!p || !p[104 / 4] || !p[140 / 4] || !p[144 / 4])
        return -1;
    l->fb = p[52 / 4];
    l->fb_w = p[56 / 4];
    l->mdr0 = p[64 / 4];
    l->blend = p[72 / 4];
    l->colmask = p[76 / 4];
    l->base = (volatile uint32_t *)p[104 / 4];
    l->own = p[112 / 4];
    l->left = (volatile int *)p[140 / 4];
    l->used = (volatile int *)p[144 / 4];
    return 0;
}
static uint32_t surf_word(gf_handle s, unsigned off) { return ((const volatile uint32_t *)s)[off / 4]; }
static void *vram_map(uint64_t paddr, size_t n)
{
    void *p = mmap_device_memory(NULL, n, PROT_READ | PROT_WRITE | PROT_NOCACHE, 0, paddr);
    return p == MAP_FAILED ? NULL : p;
}
static void vram_unmap(void *p, size_t n) { munmap_device_memory(p, n); }
#else                                   /* the host test */
int gpt_host_list(gf_handle ctx, gpt_list *l);
uint32_t gpt_host_surf_word(gf_handle s, unsigned off);
void *gpt_host_map(uint64_t paddr, size_t n);
#define list_get gpt_host_list
#define surf_word gpt_host_surf_word
#define vram_map gpt_host_map
#define vram_unmap(p, n) ((void)(p), (void)(n))
#endif

static double ms_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

static int load(void)
{
    void *gf = dlopen("libgf.so.1", RTLD_NOW);
    int missing = 0;
    if (!gf) {
        LOGE(TAG, "libgf.so.1 not opened");
        return -1;
    }
#define SYM(f, n) do { *(void **)&G.f = dlsym(gf, n); if (!G.f) { LOGE(TAG, "%s not found", n); missing++; } } while (0)
    SYM(create, "gf_surface_create");
    SYM(info, "gf_surface_get_info");
    SYM(free, "gf_surface_free");
    SYM(zone, "gf_dev_select_zone");
    SYM(ctx_create, "gf_context_create");
    SYM(ctx_free, "gf_context_free");
    SYM(ctx_surface, "gf_context_set_surface");
    SYM(ctx_fgcolor, "gf_context_set_fgcolor");
    SYM(begin, "gf_draw_begin");
    SYM(end, "gf_draw_end");
    SYM(rect, "gf_draw_rect");
    SYM(scaled, "gf_draw_blitscaled");
    SYM(finish, "gf_draw_finish");
#undef SYM
    return missing ? -1 : 0;
}

/* ---------------- the commands ---------------- */
static uint32_t *vertex(uint32_t *o, int x, int y, int32_t s, int32_t t)
{
    *o++ = 0x30000000u;                 /* G_Vertex */
    *o++ = (uint32_t)x << 16;
    *o++ = (uint32_t)y << 16;
    *o++ = (uint32_t)s;
    *o++ = (uint32_t)t;
    return o;
}

/* One textured rectangle over w x h pixels at 0,0. The driver's own 55 words, but for filter, fmt and tex_w. */
static uint32_t *quad(uint32_t *o, uint32_t tex, uint32_t filter, uint32_t fmt, uint32_t tex_w, int32_t s0, int32_t t0,
                      int32_t s1, int32_t t1, int w, int h, uint32_t mdr0)
{
    *o++ = 0x19010000u;                 /* RegTexture State, texture 0 */
    *o++ = filter;
    *o++ = 0;
    *o++ = 0xf101010au;                 /* MDR2: texture unit 0 */
    *o++ = 0x20000000u;
    *o++ = 0xf1010108u;                 /* MDR0: 32 bits per pixel, clip, RGBA */
    *o++ = 0x81010300u;
    *o++ = 0x19000000u;                 /* RegTexture Base */
    *o++ = tex;
    *o++ = (uint32_t)TEX_H << 16 | tex_w;
    *o++ = fmt;
    *o++ = 0xc1900000u;                 /* SetGModeRegister */
    *o++ = 0x10;
    *o++ = 0x1a000000u;                 /* BindTexture */
    *o++ = 0x68000010u;                 /* G_VertexSetting: S and T */
    *o++ = 0x1a000000u;
    *o++ = 0x21130000u;                 /* G_Begin: triangles */
    o = vertex(o, 0, 0, s0, t0);
    o = vertex(o, w, 0, s1, t0);
    o = vertex(o, w, h, s1, t1);
    o = vertex(o, 0, 0, s0, t0);
    o = vertex(o, 0, h, s0, t1);
    o = vertex(o, w, h, s1, t1);
    *o++ = 0x23000000u;                 /* G_End */
    *o++ = 0x68000000u;
    *o++ = 0x1a000000u;
    *o++ = 0xc1900000u;
    *o++ = 0;
    *o++ = 0x1a000000u;
    *o++ = 0xf1010108u;
    *o++ = mdr0;
    return o;
}

#define TX(v) ((int32_t)((v) * 65536.0 / TEX_W))        /* 16-bit texels to S */
#define TC(v) ((int32_t)((v) * 65536.0 / (TEX_W / 2)))  /* 32-bit texels to S */
#define TY(v) ((int32_t)((v) * 65536.0 / TEX_H))

/* The three rectangles. Output pixel k holds Y 2k and 2k + 1 and the chroma at Y 2k. Y x of the output is at
 * (x + 0.5) * 0.75 of the source; the chroma of source pair j is at its Y 2j. */
#define WORDS_MAX (3 * 63 + 5)
static int passes(uint32_t *w, uint32_t tex, uint32_t luma_op, const gpt_list *l)
{
    const gpt_quad q[3] = {
        {MASK_CHROMA, OP_COLOUR, TEX_RGBA8, TEX_W / 2, TC(0.0625), TC(480.0625), 0, TY(PIC_H)},
        {MASK_Y0, luma_op, TEX_LA16, TEX_W, TX(-0.375), TX(959.625), 0, TY(PIC_H)},
        {MASK_Y1, luma_op, TEX_LA16, TEX_W, TX(0.375), TX(960.375), 0, TY(PIC_H)},
    };
    uint32_t *o = w;
    int i;
    for (i = 0; i < 3; i++) {
        *o++ = 0xf101011fu;             /* COLMASK */
        *o++ = q[i].mask;
        *o++ = 0xf10200a8u;             /* BLDTU00, BLDTU01: the texture, nothing else */
        *o++ = 0x00004400u;
        *o++ = q[i].op;
        *o++ = 0x64002800u;             /* G_PolygonSetting, as the driver sets it once */
        *o++ = 0x1a000000u;
        o = quad(o, tex, 0x110u /* linear, larger and smaller */, q[i].fmt, q[i].tex_w, q[i].s0, q[i].t0, q[i].s1,
                 q[i].t1, OUT_W, OUT_H, l->mdr0);
    }
    *o++ = 0xf101011fu;
    *o++ = (l->colmask & 0xfu) ? l->colmask : MASK_ALL;
    *o++ = 0xf10200a8u;
    *o++ = 0x00004400u;
    *o++ = OP_COLOUR;
    return (int)(o - w);
}

/* ---------------- the test picture ---------------- */
/* BT.601 limited: Y, Cb, Cr */
static const unsigned char k_bar[8][3] = {{235, 128, 128}, {210, 16, 146}, {170, 166, 16}, {145, 54, 34},
                                          {106, 202, 222}, {81, 90, 240}, {41, 240, 110}, {16, 128, 128}};

static void pixel(int x, int y, int alt, unsigned char *p)
{
    int dx = x - 480, dy = y - 200, r2 = dx * dx + dy * dy;
    p[1] = p[2] = 128;
    p[0] = 40;
    if (x < 4 || y < 4 || x >= PIC_W - 4 || y >= PIC_H - 4)
        p[0] = 235;                     /* the frame: all four edges are on the screen */
    else if (y < 110)
        memcpy(p, k_bar[(x * 8) / PIC_W], 3);
    else if (y >= 300)
        p[0] = (unsigned char)(16 + x * 219 / PIC_W);
    else if (r2 < 85 * 85 && r2 >= 78 * 78)
        p[0] = 235;                     /* round if the shape is kept */
    else if (x >= 60 && x < 180 && y >= 140 && y < 260)
        p[0] = (x / 2 & 1) ? 235 : 16;  /* upright lines, 2 wide */
    else if (x >= 200 && x < 320 && y >= 140 && y < 260)
        p[0] = (y / 2 & 1) ? 235 : 16;
    else if (x >= 640 && x < 760 && y >= 140 && y < 260)
        p[0] = ((x / 8 + y / 8) & 1) ? 235 : 16;
    else if (x >= 780 && x < 900 && y >= 140 && y < 260) {
        p[0] = alt ? 210 : 81;          /* red; the first picture has it blue-green */
        p[1] = alt ? 160 : 90;
        p[2] = alt ? 40 : 240;
    }
}

/* Two pixels, order 0: Cb Y0 Cr Y1 in memory. The row and columns past the picture repeat its last, as the filter
 * reaches half a pixel further. */
static uint32_t pair(int x, int y, int alt)
{
    unsigned char a[3], b[3];
    int xa = x < PIC_W ? x : PIC_W - 1, xb = x + 1 < PIC_W ? x + 1 : PIC_W - 1, yy = y < PIC_H ? y : PIC_H - 1;
    pixel(xa, yy, alt, a);
    pixel(xb, yy, alt, b);
    return (uint32_t)a[1] | (uint32_t)a[0] << 8 | (uint32_t)a[2] << 16 | (uint32_t)b[0] << 24;
}

static void draw(volatile uint32_t *v, int alt, int x0, int y0, int x1, int y1)
{
    int x, y;
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x += 2)
            v[y * (TEX_W / 2) + x / 2] = pair(x, y, alt);
}

/* component (0 Cb, 1 Y, 2 Cr) of the source at sample i of row y */
static double sample(int comp, int i, int y)
{
    uint32_t p;
    if (i < 0)
        i = 0;
    if (y < 0)
        y = 0;
    p = pair(comp == 1 ? i & ~1 : i * 2, y, 0);
    return (double)(comp == 0 ? p & 255u : comp == 2 ? p >> 16 & 255u : (i & 1) ? p >> 24 : p >> 8 & 255u);
}

static double linear(int comp, double x, double y)
{
    int xi = (int)floor(x), yi = (int)floor(y);
    double fx = x - xi, fy = y - yi;
    return (sample(comp, xi, yi) * (1 - fx) + sample(comp, xi + 1, yi) * fx) * (1 - fy) +
           (sample(comp, xi, yi + 1) * (1 - fx) + sample(comp, xi + 1, yi + 1) * fx) * fy;
}

typedef struct { double y, c, block; int n, nb; } gpt_err;

/* The mean difference between the enlarged picture and the arithmetic, over some 900 pixels: Y, chroma, and the block
 * drawn anew between the two pictures (large: the texture came from a stale cache). */
static void compare(const volatile uint32_t *v, gpt_err *e, int log)
{
    int k, y, shown = 0;
    memset(e, 0, sizeof *e);
    for (y = 3; y < OUT_H; y += 16)
        for (k = 2; k < OUT_W; k += 21) {
            uint32_t p = v[y * OUT_W + k];
            double sy = (y + 0.5) * 0.75 - 0.5, x0 = (2 * k + 0.5) * 0.75 - 0.5, xc = 0.75 * k - 0.0625;
            double y0 = linear(1, x0, sy), y1 = linear(1, x0 + 0.75, sy), cb = linear(0, xc, sy), cr = linear(2, xc, sy);
            double ey = (fabs((p >> 8 & 255u) - y0) + fabs((p >> 24) - y1)) / 2;
            double ec = (fabs((p & 255u) - cb) + fabs((p >> 16 & 255u) - cr)) / 2;
            if (x0 >= 784 && x0 < 894 && sy >= 144 && sy < 256) {
                e->block += ey + ec;
                e->nb++;
                continue;
            }
            e->y += ey;
            e->c += ec;
            e->n++;
            if (log && ey + ec > 24 && shown++ < 6)
                LOGI(TAG, "  pixel %d,%d is 0x%08x, expected Cb %.0f Y %.0f Cr %.0f Y %.0f", k, y, (unsigned)p, cb, y0, cr,
                     y1);
        }
    e->y /= e->n;
    e->c /= e->n;
    if (e->nb)
        e->block /= 2 * e->nb;
}

/* ---------------- the runs ---------------- */
/* libgf's scaled blit, once; its commands compared with quad()'s. 1 the same (the hardware's way), 0 not, -1 error */
static int driver_blit(gf_handle ctx, gf_handle src, uint32_t tex, uint32_t out, double *ms, int log)
{
    uint32_t want[61], *o = want;
    gpt_list l;
    double t0;
    int rc, i, same = 0;
    if ((rc = G.begin(ctx)) != 0) {
        LOGE(TAG, "gf_draw_begin rc %d", rc);
        return -1;
    }
    G.rect(ctx, 0, 0, 0, 0);            /* what a new context has to set goes out with this */
    t0 = ms_now();
    rc = G.scaled(ctx, src, NULL, 0, 0, PIC_W / 2 - 1, PIC_H - 1, 0, 0, OUT_W - 1, OUT_H - 1);
    if (rc == 0 && list_get(ctx, &l) == 0) {
        int n = *l.used;
        *o++ = 0xf1020110u;             /* FBR, XRR */
        *o++ = out;
        *o++ = OUT_W;
        o = quad(o, tex, 0, TEX_RGBA8, TEX_W / 2, 0, 0, (int32_t)((PIC_W / 2 - 1) * 65536.0 / (TEX_W / 2)),
                 (int32_t)((PIC_H - 1) * 65536.0 / TEX_H), OUT_W, OUT_H, l.mdr0);
        *o++ = 0xf1020110u;
        *o++ = out;
        *o++ = OUT_W;
        if (n >= 61 && n <= 65536) {
            for (i = 0; i < 61 && l.base[n - 61 + i] == want[i]; i++)
                ;
            same = i == 61;
            if (!same && log)
                LOGW(TAG, "the driver's word %d of 61 is 0x%08x, ours 0x%08x", i, (unsigned)l.base[n - 61 + i],
                     (unsigned)want[i]);
        } else if (log) {
            LOGW(TAG, "only %d words in the driver's list: it did not draw the scaled blit itself", n);
        }
        if (log)
            LOGI(TAG, "list: %d words used, %d left; MDR0 0x%08x, COLMASK 0x%08x, blending %u, own list %u, target 0x%08x "
                      "%u wide",
                 n, *l.left, (unsigned)l.mdr0, (unsigned)l.colmask, (unsigned)l.blend, (unsigned)l.own, (unsigned)l.fb,
                 (unsigned)l.fb_w);
        if (l.blend || l.own || l.fb != out || l.fb_w != OUT_W)
            same = 0;
    }
    G.finish(ctx);
    *ms = ms_now() - t0;
    G.end(ctx);
    if (rc != 0) {
        LOGE(TAG, "gf_draw_blitscaled rc %d", rc);
        return -1;
    }
    return same;
}

/* Our three rectangles, once. 0 drawn */
static int our_blit(gf_handle ctx, uint32_t tex, uint32_t out, uint32_t luma_op, double *ms)
{
    uint32_t w[WORDS_MAX];
    gpt_list l;
    double t0;
    int rc, n, i, at;
    if ((rc = G.begin(ctx)) != 0) {
        LOGE(TAG, "gf_draw_begin rc %d", rc);
        return -1;
    }
    G.rect(ctx, 0, 0, 0, 0);
    rc = -1;
    t0 = ms_now();
    if (list_get(ctx, &l) != 0 || l.blend || l.own || l.fb != out || l.fb_w != OUT_W) {
        LOGE(TAG, "the driver's list is not as after its own blit: nothing drawn");
    } else {
        n = passes(w, tex, luma_op, &l);
        at = *l.used;
        if (*l.left <= n + 64 || at < 0 || at > 65536) {
            LOGE(TAG, "no room in the driver's list: %d used, %d left, %d wanted", at, *l.left, n);
        } else {
            for (i = 0; i < n; i++)
                l.base[at + i] = w[i];
            *l.left -= n;
            *l.used = at + n;
            rc = 0;
        }
    }
    G.finish(ctx);
    *ms = ms_now() - t0;
    G.end(ctx);
    return rc;
}

static int surface(gf_handle dev, gf_handle *s, int w, int h, uint32_t *vram, uint64_t *paddr, const char *name)
{
    static const unsigned flags[3] = {3u, 1u, 0u};      /* 2D and 3D; 2D; none */
    lp_surface_info in;
    struct cpr_bar b;
    int i, rc;
    cpr_bar2(&b);
    for (i = 0; i < 3; i++) {
        uint32_t f, at;
        *s = NULL;
        rc = G.create(s, dev, w, h, GF_ARGB8888, NULL, flags[i]);
        if (rc != 0 || !*s) {
            LOGW(TAG, "%s: gf_surface_create flags %u: rc %d", name, flags[i], rc);
            *s = NULL;
            continue;
        }
        memset(&in, 0, sizeof in);
        G.info(*s, &in);
        f = surf_word(*s, 28);
        at = surf_word(*s, 8);
        *paddr = (uint64_t)in.paddr_hi << 32 | in.paddr_lo;
        LOGI(TAG, "%s: %ux%u, row %u bytes, paddr 0x%llx, flags %u gave 0x%x, format 0x%08x, VRAM 0x%08x", name, in.w, in.h,
             in.stride, (unsigned long long)*paddr, flags[i], (unsigned)f, (unsigned)surf_word(*s, 4), (unsigned)at);
        if ((f & SURF_2D_TARGET) && surf_word(*s, 4) == DISP_ARGB8888 && in.stride == (unsigned)w * 4u && b.valid &&
            *paddr >= b.cpu && *paddr - b.cpu < b.size && *paddr - b.cpu == at && !(at & 63u)) {
            *vram = at;
            return 0;
        }
        G.free(*s);
        *s = NULL;
    }
    LOGE(TAG, "%s: no surface in Carmine's memory that its driver draws on", name);
    return -1;
}

int gpt_run(gf_handle dev, int zone, gf_handle *surf, uint32_t *vram)
{
    gf_handle src = NULL, dst = NULL, ctx = NULL;
    volatile uint32_t *sv = NULL, *dv = NULL;
    uint64_t sp = 0, dp = 0;
    uint32_t tex = 0, out = 0, op = OP_COLOUR;
    double ms, first = 0, sum = 0, worst = 0, t0;
    gpt_err e[2], *best;
    int i, ok = 0, same;
    LOGI(TAG, "start: %dx%d to 1280x480", PIC_W, PIC_H);
    if (load() != 0)
        return 0;
    G.zone(dev, zone);
    if (surface(dev, &src, TEX_W / 2, TEX_H, &tex, &sp, "source") != 0 ||
        surface(dev, &dst, OUT_W, OUT_H, &out, &dp, "target") != 0) {
        G.zone(dev, 0);
        goto done;
    }
    G.zone(dev, 0);
    sv = vram_map(sp, TEX_W * 2 * TEX_H);
    dv = vram_map(dp, OUT_W * 4 * OUT_H);
    if (!sv || !dv) {
        LOGE(TAG, "Carmine's memory not mapped");
        goto done;
    }
    t0 = ms_now();
    draw(sv, 1, 0, 0, PIC_W + 4, PIC_H + 2);
    LOGI(TAG, "test picture written in %.0f ms", ms_now() - t0);
    if ((i = G.ctx_create(&ctx)) != 0 || !ctx || (i = G.ctx_surface(ctx, dst)) != 0) {
        LOGE(TAG, "gf context: rc %d", i);
        goto done;
    }
    G.ctx_fgcolor(ctx, 0);

    same = driver_blit(ctx, src, tex, out, &first, 1);
    if (same >= 0 && first < 100.0) {
        for (i = 0; i < 10; i++) {
            if (driver_blit(ctx, src, tex, out, &ms, 0) < 0)
                break;
            sum += ms;
            worst = ms > worst ? ms : worst;
        }
        LOGI(TAG, "step 1: gf_draw_blitscaled 480x360 to 640x480, 32 bits: first %.1f ms, then %.1f on average, %.1f at most",
             first, i ? sum / i : 0.0, worst);
    } else {
        LOGI(TAG, "step 1: gf_draw_blitscaled: %.1f ms", first);
    }
    if (same != 1) {
        LOGW(TAG, "step 1: not drawn the way we know: step 2 left out");
        goto done;
    }
    LOGI(TAG, "step 1: drawn by the hardware, its 61 words as expected");

    /* the first picture, then the block in it drawn anew: is the texture read again? */
    if (our_blit(ctx, tex, out, op, &first) != 0)
        goto done;
    draw(sv, 0, 780, 140, 900, 260);
    (void)sv[200 * (TEX_W / 2) + 400];  /* the writes are there */
    for (i = 0; i < 2; i++) {
        if (our_blit(ctx, tex, out, i ? OP_ALPHA : OP_COLOUR, &ms) != 0)
            goto done;
        compare(dv, &e[i], 1);
        LOGI(TAG, "step 2: Y from the texel's %s: difference on average Y %.1f, chroma %.1f, new block %.1f",
             i ? "alpha" : "luminance", e[i].y, e[i].c, e[i].block);
    }
    op = e[1].y < e[0].y ? OP_ALPHA : OP_COLOUR;
    best = &e[op == OP_ALPHA];
    sum = worst = 0;
    for (i = 0; i < 10; i++) {
        if (our_blit(ctx, tex, out, op, &ms) != 0)
            goto done;
        sum += ms;
        worst = ms > worst ? ms : worst;
    }
    LOGI(TAG, "step 2: three rectangles: first %.1f ms, then %.1f on average, %.1f at most", first, sum / 10, worst);
    LOGI(TAG, "step 2: %s (Y from the %s; Y %.1f, chroma %.1f, new block %.1f)",
         best->y < 6 && best->c < 6 ? "THE PICTURE IS RIGHT" : "the picture is NOT right",
         op == OP_ALPHA ? "alpha" : "luminance", best->y, best->c, best->block);
    if (best->block > 20 && best->y < 6)
        LOGW(TAG, "step 2: the changed block is the OLD one: the chip kept the texture in a cache");
    *surf = dst;
    *vram = out;
    ok = 1;
done:
    if (sv)
        vram_unmap((void *)sv, TEX_W * 2 * TEX_H);
    if (dv)
        vram_unmap((void *)dv, OUT_W * 4 * OUT_H);
    if (ctx)
        G.ctx_free(ctx);
    if (src)
        G.free(src);
    if (dst && !ok)
        G.free(dst);
    LOGI(TAG, "end: %s", ok ? "the enlarged picture is shown at the first picture of the phone" : "nothing to show");
    return ok;
}

void gpt_free(gf_handle surf)
{
    if (surf && G.free)
        G.free(surf);
}
