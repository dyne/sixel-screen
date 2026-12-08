/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
/* Adapter to the independent sixel-desktop VT.
 * No receiver implementation is copied; build from an explicit source path. */
#include "vt/vt.h"
#include <stdio.h>
#include <stdlib.h>

static void reply(void *sink, const void *bytes, size_t length)
{
    if (fwrite(bytes, 1, length, sink) != length) exit(3);
}

int main(int argc, char **argv)
{
    st_sixel_config config = {9, 16, 6, 10, 256, 1000, 1000, 0};
    unsigned char bytes[4096], *pixels;
    FILE *input, *output;
    st_vt *vt;
    size_t count, chunk;
    if (argc != 5) return 2;
    chunk = (size_t)atoi(argv[4]);
    if (!chunk || chunk > sizeof bytes) return 2;
    input = fopen(argv[1], "rb"); output = fopen(argv[2], "wb");
    if (!input || !output) return 2;
    vt = st_vt_create(&config, reply, stdout);
    if (!vt) return 2;
    if (atoi(argv[3])) {
        st_vt_enable_rgb24_replay(vt, 96);
        st_vt_enable_xsixel_resize(vt);
        st_vt_enable_xsixel_frame_acks(vt);
        st_vt_enable_xsixel_scroll(vt);
        st_vt_enable_sixel_plus(vt);
    }
    while ((count = fread(bytes, 1, chunk, input)))
        if (st_vt_feed(vt, bytes, count)) return 3;
    if (ferror(input) || fclose(input)) return 3;
    pixels = malloc(96u * 90u * 3);
    if (!pixels) return 3;
    if (st_vt_render_rgb(vt, pixels, 96u * 3, NULL, NULL)) return 3;
    if (fwrite(pixels, 3, 96u * 90u, output) != 96u * 90u || fclose(output)) return 3;
    free(pixels); st_vt_destroy(vt);
    return 0;
}
