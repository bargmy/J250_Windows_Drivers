/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 J250F contributors.
 * Deterministic, explicitly restricted D3D9 IR -> TGSI text lowering.
 */
#include "j250_d3d9_shader.h"
#include <string.h>

struct text_writer { char *data; size_t capacity, length; };
struct semantic { const char *name; unsigned index, present, used, written, centroid; };
struct initialized { uint8_t temp[32], output[16], address, predicate; };
struct flow_block {
    struct initialized entry, alternate;
    unsigned opcode, has_else;
};
struct lowering {
    struct text_writer w;
    const struct j250_d3d9_program *p;
    struct semantic inputs[32], outputs[16];
    int definitions[288];
    unsigned constants[288], immediate_count;
    unsigned sampler_dimension[16], sampler_used[16];
    struct initialized state;
    struct flow_block flow[J250_D3D9_MAX_NESTING];
    unsigned depth, relative_constants, address_used;
};
static void put(struct text_writer *w,const char *s)
{
    while(*s) {
        if(w->length<w->capacity && w->data)w->data[w->length]=*s;
        w->length++;s++;
    }
}
static void number(struct text_writer *w,unsigned value)
{
    char b[11];unsigned n=0;
    do {b[n++]=(char)('0'+value%10u);value/=10u;}while(value);
    while(n){char c[2]={b[--n],0};put(w,c);}
}
static void reg(struct text_writer *w,const char *name,unsigned n)
{ put(w,name);put(w,"[");number(w,n);put(w,"]"); }
static void raw_float(struct text_writer *w,uint32_t bits)
{
    static const char digits[]="0123456789abcdef";
    unsigned exponent=(bits>>23)&255u,mantissa=(bits&0x7fffffu)<<1,k;
    int power=exponent?(int)exponent-127:-126;
    if(bits>>31)put(w,"-");put(w,exponent?"0x1.":"0x0.");
    for(k=0;k<6;k++){char d[2]={digits[(mantissa>>(20u-k*4u))&15u],0};put(w,d);}
    put(w,"p");if(power<0){put(w,"-");power=-power;}else put(w,"+");number(w,(unsigned)power);
}
static int input_number(const struct lowering *l,const struct j250_d3d9_operand *o)
{
    if(o->file==J250_D3D9_REG_INPUT && o->index<16)return o->index;
    if(l->p->stage==J250_D3D9_PIXEL && l->p->major==2 && o->file==J250_D3D9_REG_ADDR_TEXTURE && o->index<8)return 16+o->index;
    return -1;
}
static int output_number(const struct lowering *l,const struct j250_d3d9_operand *o)
{
    if(l->p->stage==J250_D3D9_VERTEX) {
        if(l->p->major==3)return o->file==J250_D3D9_REG_OUTPUT && o->index<12?o->index:-1;
        if(o->file==J250_D3D9_REG_RASTOUT && !o->index)return 0;
        if(o->file==J250_D3D9_REG_ATTROUT && o->index<2)return 1+o->index;
        if(o->file==J250_D3D9_REG_OUTPUT && o->index<8)return 3+o->index;
    } else if(o->file==J250_D3D9_REG_COLOR && o->index<4)return o->index;
    return -1;
}
static int set_semantic(struct semantic *s,unsigned usage,unsigned index)
{
    if(usage==0 && !index)s->name="POSITION";
    else if(usage==5)s->name="GENERIC";
    else if(usage==10 && index<2)s->name="COLOR";
    else return 0;
    s->index=index;s->present=1;return 1;
}
static int operation(unsigned op)
{
    switch(op) {
    case 0:case 1:case 2:case 3:case 4:case 5:case 6:case 7:case 8:case 9:
    case 10:case 11:case 12:case 13:case 14:case 15:case 16:case 17:case 18:
    case 19:case 20:case 21:case 22:case 23:case 24:case 31:case 32:case 33:
    case 27:case 28:case 29:case 34:case 35:case 36:case 37:case 38:case 39:
    case 40:case 41:case 42:case 43:case 44:case 45:case 46:case 47:case 48:
    case 65:case 66:case 81:case 88:case 90:case 91:case 92:case 93:case 94:
    case 95:case 96:return 1;
    default:return 0;
    }
}
static enum j250_d3d9_status error_at(struct j250_d3d9_error *e,
    enum j250_d3d9_status status,const struct j250_d3d9_instruction *i)
{
    if(e){e->status=status;e->token_offset=i?i->token_offset:0;e->opcode=i?i->opcode:0;e->reserved=0;}
    return status;
}
static int loop_depth(const struct lowering *l,int loop_only)
{
    unsigned k=l->depth;
    while(k){--k;if(l->flow[k].opcode==27 || (!loop_only && l->flow[k].opcode==38))return (int)k;}
    return -1;
}
static void intersection(struct initialized *a,const struct initialized *b)
{
    unsigned k;for(k=0;k<32;k++)a->temp[k]&=b->temp[k];
    for(k=0;k<16;k++)a->output[k]&=b->output[k];
    a->address&=b->address;a->predicate&=b->predicate;
}
static int condition_valid(struct lowering *l,const struct j250_d3d9_operand *s)
{
    if(s->relative || s->value_type!=J250_D3D9_BOOL || (s->modifier!=0 && s->modifier!=13))return 0;
    if(s->file==J250_D3D9_REG_BOOL && s->index<16){l->constants[272u+s->index]=1;return 1;}
    return s->file==J250_D3D9_REG_PREDICATE && !s->index && s->swizzle[0]<4 &&
        (l->state.predicate&(1u<<s->swizzle[0]));
}
static int collect(struct lowering *l,const struct j250_d3d9_instruction *i)
{
    unsigned j;int n;
    if(i->has_destination>1 || i->source_count>4 || i->immediate_count>4 || !operation(i->opcode))return 0;
    if(i->predicated && !condition_valid(l,&i->predicate))return 0;
    if(i->opcode==31) {
        if(i->destination.relative || (i->destination.modifier&~4u) || i->destination.write_mask!=15)return 0;
        if(i->destination.file==J250_D3D9_REG_SAMPLER) {
            unsigned dimension=i->sampler_dimension,index=i->destination.index;
            if(index>=16 || l->sampler_dimension[index] || i->destination.modifier ||
               (dimension!=2 && dimension!=3 && dimension!=4))return 0;
            l->sampler_dimension[index]=dimension;return 1;
        }
        n=input_number(l,&i->destination);
        if(n>=0) {
            struct semantic *s=l->inputs+n;
            if(s->present)return 0;
            s->centroid=!!(i->destination.modifier&4u);
            if(l->p->stage==J250_D3D9_VERTEX){s->present=1;s->name=NULL;return 1;}
            if(l->p->major==2) {
                s->present=1;s->name=n<16?"COLOR":"GENERIC";s->index=n<16?(unsigned)n:(unsigned)n-16u;
                return 1;
            }
            /* Fragment position and packed semantic components require more
             * viewport/interpolation handling than this backend implements. */
            if(i->declaration_usage==0)return 0;
            return set_semantic(s,i->declaration_usage,i->declaration_index);
        }
        n=output_number(l,&i->destination);
        if(n>=0 && l->p->stage==J250_D3D9_VERTEX && l->p->major==3 && !l->outputs[n].present)
            return set_semantic(l->outputs+n,i->declaration_usage,i->declaration_index);
        return 0;
    }
    if(i->opcode==81 || i->opcode==47 || i->opcode==48) {
        unsigned index=i->destination.index;
        if(i->opcode==81) {
            if(i->destination.file!=J250_D3D9_REG_CONST || index>=256 || i->immediate_count!=4)return 0;
            for(j=0;j<4;j++)if(((i->immediate[j]>>23)&255u)==255u)return 0;
        } else {
            if(index>=16 || i->destination.file!=(i->opcode==47?J250_D3D9_REG_BOOL:J250_D3D9_REG_INT) ||
               i->immediate_count!=(i->opcode==47?1:4))return 0;
            index+=i->opcode==47?272u:256u;
        }
        if(l->definitions[index]>=0)return 0;
        l->definitions[index]=(int)(l->immediate_count++ +5u);return 1;
    }
    if(!i->opcode)return 1;
    if(i->opcode==28)return !l->depth; /* only a final RET is accepted by caller */
    if(i->opcode==42 || i->opcode==43 || i->opcode==29 || i->opcode==39) {
        struct flow_block *b;
        if(!l->depth)return 0;b=l->flow+l->depth-1u;
        if(i->opcode==42) {
            if((b->opcode!=40 && b->opcode!=41) || b->has_else)return 0;
            b->alternate=l->state;b->has_else=1;l->state=b->entry;return 1;
        }
        if(i->opcode==43) {
            if(b->opcode!=40 && b->opcode!=41)return 0;
            intersection(&l->state,b->has_else?&b->alternate:&b->entry);
        } else {
            if(b->opcode!=(i->opcode==29?27u:38u))return 0;
            l->state=b->entry; /* zero iterations must preserve definite assignment */
        }
        --l->depth;return 1;
    }
    if((i->opcode==44 || i->opcode==45 || i->opcode==96) && loop_depth(l,0)<0)return 0;
    if(i->opcode==44)return 1;
    if(i->opcode==65) {
        const struct j250_d3d9_operand *d=&i->destination;
        if(d->file==J250_D3D9_REG_TEMP)return d->index<32 && l->state.temp[d->index]==15;
        n=input_number(l,d);if(n<0 || !l->inputs[n].present)return 0;
        l->inputs[n].used=1;return 1;
    }
    if(i->opcode>=20 && i->opcode<=24) {
        unsigned rows=i->opcode==20 || i->opcode==22?4:i->opcode==24?2:3;
        unsigned limit=l->p->stage==J250_D3D9_VERTEX?256u:(l->p->major==3?224u:32u);
        if(i->source[1].file!=J250_D3D9_REG_CONST || i->source[1].index>limit-rows ||
           (i->destination.write_mask&~((1u<<rows)-1u)))return 0;
        for(j=0;j<rows;j++)l->constants[i->source[1].index+j]=1;
    }
    if(i->opcode==37 && (i->destination.write_mask&~3u))return 0;
    for(j=0;j<i->source_count;j++) {
        const struct j250_d3d9_operand *s=i->source+j;
        unsigned read=0,c,lanes=i->destination.write_mask;
        if(i->opcode==27 && !j) {
            if(s->file!=J250_D3D9_REG_LOOP || s->index || s->relative || s->modifier)return 0;
            continue;
        }
        if(i->opcode==27 || i->opcode==38) {
            if(s->file!=J250_D3D9_REG_INT || s->index>=16 || s->relative || s->modifier)return 0;
            l->constants[256u+s->index]=1;continue;
        }
        if(i->opcode==40 || i->opcode==96) {
            if(!condition_valid(l,s))return 0;continue;
        }
        if((i->opcode==34 || i->opcode==37) && j>0)continue; /* reserved scratch/coefficients */
        if((i->opcode==66 || i->opcode==93 || i->opcode==95) && j==1) {
            if(s->file!=J250_D3D9_REG_SAMPLER || s->index>=16 || !l->sampler_dimension[s->index] || s->relative || s->modifier)return 0;
            l->sampler_used[s->index]=1;continue;
        }
        if(i->opcode==8 || i->opcode==33 || (i->opcode>=22 && i->opcode<=24))lanes=7;
        if(i->opcode==36)lanes=7u|(i->destination.write_mask&8u);
        if(i->opcode==9 || i->opcode==20 || i->opcode==21)lanes=15;
        if(i->opcode==6 || i->opcode==7 || i->opcode==14 || i->opcode==15 || i->opcode==32 || i->opcode==37)lanes=1;
        if(i->opcode==41 || i->opcode==45)lanes=1;
        if(i->opcode==90)lanes=j==2?1:3;
        if(i->opcode==16)lanes=11;
        if(i->opcode==17)lanes=j==0?6:10;
        if(i->opcode==66 || i->opcode==93 || i->opcode==95) {
            if(i->source[1].index>=16)return 0;
            lanes=l->sampler_dimension[i->source[1].index]==2?3:7;
            if(j==0 && (i->controls || i->opcode==95))lanes|=8;
        }
        if(s->value_type!=J250_D3D9_FLOAT4 || (s->modifier!=0 && s->modifier!=1 && s->modifier!=11 && s->modifier!=12))return 0;
        if(s->relative) {
            if(s->file!=J250_D3D9_REG_CONST)return 0;
            if(s->relative_file==J250_D3D9_REG_ADDR_TEXTURE) {
                if(s->relative_component>3 || !(l->state.address&(1u<<s->relative_component)))return 0;
            } else if(s->relative_file!=J250_D3D9_REG_LOOP || loop_depth(l,1)<0)return 0;
            l->relative_constants=1;l->address_used=1;
        }
        for(c=0;c<4;c++){if(s->swizzle[c]>3)return 0;if(lanes&(1u<<c))read|=1u<<s->swizzle[c];}
        if(s->file==J250_D3D9_REG_TEMP) {
            if(s->index>=32 || (read&~l->state.temp[s->index]))return 0;
        } else if(s->file==J250_D3D9_REG_CONST) {
            if(s->index>=256)return 0;l->constants[s->index]=1;
        } else {
            n=input_number(l,s);if(n<0 || !l->inputs[n].present)return 0;l->inputs[n].used=1;
        }
    }
    if(i->opcode==27 || i->opcode==38 || i->opcode==40 || i->opcode==41) {
        struct flow_block *b;
        if(l->depth>=J250_D3D9_MAX_NESTING)return 0;
        b=l->flow+l->depth++;b->opcode=i->opcode;b->has_else=0;b->entry=l->state;return 1;
    }
    if(i->opcode==45 || i->opcode==96)return 1;
    if(!i->has_destination || i->destination.relative || (i->destination.modifier&~3u) || !i->destination.write_mask || (i->destination.write_mask&~15u))return 0;
    if(i->opcode==46) {
        if(i->destination.file!=J250_D3D9_REG_ADDR_TEXTURE || i->destination.index)return 0;
        if(!i->predicated)l->state.address|=i->destination.write_mask;l->address_used=1;
    } else if(i->opcode==94) {
        if(i->destination.file!=J250_D3D9_REG_PREDICATE || i->destination.index)return 0;
        l->state.predicate|=i->destination.write_mask;
    } else if(i->destination.file==J250_D3D9_REG_TEMP) {
        if(i->destination.index>=32)return 0;
        if(!i->predicated)l->state.temp[i->destination.index]|=i->destination.write_mask;
    } else {
        struct semantic *s;
        n=output_number(l,&i->destination);if(n<0)return 0;s=l->outputs+n;
        if(!s->present) {
            if(l->p->stage==J250_D3D9_PIXEL){s->name="COLOR";s->index=(unsigned)n;s->present=1;}
            else if(l->p->major==2) {
                s->present=1;s->name=n==0?"POSITION":(n<3?"COLOR":"GENERIC");s->index=n==0?0u:(unsigned)n-(n<3?1u:3u);
            } else return 0;
        }
        s->used=1;if(!i->predicated)l->state.output[n]|=i->destination.write_mask;
    }
    return 1;
}
static void src(struct lowering *l,const struct j250_d3d9_operand *o,int negate,int absolute)
{
    unsigned k;int n;
    if(!absolute)negate=negate ^ (o->modifier==1 || o->modifier==12);
    absolute=absolute || o->modifier==11 || o->modifier==12;
    if(negate)put(&l->w,"-");if(absolute)put(&l->w,"|");
    if(o->file==J250_D3D9_REG_TEMP)reg(&l->w,"TEMP",o->index);
    else if(o->file==J250_D3D9_REG_CONST && o->relative) {
        put(&l->w,"CONST[");reg(&l->w,"ADDR",o->reserved[0]);put(&l->w,".x+");number(&l->w,o->index);put(&l->w,"]");
    } else if(o->file==J250_D3D9_REG_CONST || o->file==J250_D3D9_REG_INT || o->file==J250_D3D9_REG_BOOL) {
        unsigned index=o->index+(o->file==J250_D3D9_REG_INT?256u:o->file==J250_D3D9_REG_BOOL?272u:0u);
        n=l->definitions[index];reg(&l->w,n>=0?"IMM":"CONST",n>=0?(unsigned)n:index);
    } else if(o->file==J250_D3D9_REG_PREDICATE) {
        put(&l->w,"TEMP[39]");
    } else {n=input_number(l,o);reg(&l->w,"IN",(unsigned)n);}
    put(&l->w,".");for(k=0;k<4;k++){char c[2]={"xyzw"[o->swizzle[k]],0};put(&l->w,c);}
    if(absolute)put(&l->w,"|");
}
static void dst(struct lowering *l,const struct j250_d3d9_operand *o)
{
    unsigned k;
    if(o->file==J250_D3D9_REG_TEMP)reg(&l->w,"TEMP",o->index);
    else if(o->file==J250_D3D9_REG_ADDR_TEXTURE)put(&l->w,"TEMP[38]");
    else if(o->file==J250_D3D9_REG_PREDICATE)put(&l->w,"TEMP[39]");
    else reg(&l->w,"OUT",(unsigned)output_number(l,o));
    put(&l->w,".");for(k=0;k<4;k++)if(o->write_mask&(1u<<k)){char c[2]={"xyzw"[k],0};put(&l->w,c);}
}
static void result(struct lowering *l,const struct j250_d3d9_instruction *i,const char *source)
{
    int sat=(i->destination.modifier&1u) || (l->p->stage==J250_D3D9_VERTEX && l->p->major==2 && i->destination.file==J250_D3D9_REG_ATTROUT);
    put(&l->w,sat?"MOV_SAT ":"MOV ");dst(l,&i->destination);put(&l->w,", ");put(&l->w,source);put(&l->w,"\n");
    if(i->predicated)put(&l->w,"ENDIF\n");
}
static const char *comparison(unsigned control)
{
    static const char *const names[]={"","SGT","SEQ","SGE","SLT","SNE","SLE"};
    return control<7?names[control]:"";
}
static void condition_begin(struct lowering *l,const struct j250_d3d9_operand *s)
{
    if(s->modifier==13) {
        put(&l->w,"USEQ TEMP[37], ");src(l,s,0,0);put(&l->w,", IMM[3]\nUIF TEMP[37].xxxx\n");
    } else {put(&l->w,"UIF ");src(l,s,0,0);put(&l->w,"\n");}
}
static void load_relative(struct lowering *l,struct j250_d3d9_operand *s,unsigned temporary_index)
{
    if(s->relative_file==J250_D3D9_REG_LOOP) {
        put(&l->w,"UARL ADDR[0].x, ");
        reg(&l->w,"TEMP",64u+(unsigned)loop_depth(l,1));put(&l->w,".yyyy\n");
    } else {
        char c[5];unsigned k;for(k=0;k<4;k++)c[k]="xyzw"[s->relative_component];c[4]=0;
        put(&l->w,"ARR ADDR[0].x, TEMP[38].");put(&l->w,c);put(&l->w,"\n");
    }
    /* TGSI-to-NIR only exposes ADDR[0]. Snapshot each raw indirect vector
     * before preparing another address so independently indexed sources cannot
     * overwrite one another's address, swizzle, or source modifiers. */
    put(&l->w,"MOV ");reg(&l->w,"TEMP",temporary_index);
    put(&l->w,", CONST[ADDR[0].x+");number(&l->w,s->index);put(&l->w,"]\n");
    s->file=J250_D3D9_REG_TEMP;s->index=(uint16_t)temporary_index;s->relative=0;
}
static void source_addresses(struct lowering *l,struct j250_d3d9_instruction *i)
{
    unsigned j;
    for(j=0;j<i->source_count;j++)if(i->source[j].relative) {
        if(j==1 && i->opcode>=20 && i->opcode<=24)continue;
        load_relative(l,i->source+j,40u+j);
    }
}
static int emit_flow(struct lowering *l,const struct j250_d3d9_instruction *i)
{
    unsigned op=i->opcode,n;
    if(op==40 || op==41) {
        l->flow[l->depth++].opcode=op;
        if(op==40)condition_begin(l,i->source);
        else {
            put(&l->w,comparison(i->controls));put(&l->w," TEMP[37], ");src(l,i->source,0,0);
            put(&l->w,", ");src(l,i->source+1,0,0);put(&l->w,"\nUIF TEMP[37].xxxx\n");
        }
        return 1;
    }
    if(op==42){put(&l->w,"ELSE\n");return 1;}
    if(op==43){--l->depth;put(&l->w,"ENDIF\n");return 1;}
    if(op==27 || op==38) {
        n=64u+l->depth;l->flow[l->depth++].opcode=op;
        put(&l->w,"MOV ");reg(&l->w,"TEMP",n);put(&l->w,", ");src(l,i->source+(op==27),0,0);
        put(&l->w,"\nBGNLOOP\nISGE TEMP[37], IMM[3], ");reg(&l->w,"TEMP",n);put(&l->w,".xxxx\nUIF TEMP[37].xxxx\nBRK\nENDIF\n");
        return 1;
    }
    if(op==29 || op==39) {
        n=64u+--l->depth;
        put(&l->w,"UADD ");reg(&l->w,"TEMP",n);put(&l->w,".x, ");reg(&l->w,"TEMP",n);put(&l->w,", IMM[4]\n");
        if(op==29) {
            put(&l->w,"UADD ");reg(&l->w,"TEMP",n);put(&l->w,".y, ");reg(&l->w,"TEMP",n);
            put(&l->w,", ");reg(&l->w,"TEMP",n);put(&l->w,".zzzz\n");
        }
        put(&l->w,"ENDLOOP\n");return 1;
    }
    if(op==44){put(&l->w,"BRK\n");return 1;}
    if(op==45 || op==96) {
        if(op==96)condition_begin(l,i->source);
        else {
            put(&l->w,comparison(i->controls));put(&l->w," TEMP[37], ");src(l,i->source,0,0);
            put(&l->w,", ");src(l,i->source+1,0,0);put(&l->w,"\nUIF TEMP[37].xxxx\n");
        }
        put(&l->w,"BRK\nENDIF\n");return 1;
    }
    return op==28;
}
/* Explicit zero selection preserves D3D9 multiplication's zero-wins case.
 * Reserved scratch vectors 32,33,34 never overlap decoded D3D temporaries. */
static void multiply(struct lowering *l,const struct j250_d3d9_operand *a,const struct j250_d3d9_operand *b)
{
    put(&l->w,"SEQ TEMP[32], ");src(l,a,0,0);put(&l->w,", IMM[0]\n");
    put(&l->w,"SEQ TEMP[33], ");src(l,b,0,0);put(&l->w,", IMM[0]\nMAX TEMP[32], TEMP[32], TEMP[33]\n");
    put(&l->w,"MUL TEMP[34], ");src(l,a,0,0);put(&l->w,", ");src(l,b,0,0);put(&l->w,"\nCMP TEMP[34], -TEMP[32], IMM[0], TEMP[34]\n");
}
static struct j250_d3d9_operand temporary(unsigned n)
{
    struct j250_d3d9_operand o;unsigned c;memset(&o,0,sizeof(o));
    o.file=J250_D3D9_REG_TEMP;o.index=(uint16_t)n;
    for(c=0;c<4;c++)o.swizzle[c]=(uint8_t)c;return o;
}
static const char *texture_target(unsigned dimension)
{ return dimension==2?"2D":dimension==3?"CUBE":"3D"; }
static void texture(struct lowering *l,const struct j250_d3d9_instruction *i)
{
    const char *op=i->opcode==93?"TXD":i->opcode==95?"TXL":i->controls==1?"TXP":i->controls==2?"TXB":"TEX";
    put(&l->w,op);put(&l->w," TEMP[34], ");src(l,i->source,0,0);
    if(i->opcode==93) {
        put(&l->w,", ");src(l,i->source+2,0,0);put(&l->w,", ");src(l,i->source+3,0,0);
    }
    put(&l->w,", ");reg(&l->w,"SAMP",i->source[1].index);
    put(&l->w,", ");put(&l->w,texture_target(l->sampler_dimension[i->source[1].index]));put(&l->w,"\n");
    result(l,i,"TEMP[34]");
}
static void matrix(struct lowering *l,const struct j250_d3d9_instruction *i)
{
    struct j250_d3d9_operand row;unsigned k;
    unsigned rows=i->opcode==20 || i->opcode==22?4:i->opcode==24?2:3;
    for(k=0;k<rows;k++)if(i->destination.write_mask&(1u<<k)) {
        row=i->source[1];row.index=(uint16_t)(row.index+k);
        if(row.relative)load_relative(l,&row,41);
        multiply(l,i->source,&row);
        put(&l->w,"ADD TEMP[32], TEMP[34].xxxx, TEMP[34].yyyy\nADD TEMP[32], TEMP[32], TEMP[34].zzzz\n");
        if(i->opcode==20 || i->opcode==21)put(&l->w,"ADD TEMP[32], TEMP[32], TEMP[34].wwww\n");
        put(&l->w,"MOV TEMP[35].");{char c[2]={"xyzw"[k],0};put(&l->w,c);}put(&l->w,", TEMP[32]\n");
    }
    result(l,i,"TEMP[35]");
}
enum j250_d3d9_status j250_d3d9_emit_tgsi(const struct j250_d3d9_program *p,
    char *text,size_t capacity,size_t *required,struct j250_d3d9_error *error)
{
    struct lowering l;
    uint32_t k,j;unsigned position=0,color=0,max_const=0,has_const=0;
    if(required)*required=0;if(text && capacity)text[0]=0;if(error)memset(error,0,sizeof(*error));
    if(!p || !p->instructions || p->count>p->capacity || p->count>J250_D3D9_MAX_INSTRUCTIONS || !p->consumed_words || (!text && capacity) || !required)return error_at(error,J250_D3D9_INVALID_ARGUMENT,NULL);
    memset(&l,0,sizeof(l));l.p=p;l.w.data=text;l.w.capacity=capacity;
    for(k=0;k<288;k++)l.definitions[k]=-1;
    if(p->features&~(J250_D3D9_F_TEXTURE|J250_D3D9_F_DERIVATIVE|J250_D3D9_F_FLOW|J250_D3D9_F_RELATIVE|J250_D3D9_F_PREDICATE))return error_at(error,J250_D3D9_UNSUPPORTED_FEATURE,NULL);
    for(k=0;k<p->count;k++) {
        if((p->instructions[k].opcode==28 && k+1u!=p->count) || !collect(&l,p->instructions+k))
            return error_at(error,J250_D3D9_UNSUPPORTED_FEATURE,p->instructions+k);
    }
    if(l.depth)return error_at(error,J250_D3D9_UNSUPPORTED_FEATURE,NULL);
    for(k=0;k<32;k++)for(j=k+1;j<32;j++)
        if(l.inputs[k].used && l.inputs[j].used && l.inputs[k].name && l.inputs[j].name && l.inputs[k].index==l.inputs[j].index && !strcmp(l.inputs[k].name,l.inputs[j].name))
            return error_at(error,J250_D3D9_UNSUPPORTED_FEATURE,NULL);
    for(k=0;k<16;k++)for(j=k+1;j<16;j++)
        if(l.outputs[k].used && l.outputs[j].used && l.outputs[k].index==l.outputs[j].index && !strcmp(l.outputs[k].name,l.outputs[j].name))
            return error_at(error,J250_D3D9_UNSUPPORTED_FEATURE,NULL);
    for(k=0;k<16;k++) {
        if(l.outputs[k].name && !strcmp(l.outputs[k].name,"POSITION") && l.state.output[k]==15)position=1;
        if(l.outputs[k].name && !strcmp(l.outputs[k].name,"COLOR") && !l.outputs[k].index && l.state.output[k]==15)color=1;
    }
    if((p->stage==J250_D3D9_VERTEX && !position) || (p->stage==J250_D3D9_PIXEL && !color))return error_at(error,J250_D3D9_UNSUPPORTED_FEATURE,NULL);
    put(&l.w,p->stage==J250_D3D9_VERTEX?"VERT\n":"FRAG\n");
    for(k=0;k<32;k++)if(l.inputs[k].used) {
        put(&l.w,"DCL ");reg(&l.w,"IN",k);
        if(l.inputs[k].name) {put(&l.w,", ");reg(&l.w,l.inputs[k].name,l.inputs[k].index);put(&l.w,", PERSPECTIVE");if(l.inputs[k].centroid)put(&l.w,", CENTROID");}
        put(&l.w,"\n");
    }
    for(k=0;k<16;k++)if(l.outputs[k].used) {
        put(&l.w,"DCL ");reg(&l.w,"OUT",k);put(&l.w,", ");reg(&l.w,l.outputs[k].name,l.outputs[k].index);put(&l.w,"\n");
    }
    if(l.relative_constants){has_const=1;max_const=p->stage==J250_D3D9_VERTEX?255u:p->major==3?223u:31u;}
    for(k=0;k<288;k++)if(l.constants[k] && l.definitions[k]<0){has_const=1;if(k>max_const)max_const=k;}
    if(has_const){put(&l.w,"DCL CONST[0..");number(&l.w,max_const);put(&l.w,"]\n");}
    for(k=0;k<16;k++)if(l.sampler_used[k]){put(&l.w,"DCL ");reg(&l.w,"SAMP",k);put(&l.w,"\n");}
    if(l.address_used)put(&l.w,"DCL ADDR[0]\n");
    put(&l.w,"DCL TEMP[0..127]\nIMM[0] FLT32 {0.0,0.0,0.0,0.0}\nIMM[1] FLT32 {0x1.fffffep+127,0x1.fffffep+127,0x1.fffffep+127,0x1.fffffep+127}\nIMM[2] FLT32 {1.0,1.0,1.0,1.0}\nIMM[3] UINT32 {0,0,0,0}\nIMM[4] UINT32 {4294967295,4294967295,4294967295,4294967295}\n");
    for(k=0;k<p->count;k++) {
        const struct j250_d3d9_instruction *i=p->instructions+k;
        if(i->opcode==81 || i->opcode==47 || i->opcode==48) {
            unsigned index=i->destination.index+(i->opcode==47?272u:i->opcode==48?256u:0u);
            reg(&l.w,"IMM",(unsigned)l.definitions[index]);put(&l.w,i->opcode==81?" FLT32 {":" UINT32 {");
            for(j=0;j<4;j++) {
                if(j)put(&l.w,",");
                if(i->opcode==81)raw_float(&l.w,i->immediate[j]);
                else number(&l.w,i->immediate[i->opcode==47?0u:j]);
            }
            put(&l.w,"}\n");
        }
    }
    for(k=0;k<p->count;k++) {
        struct j250_d3d9_instruction work=p->instructions[k];
        const struct j250_d3d9_instruction *i=&work;
        const char *op=NULL;
        if(i->opcode==0 || i->opcode==31 || i->opcode==81 || i->opcode==47 || i->opcode==48)continue;
        source_addresses(&l,&work);
        if(emit_flow(&l,i))continue;
        if(i->predicated)condition_begin(&l,&i->predicate);
        if(i->opcode==66 || i->opcode==93 || i->opcode==95){texture(&l,i);continue;}
        if(i->opcode>=20 && i->opcode<=24){matrix(&l,i);continue;}
        if(i->opcode==65) {
            struct j250_d3d9_operand s=i->destination;
            s.modifier=0;for(j=0;j<4;j++)s.swizzle[j]=(uint8_t)j;
            put(&l.w,"KILL_IF ");src(&l,&s,0,0);put(&l.w,"\n");continue;
        }
        if(i->opcode==18) {
            struct j250_d3d9_operand t=temporary(36);
            multiply(&l,i->source,i->source+1);put(&l.w,"MOV TEMP[35], TEMP[34]\nADD TEMP[36], IMM[2], ");
            src(&l,i->source,1,0);put(&l.w,"\n");multiply(&l,&t,i->source+2);
            put(&l.w,"ADD TEMP[34], TEMP[35], TEMP[34]\n");result(&l,i,"TEMP[34]");continue;
        }
        if(i->opcode==88) {
            put(&l.w,"CMP TEMP[34], ");src(&l,i->source,0,0);put(&l.w,", ");
            src(&l,i->source+2,0,0);put(&l.w,", ");src(&l,i->source+1,0,0);
            put(&l.w,"\n");result(&l,i,"TEMP[34]");continue;
        }
        if(i->opcode==37) {
            put(&l.w,"COS TEMP[34].x, ");src(&l,i->source,0,0);put(&l.w,"\nSIN TEMP[34].y, ");
            src(&l,i->source,0,0);put(&l.w,"\n");result(&l,i,"TEMP[34]");continue;
        }
        if(i->opcode==32) {
            put(&l.w,"POW TEMP[34], ");src(&l,i->source,0,1);put(&l.w,", ");src(&l,i->source+1,0,0);
            put(&l.w,"\nCMP TEMP[34], ");src(&l,i->source+1,1,1);
            put(&l.w,", TEMP[34], IMM[2]\n");result(&l,i,"TEMP[34]");continue;
        }
        if(i->opcode==36) {
            struct j250_d3d9_operand scale=temporary(36);
            multiply(&l,i->source,i->source);
            put(&l.w,"ADD TEMP[32], TEMP[34].xxxx, TEMP[34].yyyy\nADD TEMP[32], TEMP[32], TEMP[34].zzzz\nRSQ TEMP[36], TEMP[32].xxxx\nMIN TEMP[36], TEMP[36], IMM[1]\n");
            multiply(&l,i->source,&scale);result(&l,i,"TEMP[34]");continue;
        }
        if(i->opcode==33) {
            struct j250_d3d9_operand a=i->source[0],b=i->source[1];
            const unsigned left[3]={1,2,0},right[3]={2,0,1};
            for(j=0;j<3;j++){a.swizzle[j]=i->source[0].swizzle[left[j]];b.swizzle[j]=i->source[1].swizzle[right[j]];}
            multiply(&l,&a,&b);put(&l.w,"MOV TEMP[35], TEMP[34]\n");
            for(j=0;j<3;j++){a.swizzle[j]=i->source[0].swizzle[right[j]];b.swizzle[j]=i->source[1].swizzle[left[j]];}
            multiply(&l,&a,&b);put(&l.w,"ADD TEMP[34], TEMP[35], -TEMP[34]\nMOV TEMP[34].w, IMM[2]\n");
            result(&l,i,"TEMP[34]");continue;
        }
        if(i->opcode==16) {
            struct j250_d3d9_operand y=i->source[0];
            for(j=0;j<4;j++)y.swizzle[j]=i->source[0].swizzle[1];
            put(&l.w,"LIT TEMP[34], ");src(&l,i->source,0,0);put(&l.w,"\nCMP TEMP[34].z, ");
            src(&l,&y,1,0);put(&l.w,", TEMP[34], IMM[0]\n");result(&l,i,"TEMP[34]");continue;
        }
        if(i->opcode==17) {
            struct j250_d3d9_operand a=i->source[0],b=i->source[1];
            multiply(&l,&a,&b);put(&l.w,"MOV TEMP[35], TEMP[34]\nMOV TEMP[35].x, IMM[2]\nMOV TEMP[35].z, ");
            src(&l,&a,0,0);put(&l.w,"\nMOV TEMP[35].w, ");src(&l,&b,0,0);put(&l.w,"\n");
            result(&l,i,"TEMP[35]");continue;
        }
        if(i->opcode==90) {
            multiply(&l,i->source,i->source+1);put(&l.w,"ADD TEMP[32], TEMP[34].xxxx, TEMP[34].yyyy\nADD TEMP[32], TEMP[32], ");
            src(&l,i->source+2,0,0);put(&l.w,"\n");result(&l,i,"TEMP[32]");continue;
        }
        if(i->opcode==5 || i->opcode==4 || i->opcode==8 || i->opcode==9) {
            multiply(&l,i->source,i->source+1);
            if(i->opcode==4){put(&l.w,"ADD TEMP[34], TEMP[34], ");src(&l,i->source+2,0,0);put(&l.w,"\n");}
            if(i->opcode==8 || i->opcode==9) {
                put(&l.w,"ADD TEMP[32], TEMP[34].xxxx, TEMP[34].yyyy\nADD TEMP[32], TEMP[32], TEMP[34].zzzz\n");
                if(i->opcode==9)put(&l.w,"ADD TEMP[32], TEMP[32], TEMP[34].wwww\n");
                result(&l,i,"TEMP[32]");
            } else result(&l,i,"TEMP[34]");
            continue;
        }
        switch(i->opcode) {
        case 1:case 35:case 46:op="MOV";break;case 2:case 3:op="ADD";break;
        case 6:op="RCP";break;case 7:op="RSQ";break;
        case 10:op="MIN";break;case 11:op="MAX";break;case 19:op="FRC";break;
        case 12:op="SLT";break;case 13:op="SGE";break;case 14:op="EX2";break;
        case 15:op="LG2";break;case 34:op="SSG";break;case 91:op="DDX";break;case 92:op="DDY";break;
        case 94:op=comparison(i->controls);break;
        default:return error_at(error,J250_D3D9_UNSUPPORTED_OPCODE,i);
        }
        put(&l.w,op);put(&l.w," TEMP[34]");
        for(j=0;j<i->source_count;j++){
            if(i->opcode==34 && j>0)continue;
            put(&l.w,", ");src(&l,i->source+j,i->opcode==3 && j==1,i->opcode==35 || i->opcode==7 || i->opcode==15);
        }
        put(&l.w,"\n");
        if(i->opcode==6)put(&l.w,"MIN TEMP[34], TEMP[34], IMM[1]\nMAX TEMP[34], TEMP[34], -IMM[1]\n");
        if(i->opcode==7)put(&l.w,"MIN TEMP[34], TEMP[34], IMM[1]\n");
        if(i->opcode==15)put(&l.w,"MAX TEMP[34], TEMP[34], -IMM[1]\n");
        result(&l,i,"TEMP[34]");
    }
    put(&l.w,"END\n");*required=l.w.length+1u;
    if(capacity<*required){if(text && capacity)text[0]=0;return error_at(error,J250_D3D9_OUTPUT_TOO_SMALL,NULL);}
    text[l.w.length]=0;return J250_D3D9_OK;
}
