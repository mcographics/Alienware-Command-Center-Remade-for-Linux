// SPDX-License-Identifier: GPL-2.0-only
#ifndef R6_CURVE_H
#define R6_CURVE_H

/* Trial settings, temperatures in C, output in controller counts.
 * Rise immediately on either sensor. Require both to cool by 2 C.
 */
static inline int r6_curve(int cpu, int ambient, int previous)
{
    if (cpu <= 0 || cpu >= 75 || ambient <= 0 || ambient >= 60)
        return -1;
    if (cpu >= 68 || ambient >= 46 ||
        (previous >= 255 && (cpu > 66 || ambient > 44)))
        return 255;
    if (cpu >= 59 || ambient >= 42 ||
        (previous >= 191 && (cpu > 57 || ambient > 40)))
        return 191;
    if (cpu >= 51 || ambient >= 38 ||
        (previous >= 153 && (cpu > 49 || ambient > 36)))
        return 153;
    return 115;
}
#endif
