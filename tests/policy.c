#include <assert.h>
#include "../r6_policy.h"

int main(void)
{
    struct r6_policy p={.mode=R6_MANUAL,.percent={60,75}};
    assert(r6_target(&p,0,46,36,0)==153);
    assert(r6_target(&p,1,46,36,0)==191);
    assert(r6_target(&p,2,46,36,0)<0);
    p.mode=R6_FIXED;
    assert(!r6_valid_policy(&p));
    p.percent[1]=60;
    assert(r6_target(&p,1,46,36,0)==153);
    assert(r6_target(&p,0,68,36,0)==255);
    assert(r6_target(&p,0,46,46,0)==255);
    assert(r6_target(&p,0,46,45,255)==255);
    assert(r6_target(&p,0,46,44,255)==153);
    for(int i=-5;i<110;i++)
        assert((r6_pwm(i)>0)==(i==45 || i==50 || i==60 || i==75 || i==100));
    p.percent[0]=p.percent[1]=50;
    for (int j=0;j<2;j++) {
        assert(r6_target(&p,j,45,35,153)==128);
        assert(r6_target(&p,j,68,35,128)==255);
    }
    p=(struct r6_policy){.mode=R6_CURVE,.cpu={51,59,68},.ambient={38,42,46}};
    assert(r6_target(&p,0,50,36,115)==115);
    assert(r6_target(&p,0,51,36,115)==153);
    assert(r6_target(&p,0,50,36,153)==153);
    assert(r6_target(&p,0,49,36,153)==115);
    assert(r6_target(&p,0,50,42,115)==191);
    for (int cpu = 68; cpu <= 125; cpu++) {
        struct r6_policy fixed = {.mode=R6_FIXED,.percent={50,50}};
        for (int fan = 0; fan < 2; fan++) {
            assert(r6_target(&p,fan,cpu,36,153)==255);
            assert(r6_target(&fixed,fan,cpu,36,128)==255);
        }
    }
    assert(r6_target(&p,0,126,36,153)<0);
    assert(r6_target(&p,0,83,60,153)<0);
    assert(r6_target(&p,0,42,0,153)<0);
    for (int j=0;j<2;j++) {
        assert(r6_target(&p,j,59,35,153)==191);
        assert(r6_target(&p,j,68,35,191)==255);
        assert(r6_target(&p,j,45,42,153)==191);
        assert(r6_target(&p,j,45,46,191)==255);
    }
    p.split=1;
    p.top_cpu[0]=40; p.top_cpu[1]=45; p.top_cpu[2]=55;
    p.top_ambient[0]=30; p.top_ambient[1]=35; p.top_ambient[2]=40;
    assert(r6_target(&p,0,45,35,115)==115);
    assert(r6_target(&p,1,45,35,115)==191);
    assert(r6_target(&p,1,45,40,115)==255);
    p.top_cpu[1]=41;
    assert(!r6_valid_policy(&p));
    p.split=0;
    p.cpu[1]=52;
    assert(!r6_valid_policy(&p));
    p.cpu[1]=59;
    p.ambient[2]=47;
    assert(!r6_valid_policy(&p));
}
