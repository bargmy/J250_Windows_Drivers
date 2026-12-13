#include "j250_sw_raster.h"
#include "j250_triangles.h"
#include "j250_input_fetch.h"
int validate(J250Program *p,const uint32_t *c,uint32_t n,uint32_t stage){return j250_program(p,c,n,stage);}
void render(const J250SwTarget *t,const J250SwVertex *v){j250_sw_triangle(t,v);}
int triangle(J250TriangleStream *s,uint32_t o[3]){return j250_validate_draw(s)&&j250_next_triangle(s,o);}
int fetch(const J250InputBuffer *b,const J250InputElement *e,uint32_t v,uint32_t i,uint32_t f,float out[4]){return j250_input_fetch(b,e,v,i,f,out);}
int indirect(const void *p,uint32_t n,uint32_t off,int indexed,J250IndirectDraw *o){return j250_indirect_draw(p,n,off,indexed,o);}
int execute(const J250Program *p,const float in[3][4],const J250Constants *c,float out[3][4],const J250SwTexture *t){return j250_execute_full(p,in,c,out,j250_vm_sample,t);}
#include "j250_compositor.h"
#include "j250_native_clip.h"
int plan(const J250Program *p,J250CompPlan *o){return j250_comp_plan(p,o);}
int comp(const J250CompPlan *p,const float in[3][4],const J250Constants *c,float rgba[4],float uv[2]){return j250_comp_vertex(p,in,c,rgba,uv);}
int clip(const J250SwVertex v[3],J250SwVertex *o,uint32_t *n){return j250_native_clip(v,o,n);}
