/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include "../j250_triangles.h"
int main(void)
{
    uint32_t tri[3];J250TriangleStream s={0};
    s.available=10000;s.count=9999;
    assert(j250_validate_draw(&s));
    for(uint32_t i=0;i<9999;i+=3){assert(j250_next_triangle(&s,tri)==1);assert(tri[0]==i&&tri[1]==i+1&&tri[2]==i+2);}
    assert(!j250_next_triangle(&s,tri));
    uint16_t indices[]={99,2,3,4,5,65535,6,7,8,9,10};
    s=(J250TriangleStream){.indices=(const unsigned char*)indices,.index_size=2,.index_count=11,.available=10,.start=1,.count=10,.strip=1,.base=-1};
    assert(j250_validate_draw(&s));
    uint32_t expected[][3]={{1,2,3},{3,2,4},{5,6,7},{7,6,8},{7,8,9}};
    for(unsigned i=0;i<5;i++){assert(j250_next_triangle(&s,tri)==1);assert(!memcmp(tri,expected[i],sizeof(tri)));}
    assert(!j250_next_triangle(&s,tri));
    s.available=9;assert(!j250_validate_draw(&s));
    s.available=10;s.index_count=10;assert(!j250_validate_draw(&s));
    s.index_count=11;s.base=-3;assert(!j250_validate_draw(&s));
    uint32_t list[]={0,1,2,UINT32_MAX};
    s=(J250TriangleStream){.indices=(const unsigned char*)list,.index_size=4,.index_count=4,.available=3,.count=4};
    assert(j250_validate_draw(&s));assert(j250_next_triangle(&s,tri)==1);assert(!j250_next_triangle(&s,tri));
    s.count=3;s.base=INT32_MAX;assert(!j250_validate_draw(&s));
    puts("PASS: 3333 streamed triangles, restart, strip winding, signed base, bounds and incomplete list");return 0;
}
