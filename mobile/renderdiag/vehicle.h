#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

/* The retail opaque vehicle shaders modulate already encoded skin / rubber
 * texels by two linear light colours and an additional shadow factor. Encode
 * the factors for that colour space. Keep zero black and unity unchanged. */
static inline float vehicle_gain(float v) {
    return v > 0.f && v < 1.f ? powf(v,1.f/2.2f) : v;
}

/* The engine uploads constants BEFORE binding its next shader. Recognize
 * the contiguous material packet, never a device-specific shader handle.
 * Paint uses c22..37, rubber uses c23..38. Glass shares rubber's layout
 * but has a normal hotspot exponent instead of the rubber sentinel 255.
 * The caller provides one temporary float4. Never edit the guest's memory. */
typedef struct { unsigned base, next; float shadow; } vehicle_packet;
static inline const void *vehicle_light(vehicle_packet *p, unsigned reg, unsigned count,
                                        const void *data, float tmp[4]) {
    if (data && (reg==22 || reg==23) && count==7) {
        p->base=reg;
        p->next=reg+7;
        memcpy(&p->shadow,(const char*)data+15*sizeof(float),sizeof(float));
        return data;
    }
    if (!data || !p->next || count!=1 || reg!=p->next) {
        p->next=0;
        return data;
    }
    unsigned i=reg-p->base;
    p->next=i<15 ? reg+1 : 0;
    if (i!=7 && i!=8 && i!=14 && i!=15) return data;
    memcpy(tmp,data,4*sizeof(float));
    if (i==7) {
        if (tmp[0]!=0 || tmp[1]!=.5f || tmp[2]!=1 || fabsf(tmp[3]-.4f)>.0001f)
            p->next=0;
    } else if (i==8) {
        if (tmp[0]!=p->shadow || !(tmp[0]>=0 && tmp[0]<=1) || tmp[3]!=3 ||
            (p->base==23 && tmp[2]!=255)) {
            p->next=0;
            return data;
        }
        tmp[0]=vehicle_gain(tmp[0]);
        return tmp;
    } else if (tmp[3]==0 && tmp[0]>=0 && tmp[1]>=0 && tmp[2]>=0 &&
               tmp[0]<=1 && tmp[1]<=1 && tmp[2]<=1) {
        for (unsigned j=0;j<3;j++) tmp[j]=vehicle_gain(tmp[j]);
        return tmp;
    }
    return data;
}
static const void *vehicle_constants(unsigned reg,unsigned count,const void *data,float tmp[4]) {
    static _Thread_local vehicle_packet packet;
    return vehicle_light(&packet,reg,count,data,tmp);
}
