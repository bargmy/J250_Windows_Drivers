/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 J250F contributors.
 * Original bounded decoder. Token interface facts: Microsoft WDK 8.1
 * d3d9types.h and shader-token documentation. Opcode arities/version behavior
 * cross-checked with Mesa 24.3.0 Nine (see SOURCES.md). No TGSI/NIR/IR3 emitter.
 */
#include "j250_d3d9_shader.h"
#include <string.h>

enum {
    OP_NOP=0, OP_MOV=1, OP_ADD=2, OP_SUB=3, OP_MAD=4, OP_MUL=5,
    OP_RCP=6, OP_RSQ=7, OP_DP3=8, OP_DP4=9, OP_MIN=10, OP_MAX=11,
    OP_SLT=12, OP_SGE=13, OP_EXP=14, OP_LOG=15, OP_LIT=16, OP_DST=17,
    OP_LRP=18, OP_FRC=19, OP_M4X4=20, OP_M4X3=21, OP_M3X4=22,
    OP_M3X3=23, OP_M3X2=24, OP_CALL=25, OP_CALLNZ=26, OP_LOOP=27,
    OP_RET=28, OP_ENDLOOP=29, OP_LABEL=30, OP_DCL=31, OP_POW=32,
    OP_CRS=33, OP_SGN=34, OP_ABS=35, OP_NRM=36, OP_SINCOS=37,
    OP_REP=38, OP_ENDREP=39, OP_IF=40, OP_IFC=41, OP_ELSE=42,
    OP_ENDIF=43, OP_BREAK=44, OP_BREAKC=45, OP_MOVA=46, OP_DEFB=47,
    OP_DEFI=48, OP_TEXKILL=65, OP_TEX=66, OP_EXPP=78, OP_LOGP=79,
    OP_DEF=81, OP_CMP=88, OP_DP2ADD=90, OP_DSX=91, OP_DSY=92,
    OP_TEXLDD=93, OP_SETP=94, OP_TEXLDL=95, OP_BREAKP=96,
    OP_COMMENT=0xfffe, OP_END=0xffff
};
struct parser {
    const uint8_t *bytes;
    uint32_t words, cursor, end, instruction_offset;
    struct j250_d3d9_program *out;
    struct j250_d3d9_error *error;
    uint16_t opcode;
};
struct shape { uint8_t dst, src, imm; };
static enum j250_d3d9_status fail(struct parser *p,
    enum j250_d3d9_status status, uint32_t offset)
{
    p->out->count=0;
    p->out->consumed_words=0;
    if(p->error) {
        p->error->status=status; p->error->token_offset=offset;
        p->error->opcode=p->opcode; p->error->reserved=0;
    }
    return status;
}
static uint32_t word(const struct parser *p, uint32_t i)
{
    const uint8_t *q=p->bytes+(size_t)i*4u;
    return (uint32_t)q[0] | ((uint32_t)q[1]<<8) |
           ((uint32_t)q[2]<<16) | ((uint32_t)q[3]<<24);
}
static unsigned regfile(uint32_t token)
{ return ((token>>28)&7u) | ((token>>8)&24u); }
static int scalar(const struct j250_d3d9_operand *o)
{ return o->swizzle[0]==o->swizzle[1] && o->swizzle[0]==o->swizzle[2] && o->swizzle[0]==o->swizzle[3]; }
static int plain(const struct j250_d3d9_operand *o)
{ return !o->relative && !o->modifier; }
static int float_source(const struct j250_d3d9_operand *o)
{ return o->value_type==J250_D3D9_FLOAT4; }
static int condition(const struct j250_d3d9_operand *o)
{ return o->value_type==J250_D3D9_BOOL && !o->relative && (o->file==J250_D3D9_REG_BOOL || scalar(o)); }
static int shape_for(struct parser *p, struct shape *s)
{
    unsigned op=p->opcode, vs=p->out->stage==J250_D3D9_VERTEX;
    unsigned version=(unsigned)p->out->major*256u+p->out->minor;
    memset(s,0,sizeof(*s));
    switch(op) {
    case OP_NOP: break;
    case OP_MOV: case OP_RCP: case OP_RSQ: case OP_EXP: case OP_LOG:
    case OP_FRC: case OP_ABS: case OP_NRM: s->dst=1;s->src=1;break;
    case OP_ADD: case OP_SUB: case OP_MUL: case OP_DP3: case OP_DP4:
    case OP_MIN: case OP_MAX: case OP_SLT: case OP_SGE: case OP_DST:
    case OP_M4X4: case OP_M4X3: case OP_M3X4: case OP_M3X3: case OP_M3X2:
    case OP_POW: case OP_CRS: s->dst=1;s->src=2;break;
    case OP_MAD: case OP_LRP: s->dst=1;s->src=3;break;
    case OP_LIT: case OP_EXPP: case OP_LOGP: case OP_MOVA:
        if(!vs) return 0; s->dst=1;s->src=1;break;
    case OP_SGN: if(!vs) return 0;s->dst=1;s->src=3;break;
    case OP_SINCOS: s->dst=1;s->src=p->out->major==3?1:3;break;
    case OP_CALL: case OP_LABEL: if(!vs && version<0x201) return 0;s->src=1;break;
    case OP_CALLNZ: if(!vs && version<0x201) return 0;s->src=2;break;
    case OP_LOOP: if(!vs && version<0x300) return 0;s->src=2;break;
    case OP_ENDLOOP: if(!vs && version<0x300) return 0;break;
    case OP_RET: if(!vs && version<0x201) return 0;break;
    case OP_REP: case OP_IF: if(!vs && version<0x201) return 0;s->src=1;break;
    case OP_ENDREP: case OP_ELSE: case OP_ENDIF:
        if(!vs && version<0x201) return 0;break;
    case OP_IFC: case OP_BREAKC:
        if(version<0x201) return 0;s->src=2;break;
    case OP_BREAK: if(version<0x201) return 0;break;
    case OP_BREAKP: if(version<0x201) return 0;s->src=1;break;
    case OP_DCL: s->dst=1;break;
    case OP_DEF: s->dst=1;s->imm=4;break;
    case OP_DEFI: s->dst=1;s->imm=4;break;
    case OP_DEFB: s->dst=1;s->imm=1;break;
    case OP_TEXKILL: if(vs) return 0;s->dst=1;break;
    case OP_TEX: if(vs) return 0;s->dst=1;s->src=2;break;
    case OP_CMP: case OP_DP2ADD: if(vs) return 0;s->dst=1;s->src=3;break;
    case OP_DSX: case OP_DSY:
        if(vs || version<0x201) return 0;s->dst=1;s->src=1;break;
    case OP_TEXLDD:
        if(vs || version<0x201) return 0;s->dst=1;s->src=4;break;
    case OP_SETP: if(version<0x201) return 0;s->dst=1;s->src=2;break;
    case OP_TEXLDL: if(version<0x300) return 0;s->dst=1;s->src=2;break;
    default: return 0;
    }
    return 1;
}
/* Per-profile register limits here are the supported frontend envelope,
 * not adapter-reported capacities. Hardware limits belong in later lowering. */
static unsigned register_limit(const struct parser *p, unsigned file)
{
    unsigned vs=p->out->stage==J250_D3D9_VERTEX, sm3=p->out->major==3;
    switch(file) {
    case J250_D3D9_REG_TEMP: return vs || sm3 || p->out->minor ?32:12;
    case J250_D3D9_REG_INPUT: return vs?16:(sm3?10:2);
    case J250_D3D9_REG_CONST: return vs?256:(sm3?224:32);
    case J250_D3D9_REG_ADDR_TEXTURE: return vs?1:(sm3?0:8);
    case J250_D3D9_REG_RASTOUT: return vs&&!sm3?3:0;
    case J250_D3D9_REG_ATTROUT: return vs&&!sm3?2:0;
    case J250_D3D9_REG_OUTPUT: return vs?(sm3?12:8):0;
    case J250_D3D9_REG_INT: case J250_D3D9_REG_BOOL: return 16;
    case J250_D3D9_REG_COLOR: return vs?0:4;
    case J250_D3D9_REG_DEPTH: return vs?0:1;
    case J250_D3D9_REG_SAMPLER: return vs?(sm3?4:0):16;
    case J250_D3D9_REG_LOOP: return vs||sm3?1:0;
    case J250_D3D9_REG_MISC: return !vs&&sm3?2:0;
    case J250_D3D9_REG_LABEL: return 2048;
    case J250_D3D9_REG_PREDICATE: return sm3||p->out->minor?1:0;
    default: return 0;
    }
}
static enum j250_d3d9_status operand(struct parser *p,
    struct j250_d3d9_operand *o, int destination)
{
    uint32_t t,off=p->cursor;
    unsigned f,i;
    if(p->cursor>=p->end) return fail(p,J250_D3D9_TRUNCATED,off);
    t=word(p,p->cursor++);f=regfile(t);
    if(!(t&0x80000000u) || (t&0x0000c000u) || f>19)
        return fail(p,J250_D3D9_INVALID_TOKEN,off);
    memset(o,0,sizeof(*o));o->token=t;o->file=(uint8_t)f;
    o->index=(uint16_t)(t&2047u);o->relative=(uint8_t)((t>>13)&1u);
    if(f==J250_D3D9_REG_CONST2 || f==J250_D3D9_REG_CONST3 || f==J250_D3D9_REG_CONST4)
        return fail(p,J250_D3D9_UNSUPPORTED_FEATURE,off);
    if(o->index>=register_limit(p,f)) return fail(p,J250_D3D9_INVALID_OPERAND,off);
    switch(f) {
    case J250_D3D9_REG_ADDR_TEXTURE:
        o->value_type=p->out->stage==J250_D3D9_VERTEX?J250_D3D9_INT4:J250_D3D9_FLOAT4;break;
    case J250_D3D9_REG_INT: case J250_D3D9_REG_LOOP:o->value_type=J250_D3D9_INT4;break;
    case J250_D3D9_REG_BOOL: case J250_D3D9_REG_PREDICATE:o->value_type=J250_D3D9_BOOL;break;
    case J250_D3D9_REG_LABEL:o->value_type=J250_D3D9_LABEL;break;
    case J250_D3D9_REG_SAMPLER:o->value_type=J250_D3D9_SAMPLER;break;
    default:o->value_type=J250_D3D9_FLOAT4;break;
    }
    if(destination) {
        o->write_mask=(uint8_t)((t>>16)&15u);o->modifier=(uint8_t)((t>>20)&15u);
        if((t&0x0f000000u) || !o->write_mask || (o->modifier&8u))
            return fail(p,J250_D3D9_INVALID_OPERAND,off);
        if(o->relative && !(p->out->stage==J250_D3D9_VERTEX && p->out->major==3 && f==J250_D3D9_REG_OUTPUT))
            return fail(p,J250_D3D9_INVALID_OPERAND,off);
    } else {
        o->modifier=(uint8_t)((t>>24)&15u);
        for(i=0;i<4;i++)o->swizzle[i]=(uint8_t)((t>>(16u+i*2u))&3u);
        if(o->modifier!=0 && o->modifier!=1 && o->modifier!=11 && o->modifier!=12 && o->modifier!=13)
            return fail(p,J250_D3D9_UNSUPPORTED_FEATURE,off);
        if(o->modifier==13 && o->value_type!=J250_D3D9_BOOL)
            return fail(p,J250_D3D9_INVALID_OPERAND,off);
        if(o->value_type!=J250_D3D9_FLOAT4 && o->modifier && o->modifier!=13)
            return fail(p,J250_D3D9_INVALID_OPERAND,off);
        if(f==J250_D3D9_REG_RASTOUT || f==J250_D3D9_REG_ATTROUT || f==J250_D3D9_REG_OUTPUT || f==J250_D3D9_REG_COLOR || f==J250_D3D9_REG_DEPTH)
            return fail(p,J250_D3D9_INVALID_OPERAND,off);
        if(o->relative && !(f==J250_D3D9_REG_CONST || (f==J250_D3D9_REG_INPUT && p->out->major==3)))
            return fail(p,J250_D3D9_INVALID_OPERAND,off);
    }
    if(o->relative) {
        unsigned rf,sw;
        if((p->out->stage==J250_D3D9_PIXEL && p->out->major<3) || p->cursor>=p->end)
            return fail(p,p->cursor>=p->end?J250_D3D9_TRUNCATED:J250_D3D9_INVALID_OPERAND,p->cursor);
        off=p->cursor;t=word(p,p->cursor++);rf=regfile(t);sw=(t>>16)&255u;
        if(!(t&0x80000000u) || (t&0x0f00e7ffu) ||
           (rf!=J250_D3D9_REG_ADDR_TEXTURE && rf!=J250_D3D9_REG_LOOP) ||
           (p->out->stage==J250_D3D9_PIXEL && rf!=J250_D3D9_REG_LOOP) ||
           ((sw&3u)*85u)!=sw || (rf==J250_D3D9_REG_LOOP && sw))
            return fail(p,J250_D3D9_INVALID_OPERAND,off);
        if(p->out->major==2 && sw) return fail(p,J250_D3D9_INVALID_OPERAND,off);
        o->relative_token=t;o->relative_file=(uint8_t)rf;o->relative_component=(uint8_t)(sw&3u);
        p->out->features|=J250_D3D9_F_RELATIVE;
    }
    return J250_D3D9_OK;
}
static int declaration(struct parser *p, struct j250_d3d9_instruction *i, uint32_t token)
{
    unsigned f=i->destination.file;
    if(!(token&0x80000000u) || i->destination.relative) return 0;
    if(f==J250_D3D9_REG_SAMPLER) {
        unsigned dim=(token>>27)&15u;
        if((token&~0xf8000000u) || (dim!=2 && dim!=3 && dim!=4) || i->destination.modifier || i->destination.write_mask!=15) return 0;
        i->sampler_dimension=(uint8_t)dim;
        p->out->sampler_mask|=(uint16_t)(1u<<i->destination.index);
    } else {
        if(token&~0x800f000fu) return 0;
        i->declaration_usage=(uint8_t)(token&15u);i->declaration_index=(uint8_t)((token>>16)&15u);
        if(i->declaration_usage>13) return 0;
        if(p->out->stage==J250_D3D9_VERTEX) {
            if(f!=J250_D3D9_REG_INPUT && !(p->out->major==3 && f==J250_D3D9_REG_OUTPUT))return 0;
            if(i->destination.modifier)return 0;
        } else {
            if(f!=J250_D3D9_REG_INPUT && !(p->out->major==2 && f==J250_D3D9_REG_ADDR_TEXTURE) && !(p->out->major==3 && f==J250_D3D9_REG_MISC))return 0;
            if(i->destination.modifier&~4u)return 0;
        }
    }
    return 1;
}
static int special_operands(struct parser *p, const struct j250_d3d9_instruction *i)
{
    unsigned j,op=i->opcode;
    const struct j250_d3d9_operand *d=&i->destination,*s=i->source;
    if(i->predicated) {
        if(p->out->major<3 && !p->out->minor)return 0;
        if(i->predicate.file!=J250_D3D9_REG_PREDICATE || i->predicate.relative || !scalar(&i->predicate) || (i->predicate.modifier!=0 && i->predicate.modifier!=13))return 0;
        if(!i->has_destination || op==OP_DCL || op==OP_DEF || op==OP_DEFI || op==OP_DEFB || op==OP_TEXKILL || op==OP_SETP)return 0;
    }
    if(op==OP_DCL)return 1;
    if(i->has_destination) {
        unsigned f=d->file;
        if(op==OP_DEF || op==OP_DEFI || op==OP_DEFB) {
            unsigned expected=op==OP_DEF?J250_D3D9_REG_CONST:(op==OP_DEFI?J250_D3D9_REG_INT:J250_D3D9_REG_BOOL);
            if(f!=expected || d->relative || d->modifier || d->write_mask!=15)return 0;
            if(op==OP_DEFB && i->immediate[0]>1)return 0;
            return 1;
        }
        if(op==OP_MOVA) {if(f!=J250_D3D9_REG_ADDR_TEXTURE || d->modifier)return 0;}
        else if(op==OP_SETP) {if(f!=J250_D3D9_REG_PREDICATE || d->modifier)return 0;}
        else if(op==OP_TEXKILL) {
            return (f==J250_D3D9_REG_TEMP || (p->out->major==2 && f==J250_D3D9_REG_ADDR_TEXTURE)) && !d->relative && !d->modifier;
        } else if(f!=J250_D3D9_REG_TEMP && f!=J250_D3D9_REG_OUTPUT && f!=J250_D3D9_REG_RASTOUT && f!=J250_D3D9_REG_ATTROUT && f!=J250_D3D9_REG_COLOR && f!=J250_D3D9_REG_DEPTH)return 0;
        if(d->modifier&4u)return 0;
        if((d->modifier&2u) && p->out->stage==J250_D3D9_VERTEX)return 0;
    }
    switch(op) {
    case OP_CALL: case OP_LABEL:
        return s[0].file==J250_D3D9_REG_LABEL && plain(&s[0]);
    case OP_CALLNZ:
        return s[0].file==J250_D3D9_REG_LABEL && plain(&s[0]) && condition(&s[1]);
    case OP_LOOP:
        return s[0].file==J250_D3D9_REG_LOOP && plain(&s[0]) && s[1].file==J250_D3D9_REG_INT && plain(&s[1]);
    case OP_REP:return s[0].file==J250_D3D9_REG_INT && plain(&s[0]);
    case OP_IF:return condition(&s[0]);
    case OP_BREAKP:return s[0].file==J250_D3D9_REG_PREDICATE && !s[0].relative && scalar(&s[0]);
    case OP_TEX: case OP_TEXLDL: case OP_TEXLDD:
        if(!float_source(s) || s[1].file!=J250_D3D9_REG_SAMPLER || !plain(&s[1]))return 0;
        for(j=2;j<i->source_count;j++)if(!float_source(&s[j]))return 0;
        return 1;
    default:break;
    }
    for(j=0;j<i->source_count;j++)if(!float_source(&s[j]))return 0;
    if(op==OP_RCP || op==OP_RSQ || op==OP_EXP || op==OP_LOG || op==OP_EXPP || op==OP_LOGP || op==OP_SINCOS) {
        if(!scalar(s))return 0;
    }
    if(op==OP_POW || op==OP_IFC || op==OP_BREAKC) {
        if(!scalar(s) || !scalar(s+1))return 0;
    }
    if(op==OP_SGN && (s[1].file!=J250_D3D9_REG_TEMP || s[2].file!=J250_D3D9_REG_TEMP))return 0;
    if(op==OP_SINCOS && p->out->major==2 && (s[1].file!=J250_D3D9_REG_CONST || s[2].file!=J250_D3D9_REG_CONST))return 0;
    if(op==OP_DP2ADD && !scalar(s+2))return 0;
    return 1;
}
struct block { uint32_t index, alternate; uint16_t opcode; };
static enum j250_d3d9_status resolve_flow(struct parser *p, uint32_t count)
{
    struct block stack[J250_D3D9_MAX_NESTING];
    uint32_t labels[J250_D3D9_MAX_FUNCTIONS], label_index[J250_D3D9_MAX_FUNCTIONS];
    uint64_t edges[J250_D3D9_MAX_FUNCTIONS];
    uint32_t depth=0,nfunctions=1,function=0,k,j,m,last=OP_NOP;
    struct j250_d3d9_instruction *a=p->out->instructions;
    memset(edges,0,sizeof(edges));labels[0]=UINT32_MAX;label_index[0]=0;
    for(k=0;k<count;k++) {
        struct j250_d3d9_instruction *i=a+k;
        unsigned op=i->opcode;p->opcode=(uint16_t)op;
        switch(op) {
        case OP_IF:case OP_IFC:case OP_LOOP:case OP_REP:
            if(depth>=J250_D3D9_MAX_NESTING)return fail(p,J250_D3D9_LIMIT,i->token_offset);
            stack[depth].index=k;stack[depth].opcode=(uint16_t)op;
            stack[depth++].alternate=UINT32_MAX;break;
        case OP_ELSE:
            if(!depth || (stack[depth-1].opcode!=OP_IF && stack[depth-1].opcode!=OP_IFC) || stack[depth-1].alternate!=UINT32_MAX)
                return fail(p,J250_D3D9_INVALID_FLOW,i->token_offset);
            stack[depth-1].alternate=k;a[stack[depth-1].index].target=k+1;break;
        case OP_ENDIF:
            if(!depth || (stack[depth-1].opcode!=OP_IF && stack[depth-1].opcode!=OP_IFC))return fail(p,J250_D3D9_INVALID_FLOW,i->token_offset);
            depth--;j=stack[depth].alternate==UINT32_MAX?stack[depth].index:stack[depth].alternate;a[j].target=k+1;break;
        case OP_ENDLOOP:case OP_ENDREP:
            if(!depth || stack[depth-1].opcode!=(op==OP_ENDLOOP?OP_LOOP:OP_REP))return fail(p,J250_D3D9_INVALID_FLOW,i->token_offset);
            depth--;j=stack[depth].index;a[j].target=k+1;i->target=j;break;
        case OP_BREAK:case OP_BREAKC:case OP_BREAKP:
            for(j=depth;j>0;j--)if(stack[j-1].opcode==OP_LOOP || stack[j-1].opcode==OP_REP)break;
            if(!j)return fail(p,J250_D3D9_INVALID_FLOW,i->token_offset);
            i->target=stack[j-1].index;break;
        case OP_LABEL:
            if(depth || last!=OP_RET)return fail(p,J250_D3D9_INVALID_FLOW,i->token_offset);
            if(nfunctions>=J250_D3D9_MAX_FUNCTIONS)return fail(p,J250_D3D9_LIMIT,i->token_offset);
            for(j=1;j<nfunctions;j++)if(labels[j]==i->source[0].index)return fail(p,J250_D3D9_INVALID_FLOW,i->token_offset);
            labels[nfunctions]=i->source[0].index;label_index[nfunctions++]=k+1;break;
        default:break;
        }
        if(op!=OP_NOP)last=op;
    }
    if(depth || (nfunctions>1 && last!=OP_RET))return fail(p,J250_D3D9_INVALID_FLOW,a[count-1].token_offset);
    for(k=0;k<count;k++) {
        struct j250_d3d9_instruction *i=a+k;
        p->opcode=i->opcode;
        if(i->opcode==OP_LABEL)function++;
        if(i->opcode==OP_CALL || i->opcode==OP_CALLNZ) {
            for(j=1;j<nfunctions;j++)if(labels[j]==i->source[0].index)break;
            if(j==nfunctions)return fail(p,J250_D3D9_INVALID_FLOW,i->token_offset);
            i->target=label_index[j];edges[function]|=UINT64_C(1)<<j;
        } else if(i->opcode==OP_BREAK || i->opcode==OP_BREAKC || i->opcode==OP_BREAKP)
            i->target=a[i->target].target;
    }
    /* Transitive closure catches direct/indirect recursion without recursion
     * in this parser and with bounded O(64^2) work. */
    for(m=0;m<nfunctions;m++)for(j=0;j<nfunctions;j++)
        if(edges[j]&(UINT64_C(1)<<m))edges[j]|=edges[m];
    for(j=0;j<nfunctions;j++)if(edges[j]&(UINT64_C(1)<<j))return fail(p,J250_D3D9_INVALID_FLOW,a[label_index[j]-1].token_offset);
    return J250_D3D9_OK;
}
enum j250_d3d9_status j250_d3d9_decode(const void *bytes,size_t size,
    struct j250_d3d9_program *program,struct j250_d3d9_error *error)
{
    struct parser p;
    uint32_t version,count=0,header_done=0,k;
    enum j250_d3d9_status status;
    memset(&p,0,sizeof(p));p.bytes=(const uint8_t *)bytes;p.out=program;p.error=error;
    if(error)memset(error,0,sizeof(*error));
    if(!program) {if(error)error->status=J250_D3D9_INVALID_ARGUMENT;return J250_D3D9_INVALID_ARGUMENT;}
    program->count=0;program->features=0;program->consumed_words=0;program->sampler_mask=0;
    program->stage=program->major=program->minor=program->reserved=0;
    if(!bytes || !program->instructions || !program->capacity || size%4u || size<8u)return fail(&p,J250_D3D9_INVALID_ARGUMENT,0);
    if(size/4u>J250_D3D9_MAX_WORDS)return fail(&p,J250_D3D9_LIMIT,0);
    /* Reject aliases before any output writes: source shader tokens may not
     * be overwritten by their own decoded representation. */
    {
        uintptr_t lo=(uintptr_t)bytes,hi=(uintptr_t)program->instructions;
        size_t cap=program->capacity;
        if(cap>SIZE_MAX/sizeof(*program->instructions))return fail(&p,J250_D3D9_INVALID_ARGUMENT,0);
        cap*=sizeof(*program->instructions);
        if(size>UINTPTR_MAX-lo || cap>UINTPTR_MAX-hi || (lo<hi+cap && hi<lo+size))return fail(&p,J250_D3D9_INVALID_ARGUMENT,0);
    }
    p.words=(uint32_t)(size/4u);version=word(&p,0);
    if((version>>16)!=0xfffeu && (version>>16)!=0xffffu)return fail(&p,J250_D3D9_UNSUPPORTED_VERSION,0);
    program->stage=(uint8_t)((version>>16)==0xffffu);program->major=(uint8_t)(version>>8);program->minor=(uint8_t)version;
    if(!((program->major==2 && program->minor<=1) || (program->major==3 && !program->minor)))return fail(&p,J250_D3D9_UNSUPPORTED_VERSION,0);
    p.cursor=1;
    while(p.cursor<p.words) {
        struct j250_d3d9_instruction *i;
        struct shape shape;
        uint32_t token,decl=0,length;
        p.instruction_offset=p.cursor;token=word(&p,p.cursor++);p.opcode=(uint16_t)token;
        if(p.opcode==OP_END) {
            if(token!=OP_END || p.cursor!=p.words)return fail(&p,J250_D3D9_INVALID_TOKEN,p.instruction_offset);
            status=resolve_flow(&p,count);if(status)return status;
            program->count=count;program->consumed_words=p.cursor;
            return J250_D3D9_OK;
        }
        if(p.opcode==OP_COMMENT) {
            if(token&0x80000000u)return fail(&p,J250_D3D9_INVALID_TOKEN,p.instruction_offset);
            length=(token>>16)&32767u;
            if(length>p.words-p.cursor)return fail(&p,J250_D3D9_TRUNCATED,p.instruction_offset);
            p.cursor+=length;continue;
        }
        if(token&0xe0000000u)return fail(&p,J250_D3D9_INVALID_TOKEN,p.instruction_offset);
        if(!shape_for(&p,&shape))return fail(&p,J250_D3D9_UNSUPPORTED_OPCODE,p.instruction_offset);
        length=(token>>24)&15u;
        if(length>p.words-p.cursor)return fail(&p,J250_D3D9_TRUNCATED,p.instruction_offset);
        p.end=p.cursor+length;
        if(count>=J250_D3D9_MAX_INSTRUCTIONS)return fail(&p,J250_D3D9_LIMIT,p.instruction_offset);
        if(count>=program->capacity)return fail(&p,J250_D3D9_OUTPUT_TOO_SMALL,p.instruction_offset);
        i=program->instructions+count;memset(i,0,sizeof(*i));
        i->opcode=p.opcode;i->token_offset=p.instruction_offset;i->token_count=1+length;i->target=UINT32_MAX;
        i->controls=(uint8_t)(token>>16);i->predicated=(uint8_t)((token>>28)&1u);
        i->has_destination=shape.dst;i->source_count=shape.src;i->immediate_count=shape.imm;
        if(i->opcode==OP_IFC || i->opcode==OP_BREAKC || i->opcode==OP_SETP) {
            if(i->controls<1 || i->controls>6)return fail(&p,J250_D3D9_INVALID_TOKEN,p.instruction_offset);
        } else if(i->opcode==OP_TEX) {
            if(i->controls>2)return fail(&p,J250_D3D9_INVALID_TOKEN,p.instruction_offset);
        } else if(i->controls)return fail(&p,J250_D3D9_INVALID_TOKEN,p.instruction_offset);
        if(i->opcode==OP_DCL) {
            if(p.cursor>=p.end)return fail(&p,J250_D3D9_TRUNCATED,p.cursor);
            decl=word(&p,p.cursor++);
        }
        if(shape.dst) {status=operand(&p,&i->destination,1);if(status)return status;}
        if(i->predicated) {status=operand(&p,&i->predicate,0);if(status)return status;program->features|=J250_D3D9_F_PREDICATE;}
        for(k=0;k<shape.src;k++) {status=operand(&p,&i->source[k],0);if(status)return status;}
        for(k=0;k<shape.imm;k++) {
            if(p.cursor>=p.end)return fail(&p,J250_D3D9_TRUNCATED,p.cursor);
            i->immediate[k]=word(&p,p.cursor++);
        }
        if(p.cursor!=p.end)return fail(&p,J250_D3D9_INVALID_TOKEN,p.cursor);
        if(!special_operands(&p,i))return fail(&p,J250_D3D9_INVALID_OPERAND,p.instruction_offset);
        if(i->opcode==OP_DCL) {
            if(header_done || !declaration(&p,i,decl))return fail(&p,J250_D3D9_INVALID_OPERAND,p.instruction_offset);
            for(k=0;k<count;k++) {
                const struct j250_d3d9_instruction *old=program->instructions+k;
                if(old->opcode==OP_DCL && old->destination.file==i->destination.file && old->destination.index==i->destination.index && (old->destination.write_mask&i->destination.write_mask))
                    return fail(&p,J250_D3D9_INVALID_OPERAND,p.instruction_offset);
            }
        } else if(i->opcode!=OP_DEF && i->opcode!=OP_DEFI && i->opcode!=OP_DEFB && i->opcode!=OP_NOP)header_done=1;
        if(i->opcode==OP_TEX || i->opcode==OP_TEXLDL || i->opcode==OP_TEXLDD) {
            if(!(program->sampler_mask&(1u<<i->source[1].index)))return fail(&p,J250_D3D9_INVALID_OPERAND,p.instruction_offset);
            program->features|=J250_D3D9_F_TEXTURE;
        }
        if(i->opcode==OP_DSX || i->opcode==OP_DSY || i->opcode==OP_TEXLDD)program->features|=J250_D3D9_F_DERIVATIVE;
        if((i->opcode>=OP_CALL && i->opcode<=OP_LABEL) || (i->opcode>=OP_REP && i->opcode<=OP_BREAKC) || i->opcode==OP_BREAKP)program->features|=J250_D3D9_F_FLOW;
        if(i->opcode==OP_CALL || i->opcode==OP_CALLNZ || i->opcode==OP_LABEL)program->features|=J250_D3D9_F_CALL;
        count++;
    }
    return fail(&p,J250_D3D9_TRUNCATED,p.cursor);
}
enum j250_d3d9_status j250_d3d9_check_backend(const struct j250_d3d9_program *p,
    const uint32_t bits[4],uint32_t features,struct j250_d3d9_error *error)
{
    uint32_t k;
    if(error)memset(error,0,sizeof(*error));
    if(!p || !bits || !p->instructions || !p->consumed_words || p->count>p->capacity) {
        if(error)error->status=J250_D3D9_INVALID_ARGUMENT;return J250_D3D9_INVALID_ARGUMENT;
    }
    if(p->features&~features) {
        if(error)error->status=J250_D3D9_UNSUPPORTED_FEATURE;return J250_D3D9_UNSUPPORTED_FEATURE;
    }
    for(k=0;k<p->count;k++) {
        unsigned op=p->instructions[k].opcode;
        if(op>=128u || !(bits[op/32u]&(1u<<(op%32u)))) {
            if(error) {error->status=J250_D3D9_UNSUPPORTED_OPCODE;error->token_offset=p->instructions[k].token_offset;error->opcode=(uint16_t)op;}
            return J250_D3D9_UNSUPPORTED_OPCODE;
        }
    }
    return J250_D3D9_OK;
}
const char *j250_d3d9_status_name(enum j250_d3d9_status s)
{
    static const char *const names[]={"ok","invalid argument","unsupported version","truncated stream","invalid token","unsupported opcode","invalid operand","invalid control flow","frontend limit","output too small","unsupported feature"};
    return (unsigned)s<sizeof(names)/sizeof(names[0])?names[(unsigned)s]:"unknown status";
}
static int ranges_overlap(const void *a,size_t as,const void *b,size_t bs)
{
    uintptr_t av=(uintptr_t)a,bv=(uintptr_t)b;
    return av<=bv?bv-av<as:av-bv<bs;
}
enum j250_d3d9_status j250_d3d9_prepare_constants(
    const struct j250_d3d9_program *p,const struct j250_d3d9_runtime_constants *runtime,
    uint32_t output[J250_D3D9_CONSTANT_SLOTS][4],struct j250_d3d9_error *error)
{
    uint8_t seen[J250_D3D9_CONSTANT_SLOTS];uint32_t k,j,index;
    const struct j250_d3d9_instruction *i=NULL;
    enum j250_d3d9_status status=J250_D3D9_INVALID_ARGUMENT;
    if(error)memset(error,0,sizeof(*error));
    if(!p || !runtime || !output || !p->instructions || !p->consumed_words ||
       p->count>p->capacity || p->count>J250_D3D9_MAX_INSTRUCTIONS ||
       ranges_overlap(output,J250_D3D9_CONSTANT_SLOTS*16u,p,sizeof(*p)) ||
       ranges_overlap(output,J250_D3D9_CONSTANT_SLOTS*16u,runtime,sizeof(*runtime)) ||
       ranges_overlap(output,J250_D3D9_CONSTANT_SLOTS*16u,p->instructions,(size_t)p->count*sizeof(*p->instructions)))goto fail;
    memset(seen,0,sizeof(seen));
    for(k=0;k<p->count;k++) {
        i=p->instructions+k;index=i->destination.index;
        if(i->opcode!=OP_DEF && i->opcode!=OP_DEFI && i->opcode!=OP_DEFB)continue;
        status=J250_D3D9_INVALID_OPERAND;
        if(!i->has_destination || i->destination.relative || i->destination.modifier || i->destination.write_mask!=15)goto fail;
        if(i->opcode==OP_DEF) {
            if(index>=256 || i->destination.file!=J250_D3D9_REG_CONST || i->immediate_count!=4)goto fail;
        } else {
            if(index>=16 || i->destination.file!=(i->opcode==OP_DEFI?J250_D3D9_REG_INT:J250_D3D9_REG_BOOL) ||
               i->immediate_count!=(i->opcode==OP_DEFI?4:1) || (i->opcode==OP_DEFB && i->immediate[0]>1))goto fail;
            index+=i->opcode==OP_DEFI?256u:272u;
        }
        if(seen[index]++)goto fail;
    }
    memcpy(output,runtime->floating,sizeof(runtime->floating));
    memcpy(output+256,runtime->integer,sizeof(runtime->integer));
    for(k=0;k<16;k++)for(j=0;j<4;j++)output[272u+k][j]=runtime->boolean[k]!=0;
    for(k=0;k<p->count;k++) {
        i=p->instructions+k;index=i->destination.index;
        if(i->opcode==OP_DEF)memcpy(output[index],i->immediate,16);
        else if(i->opcode==OP_DEFI)memcpy(output[256u+index],i->immediate,16);
        else if(i->opcode==OP_DEFB)for(j=0;j<4;j++)output[272u+index][j]=i->immediate[0];
    }
    return J250_D3D9_OK;
fail:
    if(error){error->status=status;if(i){error->token_offset=i->token_offset;error->opcode=i->opcode;}}
    return status;
}
