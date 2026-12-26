/*
 * 模块：兰亭序单字的字节游程解码。与 tools/pack_ltx.py 的编码互为逆运算。
 */
#include "ltx_rle.h"

#include <string.h>

bool ltx_rle_decode(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len)
{
    size_t i = 0;
    size_t o = 0;
    if (!in || !out) {
        return false;
    }
    while (o < out_len) {
        if (i >= in_len) {
            return false;
        }
        uint8_t ctrl = in[i++];
        if (ctrl & 0x80u) {
            size_t run = (size_t)(ctrl & 0x7fu) + 1u;
            if (i >= in_len || o + run > out_len) {
                return false;
            }
            memset(out + o, in[i++], run);
            o += run;
        } else {
            size_t n = (size_t)ctrl + 1u;
            if (i + n > in_len || o + n > out_len) {
                return false;
            }
            memcpy(out + o, in + i, n);
            i += n;
            o += n;
        }
    }
    return true;
}
