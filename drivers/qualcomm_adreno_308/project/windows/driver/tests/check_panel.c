#include "wp_panel.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static unsigned src[WP_WIDTH*WP_HEIGHT];
static unsigned char data[540*960*4+32];
int main(void){
 for(unsigned i=0;i<WP_WIDTH*WP_HEIGHT;i++)src[i]=(i*2654435761U);
 for(unsigned b=3;b<=4;b++){
  memset(data,0xcc,sizeof(data));
  wp_panel(data+16,540*b,b,src,0,WP_HEIGHT);
  for(unsigned i=0;i<16;++i)assert(data[i]==0xcc && data[16+540*960*b+i]==0xcc);
  for(unsigned y=0;y<960;y++)for(unsigned x=0;x<540;x++)for(unsigned c=0;c<3;c++){
   if(b==4){
    unsigned s=src[((4*y+2)/3)*720+(4*x+2)/3];
    assert(data[16+(540*y+x)*b+c]==((s>>(8*c))&255));
    continue;
   }
   unsigned off=(y*4/3)*720+x*4/3;
   unsigned v=0;
   for(unsigned j=0;j<2;j++)for(unsigned i=0;i<2;i++){
    unsigned w=(j?y%3+1:3-y%3)*(i?x%3+1:3-x%3);
    v+=w*((src[off+720*j+i]>>(8*c))&255);
   }
   assert(abs((int)data[16+(540*y+x)*b+c]-(int)((v+8)/16))<=1);
  }
  memset(data,0,sizeof(data));wp_panel(data+16,540*b,b,src,4,8);
  assert(!data[16+2*540*b]&&!data[16+6*540*b]&&data[16+3*540*b]);
 }
}
