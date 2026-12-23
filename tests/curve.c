#include <assert.h>
#include "../r6_curve.h"
int main(void)
{
    assert(r6_curve(45, 36, 153) == 115);
    assert(r6_curve(51, 34, 115) == 153);
    assert(r6_curve(50, 34, 153) == 153);
    assert(r6_curve(40, 38, 115) == 153);
    assert(r6_curve(59, 33, 115) == 191);
    assert(r6_curve(40, 42, 115) == 191);
    assert(r6_curve(68, 33, 115) == 255);
    assert(r6_curve(40, 46, 115) == 255);
    assert(r6_curve(67, 34, 255) == 255);
    assert(r6_curve(66, 34, 255) == 191);
    assert(r6_curve(0, 36, 115) < 0);
    assert(r6_curve(45, 0, 115) < 0);
    assert(r6_curve(75, 35, 255) < 0);
    assert(r6_curve(40, 60, 255) < 0);
    for (int t = 1; t < 74; t++)
        for (int a = 1; a < 59; a++) {
            int d = r6_curve(t, a, 115);
            assert(r6_curve(t + 1, a, 115) >= d);
            assert(r6_curve(t, a + 1, 115) >= d);
        }
}
