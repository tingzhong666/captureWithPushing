#pragma once
#include <cstdint>

class PictureFormatUtils
{
public:
    static void yuv420ToRgb24(uint8_t* yuv, uint8_t* rgb, int width, int height);
};
