#include <assert.h>
#include <stdio.h>
#include "vehicle.h"

static void material(unsigned base, float exponent, int expect) {
    float block[28]={0}, tmp[4], other[4]={0};
    float marker[]={0,.5f,1,.4f};
    float params[]={.5608f,5,exponent,3};
    float low[]={.2471f,.2549f,.2314f,0};
    float high[]={.7294f,.7098f,.6588f,0};
    block[15]=params[0];
    assert(vehicle_constants(base,7,block,tmp)==block);
    assert(vehicle_constants(base+7,1,marker,tmp)==marker);
    const float *shadow=vehicle_constants(base+8,1,params,tmp);
    assert((shadow==tmp)==expect);
    assert(fabsf(shadow[0]-(expect?.7688f:.5608f))<.001f);
    assert(!memcmp(shadow+1,params+1,3*sizeof(float)));
    for(unsigned i=9;i<14;i++)assert(vehicle_constants(base+i,1,other,tmp)==other);
    const float *v=vehicle_constants(base+14,1,low,tmp);
    assert((v==tmp)==expect && v[3]==0);
    assert(fabsf(v[0]-(expect?.5297f:.2471f))<.001f);
    assert((vehicle_constants(base+15,1,high,tmp)==tmp)==expect);
    assert(vehicle_constants(base+16,1,other,tmp)==other);
    assert(low[0]==.2471f && params[0]==.5608f && high[0]==.7294f);
}
int main(void) {
    material(22,55,1);
    material(23,255,1);
    material(23,55,0);
    float data[28]={0}, tmp[4];
    assert(vehicle_constants(22,7,data,tmp)==data);
    assert(vehicle_constants(29,1,data,tmp)==data);
    assert(vehicle_constants(30,1,data,tmp)==data);
    assert(vehicle_constants(36,1,data,tmp)==data);
    assert(vehicle_constants(23,7,data,tmp)==data);
    assert(vehicle_constants(37,1,data,tmp)==data);
    assert(vehicle_gain(0)==0 && vehicle_gain(1)==1 && vehicle_gain(-.9f)==-.9f && vehicle_gain(1.5f)==1.5f);
    puts("Vehicle material checks passed: opaque, rubber, glass, unknown and interrupted uploads");
}
