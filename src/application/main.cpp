#include <iostream>
#include <future>

#include "captor.h"
#include "pictureFormatUtils.h"

void write_ppm(const char* filename, uint8_t* rgb, int width, int height) {
    FILE* f = fopen(filename, "wb");
    fprintf(f, "P6\n%d %d\n255\n", width, height);
    fwrite(rgb, 1, width * height * 3, f);
    fclose(f);
}

int main()
{
    Captor captor;
    auto res = std::async(std::launch::async, &Captor::run, &captor);

    Captor::Frame frame;
    if (!captor.popQueue(frame))
        return 0;

    uint8_t *rgb = new uint8_t[captor.getWidth() * captor.getHeight() * 3];
    PictureFormatUtils::yuv420ToRgb24(frame.getData(), rgb, captor.getWidth(), captor.getHeight());

    write_ppm("/home/audience/qwe.ppm", rgb, captor.getWidth(), captor.getHeight());
    delete[] rgb;

    captor.close();

    return 0;
}