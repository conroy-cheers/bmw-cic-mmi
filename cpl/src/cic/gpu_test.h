/* CPLSET/gputest.on: does Carmine's 3D engine enlarge a picture for us? Once, at the next Connect, in a parked car.
 *
 *  1. libgf's own gf_draw_blitscaled, timed. devg-carmine draws it as a textured rectangle only when the source's row is
 *     a power of two pixels long, both surfaces are 32 bits per pixel and nothing is blended; else it falls back to
 *     libffb, in software (hundreds of ms). The commands it puts in the display list are compared with ours.
 *  2. Only if they are the same: a 960x360 YCbCr 4:2:2 test picture enlarged to 1280x480 by commands of our own, in three
 *     such rectangles (Cb and Cr, the even Y, the odd Y), timed, read back and compared with the arithmetic.
 * The result is in cicplay.log (tag gputest); l1_layer.c shows the enlarged picture for GPT_SHOW_MS. */
#ifndef GPU_TEST_H
#define GPU_TEST_H

#include <stdint.h>
#include "lmgr_gf_api.h"

#define GPT_SHOW_MS 12000

/* The gf thread (HMI), with nothing of libgf in use there. 1: *surf is a surface of 1280x480 YCbCr 4:2:2 (order 0, row
 * 2560 bytes) with the picture, at *vram in Carmine's memory; the caller frees it (gpt_free). 0: nothing to show. */
int gpt_run(gf_handle dev, int zone, gf_handle *surf, uint32_t *vram);
void gpt_free(gf_handle surf);

#endif
