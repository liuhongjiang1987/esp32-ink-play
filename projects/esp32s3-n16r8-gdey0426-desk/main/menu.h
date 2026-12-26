/*
 * 模块：应用菜单。屏幕分成 6 列 3 行，每格一张头像。
 * 选中的一格整格反白。只有标了名字的格子能点进去。
 * 整页相对屏幕右移 2 像素。
 */
#pragma once

#include <stdint.h>

#define MENU_N 18

/* 0 没有应用，1 番茄钟，2 天气。 */
int menu_app_at(int index);
void menu_draw(uint8_t *fb, int selected);
