/* A CPU-rendered RGB24 scene for the sixel-screen homepage.
 * SPDX-License-Identifier: MIT
 * Build: cc -std=c99 landscape.c -lm -o landscape
 * Run:   ./landscape > landscape.ppm
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { WIDTH = 384, HEIGHT = 240 };

static const unsigned char palette[][3] = {
    {10, 25, 30}, {16, 43, 48}, {28, 62, 64}, {198, 104, 57},
    {249, 146, 66}, {255, 195, 106}, {23, 58, 60}, {38, 91, 87},
    {58, 126, 112}, {112, 166, 133}, {178, 191, 145}, {243, 181, 108}
};

static int ridge(int layer, int x)
{
    double phase = x * (0.012 + layer * 0.001) + layer * 1.26;
    return (int)(101 + layer * 11 + (22 - layer) * sin(phase)
                 + 7 * sin(phase * 2.8 + layer) + 2.5 * cos(phase * 5));
}

/* The presenter can consume these rows directly. Stride is measured in bytes. */
static void draw_landscape(unsigned char *pixels, size_t stride)
{
    for (int x = 0; x < WIDTH; ++x) {
        int edges[12];
        for (int k = 0; k < 12; ++k) edges[k] = ridge(k, x);
        for (int y = 0; y < HEIGHT; ++y) {
            int dx = x - 241, dy = y - 79;
            int color = y < 64 ? 0 : 1;
            if ((x * 37 + y * 137 + x * y) % 1061 == 3 && y < 87) color = 10;
            if (dx * dx + dy * dy < 53 * 53)
                color = dy < -17 ? 5 : (dy < 14 || (y % 4) != 0 ? 4 : 3);
            for (int k = 0; k < 12; ++k) {
                int depth = y - edges[k];
                if (depth < 0) continue;
                color = k < 4 ? 7 : (k < 8 ? 6 : 1);
                if (depth < 2) color = k < 5 ? 10 : 9;
                else if (depth < 5) color = k < 6 ? 9 : 8;
                else if ((x + y) % 4 == 0 && depth < 9) color = 8;
            }
            memcpy(pixels + y * stride + x * 3, palette[color], 3);
        }
    }
}

int main(void)
{
    static unsigned char pixels[WIDTH * HEIGHT * 3];
    draw_landscape(pixels, WIDTH * 3);
    if (printf("P6\n%d %d\n255\n", WIDTH, HEIGHT) < 0) return 1;
    return fwrite(pixels, 1, sizeof pixels, stdout) != sizeof pixels;
}
