/* SPDX-License-Identifier: MIT
 * Specialize a restricted, validated PS into the existing native A3xx
 * color or texture-times-color pipeline. This is NOT a native ISA compiler.
 * Fold affine color and UV expressions into vertices. A product with
 * multiple interpolated factors must remain in the pixel stage.
 */
#ifndef J250_COMPOSITOR_H
#define J250_COMPOSITOR_H
#include "j250_shader_vm.h"
/* Half-open rectangles; preserve the exact scissor union while requiring
 * the same GMEM block footprint for both pieces of one indexed list. */
static inline int j250_same_blocks(uint32_t l,uint32_t t,uint32_t r,uint32_t b,
                                   uint32_t x,uint32_t y,uint32_t endx,uint32_t endy)
{
    return (((l^x)|(t^y)|((r-1u)^(endx-1u))|((b-1u)^(endy-1u)))>>5)==0;
}
enum { J250_COMP_INVALID=0, J250_COMP_LITERAL=1, J250_COMP_VARYING=2, J250_COMP_CONSTANT=3, J250_COMP_NODE=4 };
/* Only for adjacent triangle-list ranges sharing the same API scissor.
 * The per-range rectangles are conservative geometry bounds. Require at
 * least 25% less restore/resolve area and limit extra vertex replay. */
static inline int j250_join_bounds(uint32_t l,uint32_t t,uint32_t r,uint32_t b,
                                    uint32_t x,uint32_t y,uint32_t ex,uint32_t ey)
{
    if(l>=r||t>=b||x>=ex||y>=ey)return 0;
    if(j250_same_blocks(l,t,r,b,x,y,ex,ey))return 1;
    uint32_t a=(r-l)*(b-t),c=(ex-x)*(ey-y);
    uint32_t w=(r>ex?r:ex)-(l<x?l:x),h=(b>ey?b:ey)-(t<y?t:y);
    return 4u*w*h<=3u*(a+c)&&w*h<=2u*(a<c?a:c);
}
typedef struct { uint32_t kind,index,row,lane,bits; } J250CompAtom;
/* sample: 0=none, 1..4=RGBA lane. Atom is the multiplier if sampled. */
typedef struct { J250CompAtom atom; uint32_t sample; } J250CompExpr;
#define J250_COMP_NODES 24u
typedef struct { J250CompAtom a,b,c; uint32_t op; } J250CompNode;
typedef struct {
    uint32_t textured,count,rgb_only;
    J250CompAtom color[4],uv[2];
    J250CompNode nodes[J250_COMP_NODES];
} J250CompPlan;
static inline int j250_comp_varying(J250CompAtom a)
{return a.kind==J250_COMP_VARYING||(a.kind==J250_COMP_NODE&&a.row);}
static inline J250CompAtom j250_comp_op(J250CompPlan *plan,uint32_t op,J250CompAtom a,J250CompAtom b,J250CompAtom c)
{
    J250CompAtom invalid={0};
    if(plan->count>=J250_COMP_NODES||!a.kind||!b.kind||!c.kind)return invalid;
    if(op!=0&&j250_comp_varying(a)&&j250_comp_varying(b))return invalid;
    uint32_t id=plan->count++;
    plan->nodes[id]=(J250CompNode){a,b,c,op};
    return (J250CompAtom){J250_COMP_NODE,id,j250_comp_varying(a)||j250_comp_varying(b)||j250_comp_varying(c),0,0};
}
static inline J250CompAtom j250_comp_literal(float value)
{
    J250CompAtom a={J250_COMP_LITERAL,0,0,0,0};a.bits=j250_bits(value);return a;
}
static inline J250CompExpr j250_comp_read(const J250Program *p,const J250Operand *o,
                                          const J250CompExpr tmp[J250_VM_TEMPS][4],uint32_t channel)
{
    J250CompExpr e={0};uint32_t lane=(o->swizzle>>(2u*channel))&3u;
    if(o->mod)return e;
    switch(o->type){
    case 0:if(o->index<J250_VM_TEMPS)e=tmp[o->index][lane];break;
    case 1:if(o->index>=1u&&o->index<3u&&(p->inputs[o->index]&(1u<<lane))){
        e.atom.kind=J250_COMP_VARYING;e.atom.index=o->index;e.atom.lane=lane;}break;
    case 4:e.atom.kind=J250_COMP_LITERAL;e.atom.bits=o->literal[lane];break;
    case 8:if(o->index<J250_VM_CB&&o->row<p->cb_rows[o->index]){
        e.atom.kind=J250_COMP_CONSTANT;e.atom.index=o->index;e.atom.row=o->row;e.atom.lane=lane;}break;
    default:break;
    }
    return e;
}
static inline int j250_comp_one(const J250CompAtom *a)
{return a->kind==J250_COMP_LITERAL&&a->bits==0x3f800000u;}
static inline int j250_comp_plan(const J250Program *p,J250CompPlan *plan)
{
    J250CompExpr tmp[J250_VM_TEMPS][4]={0},out[4]={0};J250CompPlan *result=plan;
    memset(plan,0,sizeof(*plan));
    if(p->stage!=2||p->count>J250_VM_INS||p->outputs[0]!=15u)return 0;
    for(uint32_t i=0;i<p->count;i++){
        const J250Instruction *s=&p->ins[i];const J250Operand *d=&s->a[0];
        J250CompExpr v[4]={0};
        if(s->op==58u)continue; /* NOP */
        if(s->sat||!d->mask||(d->mask&~15u)||
           (d->type==0u?d->index>=J250_VM_TEMPS:d->type!=2u||d->index))return 0;
        if(s->op==69u){
            if(result->textured||s->sources!=1u)return 0;
            for(uint32_t j=0;j<2;j++){
                J250CompExpr q=j250_comp_read(p,&s->a[1],tmp,j);
                if(!q.atom.kind||q.sample)return 0;
                result->uv[j]=q.atom;
            }
            result->textured=1;
            for(uint32_t j=0;j<4;j++){
                v[j].sample=1u+((s->a[2].swizzle>>(2u*j))&3u);
                v[j].atom=j250_comp_literal(1.f);
            }
        }else if(s->op==54u&&s->sources==1u){
            for(uint32_t j=0;j<4;j++)v[j]=j250_comp_read(p,&s->a[1],tmp,j);
        }else if(((s->op==56u||s->op==0u)&&s->sources==2u)||(s->op==50u&&s->sources==3u)){
            for(uint32_t j=0;j<4;j++)if(d->mask&(1u<<j)){
                J250CompExpr a=j250_comp_read(p,&s->a[1],tmp,j),b=j250_comp_read(p,&s->a[2],tmp,j);
                J250CompExpr c={0};c.atom=j250_comp_literal(0.f);
                if(s->op==50u)c=j250_comp_read(p,&s->a[3],tmp,j);
                if(!a.atom.kind||!b.atom.kind||!c.atom.kind||c.sample||(a.sample&&b.sample))return 0;
                if(a.sample||b.sample){
                    if(s->op!=56u)return 0;
                    if(!a.sample){J250CompExpr swap=a;a=b;b=swap;}
                    v[j].sample=a.sample;
                    v[j].atom=j250_comp_one(&a.atom)?b.atom:j250_comp_op(plan,56,a.atom,b.atom,c.atom);
                }else v[j].atom=j250_comp_op(plan,s->op,a.atom,b.atom,c.atom);
            }
        }else return 0;
        for(uint32_t j=0;j<4;j++)if(d->mask&(1u<<j)){
            if(!v[j].atom.kind)return 0;
            if(d->type==0u)tmp[d->index][j]=v[j];else out[j]=v[j];
        }
    }
    /* A DWM atlas can hold unrelated data in A. Select the RGBX sampler
     * only if RGB uses the original lanes and W has no sample dependency. */
#if defined(J250_RT_TRIAL) || defined(J250_TEST_RGB_ONLY)
    result->rgb_only=result->textured&&!out[3].sample;
#endif
    for(uint32_t j=0;j<4;j++){
        uint32_t expected=result->textured&&!(j==3&&result->rgb_only)?j+1u:0u;
        if(!out[j].atom.kind||out[j].sample!=expected)return 0;
        result->color[j]=out[j].atom;
    }
    return 1;
}
/* The plan proves that any sample in output W is exactly sample.W.
 * A varying or computed opacity must still go through GMEM blending. */
static inline int j250_comp_opaque(const J250CompPlan *plan,int sample_has_one_alpha)
{
    return (!plan->textured||sample_has_one_alpha)&&j250_comp_one(&plan->color[3]);
}
static inline int j250_comp_eval(const J250CompAtom *a,const float in[3][4],const J250Constants *cb,const float *values,uint32_t count,float *out)
{
    uint32_t b=0;
    switch(a->kind){
    case J250_COMP_NODE:if(a->index>=count)return 0;*out=values[a->index];return 1;
    case J250_COMP_LITERAL:b=a->bits;break;
    case J250_COMP_VARYING:if(a->index<1u||a->index>=3u||a->lane>=4u)return 0;
        b=j250_bits(in[a->index][a->lane]);break;
    case J250_COMP_CONSTANT:{
        if(a->index>=J250_VM_CB||a->row>=4096u||a->lane>=4u)return 0;
        uint32_t off=a->row*16u+a->lane*4u;
        if(cb&&cb[a->index].data&&cb[a->index].bytes>=16u*(a->row+1u))
            memcpy(&b,(const unsigned char*)cb[a->index].data+off,4);
        break;
    }
    default:return 0;
    }
    *out=j250_float(b);return j250_finite(*out);
}
static inline int j250_comp_vertex(const J250CompPlan *p,const float in[3][4],const J250Constants *cb,float color[4],float uv[2])
{
    float values[J250_COMP_NODES];
    if(p->count>J250_COMP_NODES)return 0;
    for(uint32_t i=0;i<p->count;i++){
        const J250CompNode *node=&p->nodes[i];float a,b,c;
        if(!j250_comp_eval(&node->a,in,cb,values,i,&a)||
           !j250_comp_eval(&node->b,in,cb,values,i,&b)||
           !j250_comp_eval(&node->c,in,cb,values,i,&c))return 0;
        values[i]=node->op==0?a+b:node->op==56?a*b:a*b+c;
        if(!j250_finite(values[i]))return 0;
    }
    for(uint32_t j=0;j<4;j++)if(!j250_comp_eval(&p->color[j],in,cb,values,p->count,&color[j]))return 0;
    if(p->textured)for(uint32_t j=0;j<2;j++)if(!j250_comp_eval(&p->uv[j],in,cb,values,p->count,&uv[j]))return 0;
    return 1;
}
#endif
