/*
 * 模块：书法换字的时刻计算。天数算法用 Howard Hinnant 的 civil_from_days 逆运算。
 */
#include "ltx_sched.h"

int ltx_civil_days(int year, int month, int day)
{
    year -= month <= 2;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = (unsigned)(year - era * 400);
    const unsigned doy = (153u * (unsigned)(month + (month > 2 ? -3 : 9)) + 2u) / 5u
        + (unsigned)day - 1u;
    const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int)doe - 719468;
}

uint32_t ltx_slot(int year, int month, int day, int hour)
{
    if (hour < 7 || hour > 20) {
        return 0;
    }
    return (uint32_t)ltx_civil_days(year, month, day) * 24u + (uint32_t)hour;
}

int ltx_steps(uint32_t prev, uint32_t now)
{
    if (prev == 0 || now == 0 || now <= prev) {
        return 0;
    }
    if (now - prev > 24u * 400u) {
        return 0;
    }
    int steps = 0;
    for (uint32_t t = prev + 1u; t <= now; t++) {
        unsigned hour = t % 24u;
        if (hour >= 7u && hour <= 20u) {
            steps++;
        }
    }
    return steps;
}
