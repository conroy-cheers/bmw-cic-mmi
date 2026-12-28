/* See gpu_scale.h. The display list's words are what the car's devg-carmine.so (B1107-501-1121A) writes in
 * carmine_ctx_scaled_blit (0xc920, 0xbe40); their names are the MB86297A manual's (6.5). */
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __QNXNTO__
#include <errno.h>
#include <sys/mman.h>
#include <unistd.h>
#endif
#include "cp_log.h"
#include "gpu_scale.h"
#include "rgb_mailbox.h"

#undef TAG                               /* the host tests include several of these files */
#define TAG "gpu"

#define TEX_W GPS_SRC_W                 /* 16-bit texels in a row of the source */
#define TEX_H GPS_SRC_H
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
} gps_api;
static gps_api G;

static struct {
    int w, h;
    struct gps_surface src[GPS_NSRC], out[GPS_NOUT];
    volatile uint32_t *sv[GPS_NSRC], *ov[GPS_NOUT];
    gf_handle ctx[GPS_NOUT];
    uint32_t luma_op;
    int edges[GPS_NSRC];                /* right of and below the picture is not black */
} S;

/* The driver's display list, between gf_draw_begin and gf_draw_end (which hold the lock all processes draw under). */
typedef struct {
    volatile uint32_t *base;
    volatile int *left, *used;
    uint32_t mdr0, colmask, blend, own, fb, fb_w;
} gps_list;

typedef struct {
    uint32_t mask, op, fmt, tex_w;
    int32_t s0, s1, t0, t1;             /* 1.0 is 65536: the whole texture */
} gps_quad;

#ifdef __QNXNTO__
/* gf_context -> +8 the driver's context: +52 / +56 the target's address and width, +64 MDR0, +72 blending, +76 COLMASK,
 * +104 the list, +112 a list of its own, +140 / +144 where the words left and used are counted. */
static int mapped(uint32_t p, size_t n)     /* another driver build's word at that place may be no pointer at all */
{
    off64_t off;
    size_t contig;
    int fd[2], e, ok = 0;
    if (!p || (p & 3u))
        return 0;
    if (mem_offset64((const void *)p, NOFD, n, &off, &contig) == 0)
        return 1;
    e = errno;
    if (pipe(fd) == 0) {                /* the kernel's copy says EFAULT where we would crash */
        ok = write(fd[1], (const void *)p, n) == (ssize_t)n;
        close(fd[0]);
        close(fd[1]);
    }
    LOGW(TAG, "0x%08x + %u: mem_offset64 errno %d, %s", (unsigned)p, (unsigned)n, e, ok ? "readable" : "not mapped");
    return ok;
}
static int list_get(gf_handle ctx, gps_list *l, int check)
{
    const volatile uint32_t *c = ctx, *p = (const volatile uint32_t *)c[2];
    if (check && (!mapped(c[2], 148) || !mapped(p[104 / 4], 4) || !mapped(p[140 / 4], 4) || !mapped(p[144 / 4], 4)))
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
int gps_host_list(gf_handle ctx, gps_list *l, int check);
uint32_t gps_host_surf_word(gf_handle s, unsigned off);
void *gps_host_map(uint64_t paddr, size_t n);
#define list_get gps_host_list
#define surf_word gps_host_surf_word
#define mapped(p, n) ((void)(p), (void)(n), 1)
#define vram_map gps_host_map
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

/* The three rectangles. Output pixel k holds Y 2k and 2k + 1 and the chroma at Y 2k. Y x of the output is at
 * (x + 0.5) * w / 1280 of the source (its edge 0); the chroma of source pair j is at its Y 2j. S and T: 65536 is the
 * whole texture. */
#define TX(v) ((int32_t)((v) * 65536.0 / TEX_W))        /* 16-bit texels to S */
#define TC(v) ((int32_t)((v) * 65536.0 / (TEX_W / 2)))  /* 32-bit texels to S */
#define TY(v) ((int32_t)((v) * 65536.0 / TEX_H))
#define WORDS_MAX (3 * 63 + 5)
static int passes(uint32_t *w, uint32_t tex, uint32_t luma_op, const gps_list *l)
{
    const double pw = S.w, y = pw / 2560, c = 0.25 - pw / 5120;
    const gps_quad q[3] = {
        {MASK_CHROMA, OP_COLOUR, TEX_RGBA8, TEX_W / 2, TC(c), TC(c + pw / 2), 0, TY(S.h)},
        {MASK_Y0, luma_op, TEX_LA16, TEX_W, TX(-y), TX(pw - y), 0, TY(S.h)},
        {MASK_Y1, luma_op, TEX_LA16, TEX_W, TX(y), TX(pw + y), 0, TY(S.h)},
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

/* ---------------- the runs ---------------- */
/* libgf's scaled blit, once; its commands compared with quad()'s. 0 the same (the hardware's way), else -1 */
static int driver_check(void)
{
    uint32_t want[61], *o = want, out = S.out[0].vram;
    gf_handle ctx = S.ctx[0];
    gps_list l;
    double t0 = ms_now();
    int rc, i, n = 0, same = 0;
    if ((rc = G.begin(ctx)) != 0) {
        LOGE(TAG, "gf_draw_begin rc %d", rc);
        return -1;
    }
    G.rect(ctx, 0, 0, 0, 0);            /* what a new context has to set goes out with this */
    rc = G.scaled(ctx, S.src[0].h, NULL, 0, 0, S.w / 2 - 1, S.h - 1, 0, 0, OUT_W - 1, OUT_H - 1);
    if (rc != 0) {
        LOGE(TAG, "gf_draw_blitscaled rc %d", rc);
    } else if (list_get(ctx, &l, 1) != 0) {
        LOGW(TAG, "no display list where this driver's is: another build of devg-carmine");
    } else {
        n = *l.used;
        *o++ = 0xf1020110u;             /* FBR, XRR */
        *o++ = out;
        *o++ = OUT_W;
        o = quad(o, S.src[0].vram, 0, TEX_RGBA8, TEX_W / 2, 0, 0, TC(S.w / 2 - 1), TY(S.h - 1), OUT_W, OUT_H, l.mdr0);
        *o++ = 0xf1020110u;
        *o++ = out;
        *o++ = OUT_W;
        if (n < 61 || n > 65536 || !mapped((uint32_t)(uintptr_t)(l.base + n - 61), 61 * 4)) {
            LOGW(TAG, "%d words in the driver's list: it did not draw the scaled blit itself", n);
        } else {
            for (i = 0; i < 61 && l.base[n - 61 + i] == want[i]; i++)
                ;
            same = i == 61;
            if (!same)
                LOGW(TAG, "the driver's word %d of 61 is 0x%08x, ours 0x%08x", i, (unsigned)l.base[n - 61 + i],
                     (unsigned)want[i]);
        }
        if (same && (l.blend || l.own || l.fb != out || l.fb_w != OUT_W)) {
            LOGW(TAG, "the driver's context: blending %u, own list %u, target 0x%08x %u wide", (unsigned)l.blend,
                 (unsigned)l.own, (unsigned)l.fb, (unsigned)l.fb_w);
            same = 0;
        }
    }
    G.finish(ctx);
    G.end(ctx);
    LOGI(TAG, "gf_draw_blitscaled: %.1f ms, its %d words %s", ms_now() - t0, n, same ? "as expected" : "NOT as expected");
    return same ? 0 : -1;
}

static int enlarge(int src, int out, uint32_t luma_op, double *ms)
{
    uint32_t w[WORDS_MAX];
    gf_handle ctx = S.ctx[out];
    gps_list l;
    double t0 = ms_now();
    int rc = -1, n, i, at;
    if (G.begin(ctx) != 0)
        return -1;
    G.rect(ctx, 0, 0, 0, 0);            /* the driver sets this context's target; its one pixel is drawn over below */
    if (list_get(ctx, &l, 0) == 0 && !l.blend && !l.own && l.fb == S.out[out].vram && l.fb_w == OUT_W) {
        n = passes(w, S.src[src].vram, luma_op, &l);
        at = *l.used;
        if (*l.left > n + 64 && at >= 0 && at <= 65536) {
            for (i = 0; i < n; i++)
                l.base[at + i] = w[i];
            *l.left -= n;
            *l.used = at + n;
            rc = 0;
        }
    }
    G.finish(ctx);                      /* sends the list and sleeps until Carmine is idle */
    G.end(ctx);
    *ms = ms_now() - t0;
    return rc;
}

#define BLACK 0x10801080u               /* Cb Y Cr Y in memory */
/* The filter reaches half a pixel past the picture: black there, not what an earlier picture left. */
static void edges_black(int i)
{
    volatile uint32_t *v = S.sv[i];
    int x, y;
    if (S.w < TEX_W)
        for (y = 0; y <= S.h && y < TEX_H; y++)
            v[y * (TEX_W / 2) + S.w / 2] = BLACK;
    if (S.h < TEX_H)
        for (x = 0; x < S.w / 2; x++)
            v[S.h * (TEX_W / 2) + x] = BLACK;
    S.edges[i] = 0;
}

int gps_draw(int src, int out, double *ms)
{
    if (src < 0 || src >= GPS_NSRC || out < 0 || out >= GPS_NOUT || !S.ctx[out] || !S.sv[src])
        return -1;
    if (S.edges[src])
        edges_black(src);
    return enlarge(src, out, S.luma_op, ms);
}

void gps_other_size(void)
{
    int i;
    for (i = 0; i < GPS_NSRC; i++)
        S.edges[i] = 1;
}

/* A block of one colour at the top left of source 0, enlarged into out: does it read back? */
static int colour_check(uint32_t colour, int out, uint32_t op, const char *what)
{
    double ms = 0;
    uint32_t got;
    int x, y, i, ok = 1;
    for (y = 0; y < 32; y++)
        for (x = 0; x < 16; x++)
            S.sv[0][y * (TEX_W / 2) + x] = colour;
    (void)S.sv[0][0];                   /* the writes are there */
    if (enlarge(0, out, op, &ms) != 0) {
        LOGE(TAG, "%s: the driver's list is not as after its own blit: nothing drawn", what);
        return 0;
    }
    got = S.ov[out][8 * OUT_W + 6];
    for (i = 0; i < 32; i += 8) {
        int d = (int)(got >> i & 255u) - (int)(colour >> i & 255u);
        ok = ok && d >= -3 && d <= 3;
    }
    LOGI(TAG, "%s: 0x%08x came out as 0x%08x: %s, %.1f ms", what, (unsigned)colour, (unsigned)got, ok ? "right" : "wrong",
         ms);
    return ok;
}

static int surface(gf_handle dev, struct gps_surface *s, int w, int h, const char *name)
{
    static const unsigned flags[3] = {3u, 1u, 0u};      /* 2D and 3D; 2D; none */
    struct cpr_bar b;
    int i, rc;
    cpr_bar2(&b);
    for (i = 0; i < 3; i++) {
        uint32_t f;
        s->h = NULL;
        rc = G.create(&s->h, dev, w, h, GF_ARGB8888, NULL, flags[i]);
        if (rc != 0 || !s->h) {
            LOGW(TAG, "%s: gf_surface_create flags %u: rc %d", name, flags[i], rc);
            s->h = NULL;
            continue;
        }
        memset(&s->info, 0, sizeof s->info);
        G.info(s->h, &s->info);
        s->paddr = (uint64_t)s->info.paddr_hi << 32 | s->info.paddr_lo;
        s->vram = surf_word(s->h, 8);
        f = surf_word(s->h, 28);
        LOGI(TAG, "%s: sid %u %ux%u, row %u bytes, paddr 0x%llx, flags %u gave 0x%x, format 0x%08x, VRAM 0x%08x", name,
             s->info.sid, s->info.w, s->info.h, s->info.stride, (unsigned long long)s->paddr, flags[i], (unsigned)f,
             (unsigned)surf_word(s->h, 4), (unsigned)s->vram);
        if ((f & SURF_2D_TARGET) && surf_word(s->h, 4) == DISP_ARGB8888 && s->info.stride == (unsigned)w * 4u && b.valid &&
            s->paddr >= b.cpu && s->paddr - b.cpu < b.size && s->paddr - b.cpu == s->vram && !(s->vram & 63u))
            return 0;
        G.free(s->h);
        s->h = NULL;
    }
    LOGE(TAG, "%s: no surface in Carmine's memory that its driver draws on", name);
    return -1;
}

int gps_open(gf_handle dev, int zone, int w, int h, struct gps_surface src[GPS_NSRC], struct gps_surface out[GPS_NOUT])
{
    int i, rc = 0;
    if (w < 2 || h < 2 || w > GPS_SRC_W || h > OUT_H || ((w | h) & 1) || load() != 0)
        return -1;
    memset(&S, 0, sizeof S);
    S.w = w;
    S.h = h;
    G.zone(dev, zone);
    for (i = 0; i < GPS_NSRC && rc == 0; i++)
        rc = surface(dev, &S.src[i], TEX_W / 2, TEX_H, "source");
    for (i = 0; i < GPS_NOUT && rc == 0; i++)
        rc = surface(dev, &S.out[i], OUT_W, OUT_H, "enlarged");
    G.zone(dev, 0);
    if (rc != 0)
        goto no;
    for (i = 0; i < GPS_NSRC; i++)
        if (!(S.sv[i] = vram_map(S.src[i].paddr, GPS_SRC_STRIDE * TEX_H)))
            rc = -1;
    for (i = 0; i < GPS_NOUT; i++)
        if (!(S.ov[i] = vram_map(S.out[i].paddr, GPS_OUT_STRIDE * OUT_H)))
            rc = -1;
    if (rc != 0) {
        LOGE(TAG, "Carmine's memory not mapped");
        goto no;
    }
    for (i = 0; i < GPS_NOUT; i++) {
        if ((rc = G.ctx_create(&S.ctx[i])) != 0 || !S.ctx[i] || (rc = G.ctx_surface(S.ctx[i], S.out[i].h)) != 0) {
            LOGE(TAG, "gf context %d: rc %d", i, rc);
            goto no;
        }
        G.ctx_fgcolor(S.ctx[i], 0);
    }
    if (driver_check() != 0)
        goto no;
    /* Which of the two bytes of a 16-bit texel is its luminance the manual does not say: one of the two is right. */
    S.luma_op = OP_COLOUR;
    if (!colour_check(0x3cc83c5au, 0, S.luma_op, "Y from the luminance")) {
        S.luma_op = OP_ALPHA;
        if (!colour_check(0x3cc83c5au, 0, S.luma_op, "Y from the alpha"))
            goto no;
    }
    /* another colour in the same place: the texture is read anew, not from a cache; and the other target */
    if (!colour_check(0xa04ba0b4u, 1, S.luma_op, "changed"))
        goto no;
    gps_other_size();
    for (i = 0; i < GPS_NSRC; i++)
        src[i] = S.src[i];
    for (i = 0; i < GPS_NOUT; i++)
        out[i] = S.out[i];
    LOGI(TAG, "%dx%d is enlarged to 1280x480", w, h);
    return 0;
no:
    gps_close();
    LOGW(TAG, "%dx%d is NOT enlarged", w, h);
    return -1;
}

void gps_close(void)
{
    int i;
    for (i = 0; i < GPS_NOUT; i++) {
        if (S.ctx[i])
            G.ctx_free(S.ctx[i]);
        if (S.ov[i])
            vram_unmap((void *)S.ov[i], GPS_OUT_STRIDE * OUT_H);
        if (S.out[i].h)
            G.free(S.out[i].h);
    }
    for (i = 0; i < GPS_NSRC; i++) {
        if (S.sv[i])
            vram_unmap((void *)S.sv[i], GPS_SRC_STRIDE * TEX_H);
        if (S.src[i].h)
            G.free(S.src[i].h);
    }
    memset(&S, 0, sizeof S);
}
