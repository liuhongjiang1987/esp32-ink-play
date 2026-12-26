/*
 * 模块：锁屏画面。公开版画一块简单的待机框，不依赖外部图库。
 */
#include "slide.h"

#include "draw.h"

int slide_id(void)
{
    return 0;
}

int slide_fetch(int except_id)
{
    (void)except_id;
    return 0;
}

void slide_draw(uint8_t *fb)
{
    fb_clear(fb);
    fb_rect(fb, 28, 28, FB_W - 56, FB_H - 56);
    fb_rect(fb, 36, 36, FB_W - 72, FB_H - 72);
}
