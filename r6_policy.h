// SPDX-License-Identifier: GPL-2.0-only
#ifndef R6_POLICY_H
#define R6_POLICY_H

enum r6_mode { R6_AUTO, R6_MANUAL, R6_FIXED, R6_CURVE };
struct r6_policy {
    enum r6_mode mode;
    int percent[2];
    int cpu[3], ambient[3];
    int split, top_cpu[3], top_ambient[3];
};

static inline int r6_pwm(int percent)
{
    switch (percent) {
    case 45: return 115;
    case 50: return 128;
    case 60: return 153;
    case 75: return 191;
    case 100: return 255;
    default: return -1;
    }
}

static inline int r6_valid_steps(const int *cpu, const int *ambient)
{
    int k;
    for (k = 0; k < 3; k++) {
        if (cpu[k] < 30 || cpu[k] > 68 ||
            ambient[k] < 20 || ambient[k] > 46)
            return 0;
        if (k && (cpu[k] < cpu[k-1] + 2 ||
                  ambient[k] < ambient[k-1] + 2))
            return 0;
    }
    return 1;
}

static inline int r6_valid_policy(const struct r6_policy *p)
{
    if (p->mode == R6_FIXED || p->mode == R6_MANUAL)
        return r6_pwm(p->percent[0]) > 0 && r6_pwm(p->percent[1]) > 0 &&
               (p->mode != R6_FIXED || p->percent[0] == p->percent[1]);
    if (p->mode != R6_CURVE)
        return 0;
    return r6_valid_steps(p->cpu, p->ambient) &&
           (!p->split || r6_valid_steps(p->top_cpu, p->top_ambient));
}

/* The top step also protects fixed and independent settings. */
static inline int r6_target(const struct r6_policy *p, int fan, int cpu,
                            int ambient, int previous)
{
    static const int levels[] = { 153, 191, 255 };
    const int *ct, *at;
    int k;

    if (cpu <= 0 || cpu >= 75 || ambient <= 0 || ambient >= 60 ||
        fan < 0 || fan > 1 || !r6_valid_policy(p))
        return -1;
    if (cpu >= 68 || ambient >= 46 ||
        (previous == 255 && (cpu > 66 || ambient > 44)))
        return 255;
    if (p->mode != R6_CURVE)
        return r6_pwm(p->percent[fan]);
    ct = fan && p->split ? p->top_cpu : p->cpu;
    at = fan && p->split ? p->top_ambient : p->ambient;
    for (k = 2; k >= 0; k--)
        if (cpu >= ct[k] || ambient >= at[k] ||
            (previous >= levels[k] &&
             (cpu > ct[k] - 2 || ambient > at[k] - 2)))
            return levels[k];
    return 115;
}
#endif
