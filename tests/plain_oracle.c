/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
/* A separately linked decoder oracle; it never uses sender implementation. */
#include <sixel.h>
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
    FILE *file;
    long length;
    unsigned char *bytes, *pixels = NULL, *palette = NULL;
    int width, height, colors, x, y;
    if (argc != 2 || !(file = fopen(argv[1], "rb"))) return 1;
    if (fseek(file, 0, SEEK_END) || (length = ftell(file)) <= 0 || length > 134217728) return 2;
    rewind(file);
    bytes = malloc((size_t)length);
    if (!bytes || fread(bytes, 1, (size_t)length, file) != (size_t)length) return 3;
    fclose(file);
    if (SIXEL_FAILED(sixel_decode_raw(bytes, (int)length, &pixels, &width,
                                    &height, &palette, &colors, NULL))) return 4;
    printf("%d %d\n", width, height);
    for (y = 0; y < height; ++y) for (x = 0; x < width; ++x) {
        unsigned index = pixels[y * width + x];
        if (index >= (unsigned)colors) return 5;
        if (fwrite(palette + index * 3, 1, 3, stdout) != 3) return 6;
    }
    free(pixels); free(palette); free(bytes);
    return 0;
}
