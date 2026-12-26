/*
 * 模块：兰亭序单字的字节游程解码。纸是成片的 0xFF，压完才能放进闪存。
 * 控制字节 0x00–0x7F：后面跟 (值+1) 个原样字节。
 * 控制字节 0x80–0xFF：后面 1 个字节，重复 (值低 7 位 + 1) 次。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool ltx_rle_decode(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len);
