// SPDX-License-Identifier: GPL-2.0-only
#include <stdio.h>
#include "../r6_curve.h"

/* Read pairs of hwmon millidegree values. Never access fan controls. */
int main(void)
{
    int cpu, ambient, target = 153, poll = 0;
    while (scanf("%d%d", &cpu, &ambient) == 2) {
        int next = r6_curve(cpu / 1000, ambient / 1000, target);
        if (next < 0)
            return 1;
        target = poll < 5 && next < 153 ? 153 : next;
        printf("%d,%d,%d,%d\n", poll++, cpu / 1000, ambient / 1000, target);
        fflush(stdout);
    }
    return poll && feof(stdin) ? 0 : 1;
}
