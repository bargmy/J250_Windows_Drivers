/* SPDX-License-Identifier: MIT
 * Bounded software evaluator for a deliberately restricted SM4/SM5 token stream.
 * No application shader code is sent to the kernel. See DEV19-HANDOFF.md.
 */
#ifndef J250_SHADER_VM_H
#define J250_SHADER_VM_H
#include <stdint.h>
#include <string.h>
#define J250_VM_INS 512u
#define J250_VM_TEMPS 32u
#define J250_VM_CB 14u
#define J250_VM_IO 16u
#define J250_VM_WORDS 4096u
#define J250_VM_FLOW_DEPTH 32u
#define J250_VM_STEPS 4096u
/* Execute results: success, fragment discarded, bounded execution fault. */
#define J250_VM_OK 1
#define J250_VM_DISCARD 0
#define J250_VM_FAULT (-1)

typedef struct { uint32_t type, index, row, swizzle, mask, mod, literal[4]; } J250Operand;
typedef struct { uint32_t op, sat, sources, jump, nonzero; J250Operand a[6]; uint32_t tex_slot, samp_slot, tex_dim; } J250Instruction;
typedef struct {
    uint32_t count, stage, inputs[J250_VM_IO], outputs[J250_VM_IO];
    uint8_t interp[J250_VM_IO], res_dim[16];
    uint32_t position_reg, output_depth, sampled, resource_slot, sampler_slot;
    uint32_t resource_mask, sampler_mask, cb_rows[J250_VM_CB], gather, vertex_id, instance_id;
    J250Instruction ins[J250_VM_INS];
} J250Program;
typedef struct { const void *data; uint32_t bytes; } J250Constants;
typedef void (*J250SampleFn)(const void *ctx,const J250Instruction *ins,float u,float v,float w,float rgba[4]);
/* Freestanding builds disable recognition of ordinary memcpy calls. */
#if defined(__clang__) || defined(__GNUC__)
#define J250_VM_COPY __builtin_memcpy
#else
#define J250_VM_COPY memcpy
#endif
static inline float j250_float(uint32_t v) { float f; J250_VM_COPY(&f,&v,4); return f; }
static inline uint32_t j250_bits(float v) { uint32_t b; J250_VM_COPY(&b,&v,4); return b; }
static inline int j250_finite(float v) { return (j250_bits(v)&0x7f800000u)!=0x7f800000u; }
static inline float j250_sat(float v) { return !(v>0.f)?0.f:v>=1.f?1.f:v; }
static inline float j250_abs(float v) { return j250_float(j250_bits(v)&0x7fffffffu); }
/* For a CB operand the otherwise unused literal fields hold the relative
 * register kind (1=temp, 2=input), index and component. Never recurse. */
static inline int j250_operand(J250Operand *o,const uint32_t **p,const uint32_t *end,int dest)
{
    if(*p==end)return 0;
    uint32_t t=*(*p)++, n=t&3u, sel=(t>>2)&3u, dims=(t>>20)&3u;
    memset(o,0,sizeof(*o));o->type=(t>>12)&255u;
    uint32_t rel=(t>>25)&7u;
    if((t&0x71c00000u)||(rel&&((o->type!=8u&&o->type!=3u)||(rel!=2u&&rel!=3u))))return 0;
    if(t&0x80000000u){
        if(*p==end)return 0;
        uint32_t ext=*(*p)++;
        if((ext&0x1c000u)==0x4000u||(ext&0x1c000u)==0x8000u)ext&=~0x1c000u;
        if((ext&~0x00003fc0u)!=1u || ((ext>>6)&255u)>3u)return 0;
        o->mod=(ext>>6)&255u;
        if(dest&&o->mod)return 0;
    }
    if(o->type==4u){
        if(dest||dims||(n!=1u&&n!=2u)||sel||(t&0xff0u))return 0;
        uint32_t k=n==1u?1u:4u;
        if((size_t)(end-*p)<k)return 0;
        for(uint32_t i=0;i<4;i++)o->literal[i]=(*p)[k==1u?0u:i];
        *p+=k;o->swizzle=k==1u?0u:0xe4u;return 1;
    }
    if(o->type==13u){ /* D3D10_SB_OPERAND_TYPE_NULL */
        if(!dest||dims||sel||(t&0xff0u))return 0;
        return 1;
    }
    if(o->type==12u){ /* D3D10_SB_OPERAND_TYPE_OUTPUT_DEPTH */
        if(!dest||dims||n!=1u||sel||(t&0xff0u))return 0;
        o->mask=1u;return 1;
    }
    if(n!=2u||(o->type>3u&&o->type!=8u))return 0;
    if(dims!=(o->type>=3u?2u:1u)||(size_t)(end-*p)<dims)return 0;
    o->index=*(*p)++;if(dims==2u&&rel!=2u)o->row=*(*p)++;
    if(rel){
        if(end-*p<2)return 0;
        uint32_t addr=*(*p)++;
        if((addr&~0x1030u)!=0x0010000au)return 0;
        o->literal[0]=1u+((addr>>12)&1u);
        o->literal[1]=*(*p)++;
        o->literal[2]=(addr>>4)&3u;
    }
    if(o->type==0u&&o->index>=J250_VM_TEMPS)return 0;
    if((o->type==1u||o->type==2u)&&o->index>=J250_VM_IO)return 0;
    if(o->type==8u&&(o->index>=J250_VM_CB||(!rel&&o->row>=4096u)))return 0;
    if(dest){
        if((o->type!=0u&&o->type!=2u&&o->type!=3u)||sel||!(o->mask=(t>>4)&15u)||(t&0xf00u))return 0;
    }else{
        if(o->type==2u)return 0;
        if(sel==1u)o->swizzle=(t>>4)&255u;
        else if(sel==2u&&!(t&0xfc0u))o->swizzle=((t>>4)&3u)*0x55u;
        else return 0;
    }
    return 1;
}
/* Opcode numbering follows the public Microsoft tokenized-program format. */
static inline uint32_t j250_dests(uint32_t op)
{
    switch(op){
    case 38:case 77:case 78:case 81:return 2;
    default:return 1;
    }
}
static inline uint32_t j250_sources(uint32_t op)
{
    switch(op){
    case 11:case 12:case 25:case 26:case 27:case 28:case 40:case 43:case 47:
    case 54:case 59:case 64:case 65:case 66:case 67:case 68:case 75:case 77:case 86:return 1;
    case 0:case 1:case 14:case 15:case 16:case 17:case 24:case 29:case 30:
    case 32:case 33:case 34:case 36:case 37:case 38:case 39:case 41:case 42:case 49:
    case 51:case 52:case 56:case 57:case 60:case 78:case 79:case 80:case 81:
    case 83:case 84:case 85:case 87:return 2;
    case 35:case 50:case 55:case 82:return 3;default:return 0;}
}
static inline int j250_integer_inputs(uint32_t op)
{
    return op==1u||op==30u||(op>=32u&&op<=43u)||op==59u||op==60u||
           (op>=78u&&op<=87u);
}
static inline int j250_mask_result(uint32_t op)
{
    return (j250_integer_inputs(op)&&op!=43u&&op!=86u)||op==24u||op==27u||op==28u||op==29u||op==49u||op==57u;
}
static inline int j250_signed_less(uint32_t a,uint32_t b){return (a^0x80000000u)<(b^0x80000000u);}
static inline int32_t j250_signed(uint32_t a){int32_t v;memcpy(&v,&a,4);return v;}
static inline uint32_t j250_asr(uint32_t a,uint32_t b)
{
    b&=31u;return b?((a>>b)|((a&0x80000000u)?(~0u<<(32u-b)):0u)):a;
}
static inline int j250_flow_cond(uint32_t op)
{return op==3u||op==8u||op==13u||op==31u||op==63u;}
static inline int j250_flow_op(uint32_t op)
{return j250_flow_cond(op)||op==2u||op==7u||op==18u||op==21u||op==22u||op==48u||op==58u||op==62u;}
static inline int j250_tex_op(uint32_t op)
{return op==45u||(op>=69u&&op<=74u);}
/* SM4/SM5 tokenized shader parser and validator. */
static inline int j250_program_trace(J250Program *p,const uint32_t *code,uint32_t words,uint32_t stage,uint32_t *opcode)
{
    if(opcode)*opcode=1023u;
    uint32_t temps=0, written[J250_VM_IO]={0}, written_depth=0, position=0, seen_temps=0, res_seen=0, samp_seen=0;
    uint32_t stack[J250_VM_FLOW_DEPTH], depth=0,unsized=0,arrays[16]={0},used=0;
    memset(p,0,sizeof(*p));
    if(!code||words<3||words>J250_VM_WORDS||code[1]!=words||stage<1||stage>2||
       (code[0]>>16)!=(stage==1?1u:0u)||((code[0]&0xffffu)!=0x40u&&(code[0]&0xffffu)!=0x41u&&(code[0]&0xffffu)!=0x50u))return 0;
    p->stage=stage;
    if(stage==2u)p->position_reg=J250_VM_IO; /* PS may not consume SV_Position. */
    for(uint32_t i=2;i<words;){
        uint32_t t=code[i], op=t&2047u, len=(t>>24)&127u;
        if(opcode)*opcode=op<1023u?op:1022u;
        if(!len||len>words-i||((t&0x80000000u)&&!j250_tex_op(op)))return 0;
        const uint32_t *a=code+i+1,*end=code+i+len;
        if(op==62u&&i+len==words){
            if(len!=1||t!=0x0100003eu||depth)return 0;
            if(stage==1u&&!position)return 0;
            for(uint32_t r=0;r<J250_VM_IO;r++){
                if((stage==2u&&r==0u&&!p->output_depth&&written[0]!=15u))return 0;
                if(p->outputs[r]&&(written[r]&p->outputs[r])!=p->outputs[r])return 0;
            }
            if(p->output_depth&&!written_depth)return 0;
            /* Size zero is an unbounded declaration. Only immediate row
             * operands reach here; size TGSI to the actual static span. */
            if(unsized){
                for(uint32_t c=0;c<J250_VM_CB;c++)if(unsized&(1u<<c))p->cb_rows[c]=0;
                for(uint32_t k=0;k<p->count;k++)for(uint32_t j=0;j<6;j++){
                    const J250Operand *o=&p->ins[k].a[j];
                    if(o->type==8u&&(unsized&(1u<<o->index))&&p->cb_rows[o->index]<=o->row)
                        p->cb_rows[o->index]=o->row+1;
                }
            }
            return 1;
        }
        if(op==53u){i+=len;continue;} /* CUSTOMDATA */
        if(op>=88u&&op<=106u){
            if(p->count)return 0;
            if(op==88u){
                uint32_t dim=(t>>11)&31u;
                if(len!=4||a[0]!=0x00107000u||a[1]>=128u||a[2]!=0x5555u||
                   (dim!=3u&&dim!=4u&&dim!=5u))return 0;
                res_seen=1u;if(a[1]<16u){p->resource_mask|=1u<<a[1];p->res_dim[a[1]]=(uint8_t)dim;}
                p->resource_slot=a[1];
            }else if(op==90u){
                if(len!=3||t!=0x0300005au||a[0]!=0x00106000u||a[1]>=16u)return 0;
                samp_seen=1u;p->sampler_mask|=1u<<a[1];p->sampler_slot=a[1];
            }else if(op==106u){if(len!=1||(t&0x00fff800u)&~0x10800u)return 0;}
            else if(op==104u){if(len!=2||seen_temps||*a>J250_VM_TEMPS-used||(t&0x00fff800u))return 0;temps=*a;seen_temps=1;}
            else if(op==105u){
                if(stage!=1||len!=4||a[0]>=16||arrays[a[0]]||!a[1]||
                   a[1]>J250_VM_TEMPS-used-temps||!a[2]||a[2]>4)return 0;
                used+=a[1];
                arrays[a[0]]=((J250_VM_TEMPS-used)<<8)|a[1];
                p->gather=1;
            }else if(op==96u){
                if(stage!=1||len!=4||(a[0]&~0x30u)!=0x101002u||!(a[0]&0x30u)||
                   a[1]>=J250_VM_IO||p->inputs[a[1]]||(a[2]!=6&&a[2]!=8))return 0;
                p->inputs[a[1]]=(a[0]>>4)&15u;
                if(a[2]==6)p->vertex_id|=1u<<a[1];else p->instance_id|=1u<<a[1];
                p->gather=1;
            }else if(op==89u){
                /* Bit 11 is the access-pattern hint, not a reserved bit. */
                if(len!=4||(t&0x00fff000u)||((a[0]>>12)&255u)!=8u||((a[0]>>20)&3u)!=2u||
                   (a[0]&0xffc00000u)||a[1]>=J250_VM_CB||a[2]>4096u||p->cb_rows[a[1]])return 0;
                if(!a[2])unsized|=1u<<a[1];
                p->cb_rows[a[1]]=a[2]?a[2]:4096u;
            }else if(op==91u){
                /* DCL_INDEX_RANGE: allow safely without failing */
                if(len<3)return 0;
            }else{
                int in=op==95u||op==97u||op==98u||op==100u, out=op==101u||op==103u;
                if(!in&&!out)return 0;
                if(len<2)return 0;
                if(out&&((a[0]>>12)&255u)==12u&&!(a[0]&0x00300ff0u)){
                    if(stage!=2u||len!=2)return 0;
                    p->output_depth=1u;i+=len;continue;
                }
                uint32_t expect_len=(op==97u||op==100u||op==103u)?4u:3u;
                /* Minimum precision is a lower bound. Use full precision. */
                uint32_t decl[3];
                if(len==expect_len+1 && (a[0]&0x80000000u) &&
                   (a[1]==0x4001u || a[1]==0x8001u)){
                    decl[0]=a[0]&0x7fffffffu;decl[1]=a[2];
                    if(expect_len==4)decl[2]=a[3];
                    a=decl;expect_len++;
                }
                if(len!=expect_len||(a[0]&0xffffff0fu)!=(in?0x00101002u:0x00102002u)||
                   (a[0]&0xf00u)||!(a[0]&0xf0u)||a[1]>=J250_VM_IO)return 0;
                if(in){
                    uint32_t interp=(t>>11)&15u;
                    if(stage==1&&(op!=95u||(t&0x00fff800u)))return 0;
                    if(stage==2&&((op!=98u&&op!=100u)||interp<1u||interp>5u))return 0;
                    if(op==100u&&a[2]==1u)p->position_reg=a[1];
                    uint32_t mask=(a[0]>>4)&15u;
                    if(((p->vertex_id|p->instance_id)>>a[1])&1u)return 0;
                    if(p->inputs[a[1]] && (p->interp[a[1]]!=interp || (p->inputs[a[1]]&mask)))return 0;
                    p->inputs[a[1]]|=mask;
                    p->interp[a[1]]=(uint8_t)interp;
                }else{
                    if(t&0x00fff800u)return 0;
                    if(op==103u){if(stage!=1||a[2]!=1u)return 0;position=1;p->position_reg=a[1];}
                    else if(stage==2&&a[1]>=4u)return 0;
                    uint32_t mask=(a[0]>>4)&15u;
                    if(p->outputs[a[1]] && ((p->outputs[a[1]]&mask)||op==103u||(position&&p->position_reg==a[1])))return 0;
                    p->outputs[a[1]]|=mask;
                }
            }
        }else if(j250_tex_op(op)){
            if(p->count==J250_VM_INS||!res_seen)return 0;
            if(op!=45u&&!samp_seen)return 0;
            if(t&0x80000000u){
                if(end-a<2||a[0]!=0x800000c2u||a[1]!=0x00155543u)return 0;
                a+=2;
            }
            J250Instruction *s=&p->ins[p->count++];s->op=op;s->sat=!!(t&0x2000u);
            /* dst, coord */
            for(uint32_t j=0;j<2;j++){
                J250Operand *o=&s->a[j];if(!j250_operand(o,&a,end,j==0))return 0;
                if(o->type==3u||(o->type==0u&&o->index>=temps))return 0;
                if(o->type==1u&&!p->inputs[o->index])return 0;
                if(o->type==8u&&(o->literal[0]||o->row>=p->cb_rows[o->index]))return 0;
                if(o->type==2u){if(o->mask&~p->outputs[o->index])return 0;written[o->index]|=o->mask;}
            }
            if(op==45u){
                /* ld dst, coord, t# */
                if(end-a!=2||(a[0]&~0xff0u)!=0x00107006u||a[1]>=128u||
                   (a[1]<16u?!(p->resource_mask&(1u<<a[1])):(a[1]!=p->resource_slot)))return 0;
                s->tex_slot=a[1];s->a[2].swizzle=(a[0]>>4)&255u;s->sources=1;
                s->tex_dim=(a[1]<16u)?p->res_dim[a[1]]:3u;
                p->sampled=1;i+=len;continue;
            }
            if(end-a<4||(a[0]&~0xff0u)!=0x00107006u||a[1]>=128u||
               (a[1]<16u?!(p->resource_mask&(1u<<a[1])):(a[1]!=p->resource_slot))||
               a[2]!=0x00106000u||a[3]>=16u||!(p->sampler_mask&(1u<<a[3])))return 0;
            s->tex_slot=a[1];s->samp_slot=a[3];s->tex_dim=(a[1]<16u)?p->res_dim[a[1]]:2u;
            s->a[2].swizzle=(a[0]>>4)&255u;a+=4;
            uint32_t extra=(op==69u)?0u:(op==73u)?2u:1u;
            s->sources=1u+extra;
            for(uint32_t e=0;e<extra;e++){
                J250Operand *o=&s->a[3u+e];if(!j250_operand(o,&a,end,0))return 0;
                if(o->type==3u||(o->type==0u&&o->index>=temps))return 0;
                if(o->type==1u&&!p->inputs[o->index])return 0;
                if(o->type==8u&&(o->literal[0]||o->row>=p->cb_rows[o->index]))return 0;
            }
            if(a!=end)return 0;
            p->sampled=1;
        }else if(j250_flow_op(op)){
            uint32_t cond=j250_flow_cond(op),at=p->count;
            if(at==J250_VM_INS||(t&0x00fff800u&~(cond?0x40000u:0u)))return 0;
            J250Instruction *s=&p->ins[p->count++];s->op=op;s->nonzero=!!(t&0x40000u);
            if(cond){
                J250Operand *o=&s->a[0];
                if(!j250_operand(o,&a,end,0)||o->mod||(o->swizzle%0x55u)||
                   o->type==3u||(o->type==0u&&o->index>=temps)||(o->type==1u&&!p->inputs[o->index])||
                   (o->type==8u&&(o->literal[0]||o->row>=p->cb_rows[o->index])))return 0;
            }
            if(a!=end||(op==13u&&stage!=2u))return 0;
            if(op==31u||op==48u){
                if(depth==J250_VM_FLOW_DEPTH)return 0;
                stack[depth++]=at;
            }else if(op==18u){
                if(!depth||p->ins[stack[depth-1]].op!=31u)return 0;
                p->ins[stack[depth-1]].jump=at+1u;stack[depth-1]=at;
            }else if(op==21u){
                if(!depth)return 0;
                uint32_t start=stack[--depth],begin=p->ins[start].op;
                if(begin!=31u&&begin!=18u)return 0;
                p->ins[start].jump=at+1u;
            }else if(op==22u){
                if(!depth)return 0;
                uint32_t start=stack[--depth];if(p->ins[start].op!=48u)return 0;
                s->jump=start+1u;
                /* Only unresolved breaks belonging to this loop are patched. */
                for(uint32_t j=start+1u;j<at;j++){
                    J250Instruction *b=&p->ins[j];
                    if((b->op==2u||b->op==3u)&&b->jump==start)b->jump=at+1u;
                }
            }else if(op==2u||op==3u||op==7u||op==8u){
                uint32_t n=depth;while(n&&p->ins[stack[n-1]].op!=48u)n--;
                if(!n)return 0;
                uint32_t loop=stack[n-1];s->jump=(op==7u||op==8u)?loop+1u:loop;
            }
        }else{
            uint32_t dcnt=j250_dests(op), n=j250_sources(op);
            if(!n||p->count==J250_VM_INS||(t&0x00ffd800u)||((t&0x2000u)&&j250_mask_result(op)))return 0;
            J250Instruction *s=&p->ins[p->count++];s->op=op;s->sat=!!(t&0x2000u);s->sources=n;
            for(uint32_t j=0;j<dcnt+n;j++){
                J250Operand *o=&s->a[j];int is_dst=(j<dcnt);
                if(!j250_operand(o,&a,end,is_dst))return 0;
                if(is_dst&&o->type==13u&&dcnt<2u)return 0;
                if(!is_dst&&o->mod&&(j250_integer_inputs(op)||(op==55u&&j==dcnt))){
                    if(o->mod!=1u||!((op>=30u&&op<=43u)||op==82u))return 0;
                    o->mod=4u; /* integer negate, not a floating-point sign flip */
                }
                if(o->type==0u&&o->index>=temps)return 0;
                if(o->type==1u&&!p->inputs[o->index])return 0;
                if(o->type==3u||o->type==8u){
                    if(o->type==3u){
                        if(o->index>=16||!arrays[o->index]||(is_dst&&o->literal[0]))return 0;
                        uint32_t info=arrays[o->index];
                        o->index=info>>8;o->literal[3]=info&255u;
                        if(!o->literal[0]&&o->row>=o->literal[3])return 0;
                        if(is_dst){o->type=0;o->index+=o->row;continue;}
                    }else if(!p->cb_rows[o->index])return 0;
                    if(o->literal[0]){
                        uint32_t r=o->literal[1];
                        if(stage!=1)return 0;
                        if(o->literal[0]==1u?r>=temps:
                           (r>=J250_VM_IO||!(p->inputs[r]&(1u<<o->literal[2]))))return 0;
                        p->gather=1;
                        if(o->type==8u){
                            o->literal[3]=p->cb_rows[o->index];
                            unsized&=~(1u<<o->index);
                        }
                    }else if(o->type==8u&&o->row>=p->cb_rows[o->index])return 0;
                }
                if(o->type==12u){if(stage!=2u||!p->output_depth)return 0;written_depth=1u;}
                if(o->type==2u){if(o->mask&~p->outputs[o->index])return 0;written[o->index]|=o->mask;}
            }
            if(a!=end)return 0;
        }
        i+=len;
    }
    return 0;
}
static inline int j250_program(J250Program *p,const uint32_t *code,uint32_t words,uint32_t stage)
{return j250_program_trace(p,code,words,stage,NULL);}
static inline void j250_read_operand(const J250Operand *a,const float tmp[J250_VM_TEMPS][4],const float in[][4],const J250Constants *cb,float out[4])
{
    uint32_t bits[4]={0,0,0,0};
    switch(a->type){
    case 0:J250_VM_COPY(bits,tmp[a->index],16);break;
    case 1:J250_VM_COPY(bits,in[a->index],16);break;
    case 4:J250_VM_COPY(bits,a->literal,16);break;
    case 3:case 8:{
        uint32_t row=a->row;
        if(a->literal[0]){
            const float *reg=a->literal[0]==1u?tmp[a->literal[1]]:in[a->literal[1]];
            row+=j250_bits(reg[a->literal[2]]);
        }
        if(a->type==3u){
            if(row<a->literal[3])J250_VM_COPY(bits,tmp[a->index+row],16);
        }else if((!a->literal[0]||row<a->literal[3])&&cb&&cb[a->index].data&&row<cb[a->index].bytes/16u)
            J250_VM_COPY(bits,(const unsigned char*)cb[a->index].data+16u*row,16);
        break;
    }
    }
    for(uint32_t j=0;j<4;j++){
        uint32_t b=bits[(a->swizzle>>(2u*j))&3u];
        if(a->mod&2u)b&=0x7fffffffu;
        if(a->mod&1u)b^=0x80000000u;
        if(a->mod==4u)b=0u-b;
        out[j]=j250_float(b);
    }
}
/* Evaluate only the dependencies of SV_Position. Extra varying outputs
 * need not fit the three-register software pixel pipeline. */
static inline int j250_position_plan(const J250Program *p,uint16_t *plan)
{
    uint32_t live=0,mask=0,n=0;
    if(p->gather||p->stage!=1||p->position_reg>=J250_VM_IO||p->outputs[p->position_reg]!=15u)return 0;
    for(uint32_t i=p->count;i;){
        const J250Instruction *s=&p->ins[--i];
        if(s->op==62u&&i+1==p->count)continue;
        if(j250_flow_op(s->op))return 0;
        const J250Operand *dst=s->a;
        if(dst->type==2u){
            if(dst->index!=p->position_reg)continue;
            mask|=dst->mask;
        }else if(dst->type==0u){
            if(!(live&(1u<<dst->index)))continue;
            if(dst->mask==15u)live&=~(1u<<dst->index);
        }else return 0;
        switch(s->op){
        case 0:case 15:case 16:case 17:case 50:case 54:case 56:break;
        default:return 0;
        }
        for(uint32_t k=1;k<=s->sources;k++){
            const J250Operand *a=&s->a[k];
            if(a->type==0u)live|=1u<<a->index;
            else if(a->type==1u){if(a->index>=3)return 0;}
            else if(a->type!=4u&&a->type!=8u)return 0;
        }
        plan[n++]=(uint16_t)i;
    }
    return mask==15u?(int)n:0;
}
static inline void j250_position(const J250Program *p,const uint16_t *plan,uint32_t n,
                                 const float in[3][4],const J250Constants *cb,float pos[4])
{
    float tmp[J250_VM_TEMPS][4]={{0}};
    while(n){
        const J250Instruction *s=&p->ins[plan[--n]];
        float x[3][4],dot=0;
        for(uint32_t k=0;k<s->sources;k++)j250_read_operand(&s->a[k+1],tmp,in,cb,x[k]);
        if(s->op>=15&&s->op<=17)for(uint32_t j=0;j<s->op-13;j++)dot+=x[0][j]*x[1][j];
        float *dst=s->a[0].type==0?tmp[s->a[0].index]:pos;
        for(uint32_t j=0;j<4;j++)if(s->a[0].mask&(1u<<j)){
            float v=s->op==54?x[0][j]:s->op==0?x[0][j]+x[1][j]:
                    s->op==56?x[0][j]*x[1][j]:s->op==50?x[0][j]*x[1][j]+x[2][j]:dot;
            dst[j]=s->sat?j250_sat(v):v;
        }
    }
}
/* Freestanding SM4 log2/exp2. Reduce to [1,2) and [-.5,.5] respectively
 * so the short series do not depend on a phone CRT or unsafe float casts. */
static inline float j250_log2(float a)
{
    uint32_t bits=j250_bits(a);
    if(!(bits&0x7fffffffu))return j250_float(0xff800000u);
    if(bits>>31)return j250_float(0x7fc00000u);
    if(!j250_finite(a))return a;
    int exp=0;
    if(bits<0x800000u){bits=j250_bits(a*16777216.f);exp=-24;}
    exp+=(int)(bits>>23)-127;
    float m=j250_float((bits&0x7fffffu)|0x3f800000u);
    if(m>1.41421356f){m*=.5f;exp++;}
    float x=(m-1.f)/(m+1.f),xx=x*x;
    return (float)exp+2.88539008f*x*(1.f+xx*(1.f/3.f+xx*(.2f+xx*(1.f/7.f+xx/9.f))));
}
static inline float j250_exp2(float a)
{
    if(a!=a)return a;
    if(a>=128.f)return j250_float(0x7f800000u);
    if(a<=-150.f)return 0.f;
    int n=(int)(a+(a<0?-.5f:.5f));
    float x=(a-(float)n)*.69314718056f;
    float y=1.f+x*(1.f+x*(.5f+x*(1.f/6.f+x*(1.f/24.f+x*(1.f/120.f+x*(1.f/720.f+x/5040.f))))));
    if(n==128){n--;y*=2.f;}
    if(n< -126){n+=24;y*=1.f/16777216.f;}
    return y*j250_float((uint32_t)(n+127)<<23);
}
static inline int j250_execute_regs(const J250Program *p,const float in[][4],const J250Constants *cb,float out[][4],J250SampleFn sample,const void *ctx,uint32_t regs)
{
    float tmp[J250_VM_TEMPS][4]={{0}};
    for(uint32_t k=regs;k<J250_VM_IO;k++)if(p->inputs[k]||p->outputs[k])return J250_VM_FAULT;
    if(p->output_depth)return J250_VM_FAULT;
    memset(out,0,regs*16u);
    uint32_t i=0,steps=0;
    while(i<p->count){
        if(++steps>J250_VM_STEPS)return J250_VM_FAULT;
        const J250Instruction *s=&p->ins[i++];float x[3][4]={{0}}, result[4];
        if(j250_flow_op(s->op)){
            int test=1;
            if(j250_flow_cond(s->op)){
                j250_read_operand(&s->a[0],tmp,in,cb,x[0]);
                test=(j250_bits(x[0][0])!=0u)==s->nonzero;
            }
            switch(s->op){
            case 58:break;
            case 31:if(!test)i=s->jump;break;
            case 18:case 22:case 2:case 7:i=s->jump;break;
            case 3:case 8:if(test)i=s->jump;break;
            case 62:return J250_VM_OK;
            case 63:if(test)return J250_VM_OK;break;
            case 13:if(test)return J250_VM_DISCARD;break;
            default:break;
            }
            continue;
        }
        if(s->op==38u||s->op==81u||s->op==78u){
            /* Both sources must be read before either destination changes. */
            for(uint32_t q=0;q<2;q++)j250_read_operand(&s->a[q+2],tmp,in,cb,x[q]);
            for(uint32_t j=0;j<4;j++){
                uint32_t a=j250_bits(x[0][j]),b=j250_bits(x[1][j]),v[2];
                if(s->op==78u){
                    /* The WP8.1 UMD has no CRT __rt_udiv import. */
                    v[0]=0;v[1]=a;
                    if(!b)v[0]=v[1]=UINT32_MAX;
                    else for(unsigned k=32;k--;){
                        if((v[1]>>k)>=b){v[1]-=b<<k;v[0]|=1u<<k;}
                    }
                }else{
                    uint64_t product=s->op==38u?(uint64_t)((int64_t)j250_signed(a)*j250_signed(b)):(uint64_t)a*b;
                    v[0]=(uint32_t)(product>>32);v[1]=(uint32_t)product;
                }
                for(uint32_t q=0;q<2;q++){
                    const J250Operand *dst=&s->a[q];
                    if(dst->type==13u||!(dst->mask&(1u<<j)))continue;
                    (dst->type==0u?tmp:out)[dst->index][j]=j250_float(v[q]);
                }
            }
            continue;
        }
        if(s->sources>3||j250_dests(s->op)!=1)return J250_VM_FAULT;
        for(uint32_t k=0;k<s->sources;k++)j250_read_operand(&s->a[k+1],tmp,in,cb,x[k]);
        if(s->op==69u){
            if(!sample)return J250_VM_FAULT;
            float rgba[4];sample(ctx,s,x[0][0],x[0][1],x[0][2],rgba);
            float *dst=s->a[0].type==0u?tmp[s->a[0].index]:out[s->a[0].index];
            for(uint32_t j=0;j<4;j++)if(s->a[0].mask&(1u<<j)){
                float r=rgba[(s->a[2].swizzle>>(2u*j))&3u];dst[j]=s->sat?j250_sat(r):r;
            }
            continue;
        }
        float dot=0;
        if(s->op>=15u&&s->op<=17u)for(uint32_t j=0;j<s->op-13u;j++)dot+=x[0][j]*x[1][j];
        for(uint32_t j=0;j<4;j++){
            if(!(s->a[0].mask&(1u<<j)))continue;
            float a=x[0][j],b=x[1][j],c=x[2][j],r=0;
            uint32_t ua=j250_bits(a),ub=j250_bits(b),uc=j250_bits(c),bits=0;
            switch(s->op){case 0:r=a+b;break;case 14:r=a/b;break;case 15:case 16:case 17:r=dot;break;
            case 50:r=a*b+c;break;case 51:r=a<b?a:b;break;case 52:r=a>b?a:b;break;
            case 54:r=a;break;case 55:r=ua?b:c;break;case 56:r=a*b;break;
            case 43:r=(float)j250_signed(ua);break;case 86:r=(float)ua;break;
            case 25:r=j250_exp2(a);break;case 47:r=j250_log2(a);break;
            case 27:bits=!(a>=-2147483648.f)?(a==a?0x80000000u:0u):a>=2147483648.f?0x7fffffffu:(uint32_t)(int32_t)a;break;
            case 28:bits=!(a>0.f)?0u:a>=4294967296.f?UINT32_MAX:(uint32_t)a;break;
            case 26:r=j250_abs(a)<8388608.f?a-(float)(int32_t)a:0.f;if(r<0)r+=1.f;break;
            case 67:r=j250_abs(a)<8388608.f?(float)(int32_t)a:a;break;
            case 68:r=1.f/__builtin_sqrtf(a);break;
            case 75:r=__builtin_sqrtf(a);break;
            case 24:bits=a==b?UINT32_MAX:0u;break;case 29:bits=a>=b?UINT32_MAX:0u;break;
            case 49:bits=a<b?UINT32_MAX:0u;break;case 57:bits=a!=b?UINT32_MAX:0u;break;
            case 1:bits=ua&ub;break;case 30:bits=ua+ub;break;
            case 32:bits=ua==ub?UINT32_MAX:0u;break;case 33:bits=!j250_signed_less(ua,ub)?UINT32_MAX:0u;break;
            case 34:bits=j250_signed_less(ua,ub)?UINT32_MAX:0u;break;
            case 35:case 82:bits=ua*ub+uc;break;
            case 36:bits=j250_signed_less(ua,ub)?ub:ua;break;case 37:bits=j250_signed_less(ua,ub)?ua:ub;break;
            case 39:bits=ua!=ub?UINT32_MAX:0u;break;case 40:bits=0u-ua;break;
            case 41:bits=ua<<(ub&31u);break;case 42:bits=j250_asr(ua,ub);break;
            case 59:bits=~ua;break;case 60:bits=ua|ub;break;
            case 79:bits=ua<ub?UINT32_MAX:0u;break;case 80:bits=ua>=ub?UINT32_MAX:0u;break;
            case 83:bits=ua>ub?ua:ub;break;case 84:bits=ua<ub?ua:ub;break;
            case 85:bits=ua>>(ub&31u);break;case 87:bits=ua^ub;break;
            default:return J250_VM_FAULT;
            }
            if(j250_mask_result(s->op))r=j250_float(bits);
            result[j]=s->sat?j250_sat(r):r;
        }
        float *dst=s->a[0].type==0u?tmp[s->a[0].index]:out[s->a[0].index];
        for(uint32_t j=0;j<4;j++)if(s->a[0].mask&(1u<<j))dst[j]=result[j];
    }
    return J250_VM_OK;
}
static inline int j250_execute_full(const J250Program *p,const float in[3][4],const J250Constants *cb,float out[3][4],J250SampleFn sample,const void *ctx)
{return j250_execute_regs(p,in,cb,out,sample,ctx,3);}
/* Compatibility entry for existing two-register reference fixtures. */
static inline int j250_execute(const J250Program *p,const float in[2][4],const J250Constants *cb,float out[2][4])
{
    float src[3][4]={{0}},dst[3][4];memcpy(src,in,32);
    if(p->inputs[2]||p->outputs[2]||p->sampled)return J250_VM_FAULT;
    int status=j250_execute_full(p,src,cb,dst,0,0);memcpy(out,dst,32);return status;
}
#endif
