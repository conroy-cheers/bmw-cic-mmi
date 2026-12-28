/* A smaller picture of the phone's enlarged to the panel by Carmine's 3D engine (l1_layer.c, CPL_PICTURE_TXT).
 *
 * The DSP writes the picture, YCbCr 4:2:2, into one of GPS_NSRC surfaces with rows of 1024 pixels (the engine wants a
 * power of two). gps_draw enlarges it into one of GPS_NOUT surfaces of 1280x480, YCbCr 4:2:2 again, which L1 shows. The
 * engine knows no YCbCr: it is given the memory as RGBA (Cb, Y, Cr, Y in one pixel) and draws three textured rectangles
 * that each write their own components: Cb and Cr, the even Y, the odd Y. The commands go into the display list of
 * devg-carmine's own context, between gf_draw_begin and gf_draw_end.
 *
 * gps_open proves all of it at each Connect before anything is shown: libgf's own gf_draw_blitscaled must leave in the
 * list, word for word, what we would write (so the driver is the one this was read from), and colours enlarged by our
 * commands must read back right. Seen right in an E60 (B1107-501-1121A) on 28 Dec 2026. */
#ifndef GPU_SCALE_H
#define GPU_SCALE_H

#include <stdint.h>
#include "lmgr_gf_api.h"

#define GPS_NSRC 3
#define GPS_NOUT 2
#define GPS_SRC_W 1024                  /* pixels in a row of a source: the widest picture */
#define GPS_SRC_H 512
#define GPS_SRC_STRIDE 2048u
#define GPS_OUT_STRIDE 2560u

struct gps_surface {
    gf_handle h;
    lp_surface_info info;
    uint64_t paddr;
    uint32_t vram;                      /* its address in Carmine's memory */
};

/* The gf thread (HMI), nothing open: for pictures of w x h (even, at most GPS_SRC_W x 480). 0: src and out are there and
 * the enlarging works; -1: it does not (the reason logged), nothing left behind. */
int gps_open(gf_handle dev, int zone, int w, int h, struct gps_surface src[GPS_NSRC], struct gps_surface out[GPS_NOUT]);
/* One thread at a time, any: src enlarged into out, waited for. 0 done, *ms the time it took. */
int gps_draw(int src, int out, double *ms);
/* A picture of another size was in the sources: what is right of and below ours is black again at the next gps_draw. */
void gps_other_size(void);
/* The gf thread, no gps_draw running. */
void gps_close(void);

#endif
