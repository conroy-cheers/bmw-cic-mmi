/* The size of the picture CarPlay asks the phone for, as CPL_PICTURE_TXT holds it: "960x360". Anything smaller than the
 * panel is enlarged to it by Carmine (l1_layer.h, l1_set_upscale). Shared by CPPlugin.so (the page's Picture button),
 * libcicplay.so (reads it at each Connect) and the install menu (com/instmenu), so: no libc, no pointers in the data. */
#ifndef CPL_PICTURE_H
#define CPL_PICTURE_H

#define CPL_PICTURE_FULL_W 1280
#define CPL_PICTURE_FULL_H 480
#define CPL_PICTURE_TEXT 12 /* room for "1280x480", a newline and the 0 */

/* What the button and the menu step through, in this order. All but the last have the panel's shape (8:3); 800x480 is
 * stretched, and there in case the iPhone refuses a picture lower than that. */
static const unsigned short kCplPictures[][2] = {{1280, 480}, {1024, 384}, {960, 360}, {800, 300}, {800, 480}};

/* text ("WxH", then only white space) -> *w, *h: 1. 0 and the full size when it is not one: not a size, odd, or outside
 * 640..1280 x 240..480. A size that is not in kCplPictures (written by hand) is fine. */
static inline int cpl_picture_parse(const char *text, int *w, int *h)
{
    int v[2] = {0, 0}, i, digits;
    *w = CPL_PICTURE_FULL_W;
    *h = CPL_PICTURE_FULL_H;
    for (i = 0; i < 2; i++) {
        for (digits = 0; *text >= '0' && *text <= '9' && digits < 5; digits++)
            v[i] = v[i] * 10 + (*text++ - '0');
        if (!digits || (i == 0 && *text++ != 'x'))
            return 0;
    }
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n')
        text++;
    if (*text || v[0] < 640 || v[0] > CPL_PICTURE_FULL_W || v[1] < 240 || v[1] > CPL_PICTURE_FULL_H ||
        ((v[0] | v[1]) & 1))
        return 0;
    *w = v[0];
    *h = v[1];
    return 1;
}

/* "WxH" and a 0 to out (CPL_PICTURE_TEXT bytes); its length. */
static inline unsigned cpl_picture_put(char *out, int w, int h)
{
    unsigned n = 0;
    int i, d, v;
    for (i = 0; i < 2; i++) {
        v = i ? h : w;
        for (d = 1000; d > 1 && v < d; d /= 10)
            ;
        for (; d; d /= 10)
            out[n++] = (char)('0' + v / d % 10);
        if (!i)
            out[n++] = 'x';
    }
    out[n] = 0;
    return n;
}

/* The size after *w x *h; after the last one, and after a size not in the list, the full one. */
static inline void cpl_picture_next(int *w, int *h)
{
    unsigned i, n = sizeof kCplPictures / sizeof kCplPictures[0];
    for (i = 0; i < n && (kCplPictures[i][0] != *w || kCplPictures[i][1] != *h); i++)
        ;
    i = i + 1 < n ? i + 1 : 0;
    *w = kCplPictures[i][0];
    *h = kCplPictures[i][1];
}

#endif
