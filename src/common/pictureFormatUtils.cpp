#include "pictureFormatUtils.h"

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void PictureFormatUtils::yuv420ToRgb24(uint8_t *yuv, uint8_t *rgb, int width, int height)
{
    uint8_t *y = yuv;
    uint8_t *u = yuv + width * height;
    uint8_t *v = u + (width * height / 4);

    for (int row = 0; row < height; row++)
    {
        for (int col = 0; col < width; col++)
        {
            int yv = y[row * width + col];
            int uv = u[(row / 2) * (width / 2) + col / 2] - 128;
            int vv = v[(row / 2) * (width / 2) + col / 2] - 128;

            int r = yv + 1.402 * vv;
            int g = yv - 0.344 * uv - 0.714 * vv;
            int b = yv + 1.772 * uv;

            rgb[(row * width + col) * 3 + 0] = clamp(r, 0, 255);
            rgb[(row * width + col) * 3 + 1] = clamp(g, 0, 255);
            rgb[(row * width + col) * 3 + 2] = clamp(b, 0, 255);
        }
    }
}
