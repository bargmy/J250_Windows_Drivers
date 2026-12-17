/* SPDX-License-Identifier: MIT
 * Original bounded integration; pipeline sequencing and register fields follow
 * Mesa 24.3.0 freedreno a3xx fd3_emit/program/gmem/draw (Rob Clark, 2013).
 * See PROVENANCE.md. No Linux driver function or proprietary shader is used.
 */
#include "j250_a3xx_raster.h"
#include <stdbool.h>

/* EXPERIMENT: blended draws normally go through the GMEM tile path, which
 * needs one full pipeline drain per 192x160 tile because 128 KiB GMEM holds
 * exactly one. Direct (GMEM bypass) mode programs the same blend state and
 * lets the raster unit read the destination from memory instead, so a whole
 * draw renders in a single submission. */
#ifdef J250_TEST_DIRECT_BLEND
#define J250_DIRECT_BLEND_OK 1
#else
#define J250_DIRECT_BLEND_OK 0
#endif

/* Used only by unused generated field helpers. Dynamic FP is not used here. */
static inline uint32_t fui(float value)
{ union { float f; uint32_t u; } v; v.f=value; return v.u; }
extern uint16_t _mesa_float_to_half(float);
#include "adreno_common.xml.h"
#include "adreno_pm4.xml.h"
#include "a3xx.xml.h"
#include "j250_a3xx_programs.h"

struct stream { uint32_t *words; size_t n, capacity; };
static void word(struct stream *s,uint32_t value)
{ if(s->words&&s->n<s->capacity)s->words[s->n]=value; ++s->n; }
static void packet(struct stream *s,uint32_t op,uint32_t count)
{ word(s,0xc0000000u|((count-1u)<<16)|(op<<8)); }
static void reg(struct stream *s,uint32_t index,uint32_t value)
{ word(s,index);word(s,value); }
static void wait_idle(struct stream *s)
{ packet(s,CP_WAIT_FOR_IDLE,1);word(s,0); }
static void protected_mode(struct stream *s,uint32_t enabled)
{ packet(s,CP_SET_PROTECTED_MODE,1);word(s,enabled); }
static void cache_flush(struct stream *s)
{
    wait_idle(s);
    reg(s,REG_A3XX_UCHE_CACHE_INVALIDATE0_REG,0);
    reg(s,REG_A3XX_UCHE_CACHE_INVALIDATE1_REG,0x90000000u);
}

static int range(uint32_t address,uint32_t size)
{ return size && (uint64_t)address+size<=UINT64_C(0x100000000); }
static int overlap(uint32_t a,uint32_t an,uint32_t b,uint32_t bn)
{ return (uint64_t)a+an>b && (uint64_t)b+bn>a; }
static int allowed(const struct j250_a3xx_draw *d,uint32_t a,uint32_t n,uint32_t access)
{
    uint32_t i;
    if(!range(a,n))return 0;
    for(i=0;i<d->region_count;i++) {
        const struct j250_a3xx_raster_region *r=d->regions+i;
        if((r->access&access)==access && a>=r->address &&
           (uint64_t)a+n<=(uint64_t)r->address+r->bytes)return 1;
    }
    return 0;
}
struct a3xx_fmt_info {
    enum a3xx_color_fmt rb_fmt;
    enum a3xx_tex_fmt tex_fmt;
    enum a3xx_color_swap swap;
    enum a3xx_tex_swiz swiz_x, swiz_y, swiz_z, swiz_w;
    uint32_t srgb, bpp, is_bc, write_mask, rb_capable;
};

static const struct a3xx_fmt_info *fmt_info(uint32_t layout)
{
    static const struct a3xx_fmt_info table[] = {
        /* 0: BGRA8 */
        { RB_R8G8B8A8_UNORM, TFMT_8_8_8_8_UNORM, WXYZ, A3XX_TEX_Z, A3XX_TEX_Y, A3XX_TEX_X, A3XX_TEX_W, 0, 4, 0, 15, 1 },
        /* 1: RGBA8 */
        { RB_R8G8B8A8_UNORM, TFMT_8_8_8_8_UNORM, WZYX, A3XX_TEX_X, A3XX_TEX_Y, A3XX_TEX_Z, A3XX_TEX_W, 0, 4, 0, 15, 1 },
        /* 2: BGRX8 */
        { RB_R8G8B8A8_UNORM, TFMT_8_8_8_8_UNORM, WXYZ, A3XX_TEX_Z, A3XX_TEX_Y, A3XX_TEX_X, A3XX_TEX_ONE, 0, 4, 0, 7, 1 },
        /* 3: RGBX8 */
        { RB_R8G8B8A8_UNORM, TFMT_8_8_8_8_UNORM, WZYX, A3XX_TEX_X, A3XX_TEX_Y, A3XX_TEX_Z, A3XX_TEX_ONE, 0, 4, 0, 7, 1 },
        /* 4: BGRA8_SRGB */
        { RB_R8G8B8A8_UNORM, TFMT_8_8_8_8_UNORM, WXYZ, A3XX_TEX_Z, A3XX_TEX_Y, A3XX_TEX_X, A3XX_TEX_W, 1, 4, 0, 15, 1 },
        /* 5: RGBA8_SRGB */
        { RB_R8G8B8A8_UNORM, TFMT_8_8_8_8_UNORM, WZYX, A3XX_TEX_X, A3XX_TEX_Y, A3XX_TEX_Z, A3XX_TEX_W, 1, 4, 0, 15, 1 },
        /* 6: A8 */
        { RB_A8_UNORM, TFMT_8_UNORM, WZYX, A3XX_TEX_ZERO, A3XX_TEX_ZERO, A3XX_TEX_ZERO, A3XX_TEX_X, 0, 1, 0, 8, 1 },
        /* 7: B5G6R5 */
        { RB_R5G6B5_UNORM, TFMT_5_6_5_UNORM, WXYZ, A3XX_TEX_Z, A3XX_TEX_Y, A3XX_TEX_X, A3XX_TEX_ONE, 0, 2, 0, 7, 1 },
        /* 8: B5G5R5A1 */
        { RB_R5G5B5A1_UNORM, TFMT_5_5_5_1_UNORM, WXYZ, A3XX_TEX_Z, A3XX_TEX_Y, A3XX_TEX_X, A3XX_TEX_W, 0, 2, 0, 15, 1 },
        /* 9: R16G16F */
        { RB_R16G16_FLOAT, TFMT_16_16_FLOAT, WZYX, A3XX_TEX_X, A3XX_TEX_Y, A3XX_TEX_ZERO, A3XX_TEX_ONE, 0, 4, 0, 3, 1 },
        /* 10: R16G16B16A16F */
        { RB_R16G16B16A16_FLOAT, TFMT_16_16_16_16_FLOAT, WZYX, A3XX_TEX_X, A3XX_TEX_Y, A3XX_TEX_Z, A3XX_TEX_W, 0, 8, 0, 15, 1 },
        /* 11: BC1 */
        { RB_NONE, TFMT_DXT1, WZYX, A3XX_TEX_X, A3XX_TEX_Y, A3XX_TEX_Z, A3XX_TEX_W, 0, 8, 1, 0, 0 },
        /* 12: BC2 */
        { RB_NONE, TFMT_DXT3, WZYX, A3XX_TEX_X, A3XX_TEX_Y, A3XX_TEX_Z, A3XX_TEX_W, 0, 16, 1, 0, 0 },
        /* 13: BC3 */
        { RB_NONE, TFMT_DXT5, WZYX, A3XX_TEX_X, A3XX_TEX_Y, A3XX_TEX_Z, A3XX_TEX_W, 0, 16, 1, 0, 0 },
        /* 14: R8_UNORM samples (R,0,0,1), unlike alpha-only masks. */
        { RB_NONE, TFMT_8_UNORM, WZYX, A3XX_TEX_X, A3XX_TEX_ZERO, A3XX_TEX_ZERO, A3XX_TEX_ONE, 0, 1, 0, 0, 0 },
    };
    return layout < sizeof(table)/sizeof(table[0]) ? &table[layout] : NULL;
}

static int valid_blend_factor(uint32_t f)
{
    return f<=FACTOR_ONE || (f>=FACTOR_SRC_COLOR && f<=FACTOR_SRC_ALPHA_SATURATE);
}

static int validate(const struct j250_a3xx_draw *d,const struct j250_a3xx_textured_draw *texture,int gmem)
{
    uint32_t i,j,addresses[32],sizes[32],count=0;uint64_t pixels,vertices;
    const struct a3xx_fmt_info *tfi=NULL,*texfi=NULL;
    uint32_t mrt_n;
    if(!d || d->blend>3u || (!gmem && d->blend && d->blend!=3u && !J250_DIRECT_BLEND_OK) || d->cull>6u || (d->cull&3u)==3u || d->clip>1u ||
       (d->clip&&(d->left>d->right||d->top>d->bottom||d->right>=d->width||d->bottom>=d->height))||
        d->chip_id!=0x03000620u || !d->region_count ||
       d->region_count>J250_A3XX_RASTER_MAX_REGIONS ||
       !d->width || !d->height || d->width>J250_A3XX_RASTER_MAX_WIDTH || d->height>J250_A3XX_RASTER_MAX_HEIGHT ||
       (d->pitch&127u) || d->pitch>J250_A3XX_RASTER_MAX_PITCH ||
       (d->target_address&31u) || (d->vertex_address&3u) ||
       (d->vs_address&31u) || (d->fs_address&31u) ||
       (d->vs_private_address&4095u) || (d->fs_private_address&4095u) ||
       !d->vertex_count || d->vertex_count>65535u ||
       ((!d->custom_shaders || d->prim_type!=DI_PT_TRISTRIP) && (d->vertex_count%3u)) ||
       (d->custom_shaders && d->prim_type==DI_PT_TRISTRIP && d->vertex_count<3u) ||
       d->private_bytes<8192u || d->mrt_count>4u || d->custom_shaders>1u ||
       d->vtx_attr_count>J250_A3XX_MAX_VTX_ATTRS)return J250_A3XX_RASTER_INVALID;
    tfi=fmt_info(d->color_layout);
    if(!tfi || !tfi->rb_capable || d->pitch<d->width*tfi->bpp)return J250_A3XX_RASTER_INVALID;
    if(!gmem && d->blend==3u && d->general_blend.enable && !J250_DIRECT_BLEND_OK)return J250_A3XX_RASTER_INVALID;
    if(d->blend==3u) {
        const struct j250_a3xx_blend_desc *b=&d->general_blend;
        if(b->enable>1u || !valid_blend_factor(b->rgb_src) || !valid_blend_factor(b->rgb_dst) ||
           !valid_blend_factor(b->alpha_src) || !valid_blend_factor(b->alpha_dst) ||
           b->rgb_op>BLEND_MAX_DST_SRC || b->alpha_op>BLEND_MAX_DST_SRC || b->write_mask>15u)
            return J250_A3XX_RASTER_INVALID;
    }
    if(d->custom_shaders) {
        if(!d->vs_bytes || !d->fs_bytes || d->vs_meta.varying_count>16u ||
           !d->vs_meta.instruction_groups || d->vs_meta.instruction_groups>512u ||
           !d->fs_meta.instruction_groups || d->fs_meta.instruction_groups>512u ||
           d->vs_meta.full_registers>48u || d->fs_meta.full_registers>48u ||
           d->vs_meta.constant_vec4s>512u || d->fs_meta.constant_vec4s>512u ||
           d->vs_const_vec4s>512u || d->fs_const_vec4s>512u ||
           (d->vs_const_address&15u) || (d->fs_const_address&15u) ||
           (d->vs_const_vec4s && !d->vs_const_address) ||
           (d->fs_const_vec4s && !d->fs_const_address) ||
           (d->index_size && d->index_size!=2u && d->index_size!=4u) ||
           d->index_bounds_valid>1u ||
           (d->index_bounds_valid && d->index_min>d->index_max) ||
           (d->index_size && ((d->index_address&3u) || (uint64_t)d->vertex_count*d->index_size>d->index_bytes)))
            return J250_A3XX_RASTER_INVALID;
    } else {
        if(d->vs_bytes<(texture?sizeof(j250_a3xx_tex_vs_code):sizeof(j250_a3xx_vs_code)) ||
           d->fs_bytes<(texture?sizeof(j250_a3xx_tex_fs_code):sizeof(j250_a3xx_fs_code)))
            return J250_A3XX_RASTER_INVALID;
    }
    if(texture) {
        if(texture->tex_count) {
            if(texture->tex_count>J250_A3XX_MAX_TEXTURES)return J250_A3XX_RASTER_INVALID;
            for(i=0;i<texture->tex_count;i++){
                const struct j250_a3xx_tex_binding *tb=&texture->textures[i];
                uint32_t row_elems, row_count;
                if(!tb->address)continue;
                texfi=fmt_info(tb->layout);
                if(!texfi || !tb->width || !tb->height || tb->width>4096u || tb->height>4096u ||
                   (tb->address&31u) || (tb->pitch&127u) || tb->pitch>16384u ||
                   tb->min_filter>J250_A3XX_LINEAR || tb->mag_filter>J250_A3XX_LINEAR ||
                   tb->address_u>J250_A3XX_MIRROR || tb->address_v>J250_A3XX_MIRROR)
                    return J250_A3XX_RASTER_INVALID;
                row_elems=texfi->is_bc?((tb->width+3u)>>2):tb->width;
                row_count=texfi->is_bc?((tb->height+3u)>>2):tb->height;
                if(tb->pitch<row_elems*texfi->bpp || (uint64_t)row_count*tb->pitch>tb->bytes)
                    return J250_A3XX_RASTER_INVALID;
            }
        } else {
            uint32_t row_elems, row_count;
            texfi=fmt_info(texture->texture_layout);
            if(!texfi || !texture->texture_width || !texture->texture_height ||
               texture->texture_width>4096u || texture->texture_height>4096u ||
               (texture->texture_address&31u) || (texture->texture_pitch&127u) ||
               texture->texture_pitch>16384u ||
               texture->min_filter>J250_A3XX_LINEAR || texture->mag_filter>J250_A3XX_LINEAR ||
               texture->address_u>J250_A3XX_MIRROR || texture->address_v>J250_A3XX_MIRROR)
                return J250_A3XX_RASTER_INVALID;
            row_elems=texfi->is_bc?((texture->texture_width+3u)>>2):texture->texture_width;
            row_count=texfi->is_bc?((texture->texture_height+3u)>>2):texture->texture_height;
            if(texture->texture_pitch<row_elems*texfi->bpp ||
               (uint64_t)row_count*texture->texture_pitch>texture->texture_bytes)
                return J250_A3XX_RASTER_INVALID;
        }
    }
    if(d->depth.format>2u)return J250_A3XX_RASTER_INVALID;
    if(d->depth.format) {
        uint32_t dbpp=d->depth.format==1u?4u:2u;
        if((d->depth.address&4095u) || (d->depth.pitch&127u) ||
           d->depth.pitch<d->width*dbpp || d->depth.pitch>16384u ||
           (uint64_t)d->height*d->depth.pitch>d->depth.bytes ||
           d->depth.func>FUNC_ALWAYS || d->depth.stencil_func>FUNC_ALWAYS ||
           d->depth.stencil_fail>STENCIL_DECR_WRAP || d->depth.stencil_zfail>STENCIL_DECR_WRAP ||
           d->depth.stencil_pass>STENCIL_DECR_WRAP)
            return J250_A3XX_RASTER_INVALID;
    }
    for(i=0;i<d->region_count;i++) {
        const struct j250_a3xx_raster_region *r=d->regions+i;
        if(!range(r->address,r->bytes) || !r->access || (r->access&~3u))
            return J250_A3XX_RASTER_INVALID;
        for(j=0;j<i;j++)if(overlap(r->address,r->bytes,d->regions[j].address,
                                  d->regions[j].bytes))return J250_A3XX_RASTER_INVALID;
    }
    pixels=(uint64_t)d->height*d->pitch;
    if(!d->custom_shaders || !d->vtx_attr_count) {
        uint32_t vstride = d->vertex_stride ? d->vertex_stride : (texture?48u:32u);
        if(vstride<16u || vstride>256u || (vstride&3u))return J250_A3XX_RASTER_INVALID;
        vertices=(uint64_t)d->vertex_count*vstride;
        if(vertices>d->vertex_bytes)return J250_A3XX_RASTER_INVALID;
    }
    if(pixels>d->target_bytes)
        return J250_A3XX_RASTER_INVALID;
    mrt_n=d->mrt_count?d->mrt_count:1u;
    if(d->mrt_count) {
        for(i=0;i<mrt_n;i++) {
            const struct j250_a3xx_mrt_desc *m=&d->mrt[i];
            const struct a3xx_fmt_info *mfi=fmt_info(m->color_layout);
            if(!mfi || !mfi->rb_capable || (m->address&31u) || (m->pitch&127u) ||
               m->pitch<d->width*mfi->bpp || m->pitch>16384u ||
               (uint64_t)d->height*m->pitch>m->bytes)
                return J250_A3XX_RASTER_INVALID;
            addresses[count]=m->address;sizes[count]=m->bytes;++count;
        }
    } else {
        addresses[count]=d->target_address;sizes[count]=d->target_bytes;++count;
    }
    if(d->custom_shaders && d->vtx_attr_count) {
        for(i=0;i<d->vtx_attr_count;i++) {
            if((d->vtx_attrs[i].address&3u) || d->vtx_attrs[i].stride>256u || (d->vtx_attrs[i].stride&3u))
                return J250_A3XX_RASTER_INVALID;
            if(!allowed(d,d->vtx_attrs[i].address,d->vtx_attrs[i].stride?d->vtx_attrs[i].stride:4u,J250_A3XX_RASTER_READ))
                return J250_A3XX_RASTER_ADDRESS;
        }
    } else {
        addresses[count]=d->vertex_address;sizes[count]=d->vertex_bytes;++count;
    }
    addresses[count]=d->vs_address;sizes[count]=d->vs_bytes;++count;
    addresses[count]=d->fs_address;sizes[count]=d->fs_bytes;++count;
    addresses[count]=d->vs_private_address;sizes[count]=d->private_bytes;++count;
    addresses[count]=d->fs_private_address;sizes[count]=d->private_bytes;++count;
    if(texture){
        if(texture->tex_count){
            if(texture->tex_count>J250_A3XX_MAX_TEXTURES)return J250_A3XX_RASTER_INVALID;
            for(i=0;i<texture->tex_count;i++){
                const struct j250_a3xx_tex_binding *tb=&texture->textures[i];
                if(!tb->address)continue;
                if(count<40u){addresses[count]=tb->address;sizes[count]=tb->bytes;++count;}
            }
        } else if(texture->texture_address){
            addresses[count]=texture->texture_address;sizes[count]=texture->texture_bytes;++count;
        }
    }
    if(d->custom_shaders && d->vs_const_vec4s){addresses[count]=d->vs_const_address;sizes[count]=d->vs_const_vec4s*16u;++count;}
    if(d->custom_shaders && d->fs_const_vec4s){addresses[count]=d->fs_const_address;sizes[count]=d->fs_const_vec4s*16u;++count;}
    if(d->custom_shaders && d->index_size){addresses[count]=d->index_address;sizes[count]=d->index_bytes;++count;}
    if(d->depth.format){addresses[count]=d->depth.address;sizes[count]=d->depth.bytes;++count;}
    {
        uint32_t priv_base = mrt_n + (d->custom_shaders && d->vtx_attr_count ? 0u : 1u) + 2u;
        for(i=0;i<count;i++) {
            uint32_t access;
            if(i<mrt_n) access=j250_a3xx_target_access(d);
            else if(d->depth.format && i==count-1u) access=d->depth.write_enable?3u:1u;
            else if(i==priv_base || i==priv_base+1u) access=3u;
            else access=1u;
        if(!allowed(d,addresses[i],sizes[i],access))return J250_A3XX_RASTER_ADDRESS;
        for(j=0;j<i;j++)if(overlap(addresses[i],sizes[i],addresses[j],sizes[j]))
            return J250_A3XX_RASTER_ADDRESS;
        }
    }
    return J250_A3XX_RASTER_OK;
}

/* Exact IEEE-754 encoding of n/2 for n<=8192, without floating-point work
 * in kernel context. No rounding is necessary for these small integers. */
static uint32_t half_integer(uint32_t n)
{
    uint32_t bit=0,t=n;
    if(!n)return 0;
    while(t>>1){t>>=1;++bit;}
    return ((bit+126u)<<23)|((n-(1u<<bit))<<(23u-bit));
}

static void restore(struct stream *s,const struct j250_a3xx_draw *d,int textured)
{
    unsigned i;
    protected_mode(s,0);wait_idle(s);
    packet(s,CP_INVALIDATE_STATE,1);word(s,0x7fffu);
    reg(s,REG_A3XX_SP_VS_PVT_MEM_PARAM_REG,0x08000001u);
    reg(s,REG_A3XX_SP_VS_PVT_MEM_ADDR_REG,d->vs_private_address);
    reg(s,REG_A3XX_SP_VS_PVT_MEM_SIZE_REG,0);
    reg(s,REG_A3XX_SP_FS_PVT_MEM_PARAM_REG,0x08000001u);
    reg(s,REG_A3XX_SP_FS_PVT_MEM_ADDR_REG,d->fs_private_address);
    reg(s,REG_A3XX_SP_FS_PVT_MEM_SIZE_REG,0);
    reg(s,REG_A3XX_PC_VERTEX_REUSE_BLOCK_CNTL,11);
    reg(s,REG_A3XX_GRAS_SC_CONTROL,
        A3XX_GRAS_SC_CONTROL_RENDER_MODE(RB_RENDERING_PASS)|
        A3XX_GRAS_SC_CONTROL_MSAA_SAMPLES(MSAA_ONE));
    reg(s,REG_A3XX_RB_MSAA_CONTROL,A3XX_RB_MSAA_CONTROL_DISABLE|
        A3XX_RB_MSAA_CONTROL_SAMPLES(MSAA_ONE)|A3XX_RB_MSAA_CONTROL_SAMPLE_MASK(0xffff));
    reg(s,REG_A3XX_RB_ALPHA_REF,0);reg(s,REG_A3XX_GRAS_CL_GB_CLIP_ADJ,0);
    reg(s,REG_A3XX_GRAS_TSE_DEBUG_ECO,1);
    reg(s,REG_A3XX_TPL1_TP_VS_TEX_OFFSET,
        textured?0:A3XX_TPL1_TP_VS_TEX_OFFSET_SAMPLEROFFSET(16)|
        A3XX_TPL1_TP_VS_TEX_OFFSET_MEMOBJOFFSET(16)|
        A3XX_TPL1_TP_VS_TEX_OFFSET_BASETABLEPTR(16*16));
    reg(s,REG_A3XX_TPL1_TP_FS_TEX_OFFSET,textured?
        A3XX_TPL1_TP_FS_TEX_OFFSET_SAMPLEROFFSET(16)|
        A3XX_TPL1_TP_FS_TEX_OFFSET_MEMOBJOFFSET(16)|
        A3XX_TPL1_TP_FS_TEX_OFFSET_BASETABLEPTR(16*16):0);
    reg(s,REG_A3XX_VPC_VARY_CYLWRAP_ENABLE_0,0);
    reg(s,REG_A3XX_VPC_VARY_CYLWRAP_ENABLE_1,0);
    reg(s,REG_A3XX_UNKNOWN_0E43,1);reg(s,REG_A3XX_UNKNOWN_0F03,1);
    reg(s,REG_A3XX_UNKNOWN_0EE0,3);reg(s,REG_A3XX_UNKNOWN_0C3D,1);
    reg(s,REG_A3XX_HLSQ_PERFCOUNTER0_SELECT,0);
    reg(s,REG_A3XX_HLSQ_CONST_VSPRESV_RANGE_REG,0);
    reg(s,REG_A3XX_HLSQ_CONST_FSPRESV_RANGE_REG,0);
    cache_flush(s);
    reg(s,REG_A3XX_GRAS_SU_POINT_MINMAX,0xffc00010u);
    reg(s,REG_A3XX_GRAS_SU_POINT_SIZE,8);
    reg(s,REG_A3XX_PC_RESTART_INDEX,0xffffffffu);
    reg(s,REG_A3XX_RB_WINDOW_OFFSET,0);
    for(i=0;i<4;i++) {
        uint32_t cval = (d->blend==3u) ? d->general_blend.constant_rgba[i] : (i==3?0x3c0000ffu:0u);
        reg(s,REG_A3XX_RB_BLEND_RED+i,cval);
    }
    for(i=0;i<24;i++)reg(s,REG_A3XX_GRAS_CL_USER_PLANE(0)+i,0);
    reg(s,REG_A3XX_PC_VSTREAM_CONTROL,0);
    packet(s,CP_EVENT_WRITE,1);word(s,CACHE_FLUSH);
    wait_idle(s);
}

static void render_state(struct stream *s,const struct j250_a3xx_draw *d)
{
    uint32_t i, mrt_n = d->mrt_count ? d->mrt_count : 1u;
    const struct a3xx_fmt_info *tfi = fmt_info(d->color_layout);
    reg(s,REG_A3XX_RB_FRAME_BUFFER_DIMENSION,
        A3XX_RB_FRAME_BUFFER_DIMENSION_WIDTH(d->width)|A3XX_RB_FRAME_BUFFER_DIMENSION_HEIGHT(d->height));
    for(i=0;i<4;i++) {
        uint32_t active = (i < mrt_n);
        uint32_t layout = d->mrt_count ? d->mrt[i].color_layout : d->color_layout;
        uint32_t addr = d->mrt_count ? d->mrt[i].address : d->target_address;
        uint32_t pitch = d->mrt_count ? d->mrt[i].pitch : d->pitch;
        const struct a3xx_fmt_info *mfi = active ? fmt_info(layout) : NULL;
        uint32_t wmask = active ? ((d->mrt_count ? (d->mrt[i].write_mask & 15u) :
                                   (d->blend==3u ? (d->general_blend.write_mask & 15u) : mfi->write_mask))) : 0u;
        uint32_t blend_on = active && ((d->blend==1u || d->blend==2u) || (d->blend==3u && d->general_blend.enable));
        reg(s,REG_A3XX_RB_MRT_BUF_INFO(i),!active?0:
            A3XX_RB_MRT_BUF_INFO_COLOR_FORMAT(mfi->rb_fmt)|
            A3XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE(LINEAR)|
            A3XX_RB_MRT_BUF_INFO_COLOR_SWAP(mfi->swap)|
            (mfi->srgb?A3XX_RB_MRT_BUF_INFO_COLOR_SRGB:0u)|
            A3XX_RB_MRT_BUF_INFO_COLOR_BUF_PITCH(pitch));
        reg(s,REG_A3XX_RB_MRT_BUF_BASE(i),!active?0:A3XX_RB_MRT_BUF_BASE_COLOR_BUF_BASE(addr));
        reg(s,REG_A3XX_SP_FS_IMAGE_OUTPUT_REG(i),!active?0:
            A3XX_SP_FS_IMAGE_OUTPUT_REG_MRTFORMAT(mfi->rb_fmt));
        reg(s,REG_A3XX_RB_MRT_CONTROL(i),A3XX_RB_MRT_CONTROL_ROP_CODE(ROP_COPY)|
            (blend_on?(A3XX_RB_MRT_CONTROL_READ_DEST_ENABLE|A3XX_RB_MRT_CONTROL_BLEND|
                       A3XX_RB_MRT_CONTROL_BLEND2):0u)|
            A3XX_RB_MRT_CONTROL_COMPONENT_ENABLE(wmask));
        if(d->blend==3u && active) {
            const struct j250_a3xx_blend_desc *b=&d->general_blend;
            reg(s,REG_A3XX_RB_MRT_BLEND_CONTROL(i),A3XX_RB_MRT_BLEND_CONTROL_CLAMP_ENABLE|
                A3XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR((enum adreno_rb_blend_factor)b->rgb_src)|
                A3XX_RB_MRT_BLEND_CONTROL_RGB_BLEND_OPCODE((enum a3xx_rb_blend_opcode)b->rgb_op)|
                A3XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR((enum adreno_rb_blend_factor)b->rgb_dst)|
                A3XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR((enum adreno_rb_blend_factor)b->alpha_src)|
                A3XX_RB_MRT_BLEND_CONTROL_ALPHA_BLEND_OPCODE((enum a3xx_rb_blend_opcode)b->alpha_op)|
                A3XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR((enum adreno_rb_blend_factor)b->alpha_dst));
        } else {
            reg(s,REG_A3XX_RB_MRT_BLEND_CONTROL(i),A3XX_RB_MRT_BLEND_CONTROL_CLAMP_ENABLE|
                A3XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR(active&&d->blend==2?FACTOR_SRC_ALPHA:FACTOR_ONE)|
                A3XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR(active&&d->blend?FACTOR_ONE_MINUS_SRC_ALPHA:FACTOR_ZERO)|
                A3XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR(active&&d->blend?FACTOR_ONE_MINUS_SRC_ALPHA:FACTOR_ZERO)|
                A3XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR(FACTOR_ONE));
        }
    }
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_TL,0);
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_BR,
        A3XX_GRAS_SC_SCREEN_SCISSOR_BR_X(d->width-1)|A3XX_GRAS_SC_SCREEN_SCISSOR_BR_Y(d->height-1));
    reg(s,REG_A3XX_GRAS_SC_WINDOW_SCISSOR_TL,d->clip?
        A3XX_GRAS_SC_WINDOW_SCISSOR_TL_X(d->left)|A3XX_GRAS_SC_WINDOW_SCISSOR_TL_Y(d->top):0);
    reg(s,REG_A3XX_GRAS_SC_WINDOW_SCISSOR_BR,
        A3XX_GRAS_SC_WINDOW_SCISSOR_BR_X(d->clip?d->right:d->width-1)|A3XX_GRAS_SC_WINDOW_SCISSOR_BR_Y(d->clip?d->bottom:d->height-1));
    reg(s,REG_A3XX_RB_MODE_CONTROL,A3XX_RB_MODE_CONTROL_RENDER_MODE(RB_RENDERING_PASS)|
        A3XX_RB_MODE_CONTROL_GMEM_BYPASS|A3XX_RB_MODE_CONTROL_MARB_CACHE_SPLIT_MODE|
        A3XX_RB_MODE_CONTROL_MRT(mrt_n-1u));
    reg(s,REG_A3XX_RB_RENDER_CONTROL,A3XX_RB_RENDER_CONTROL_BIN_WIDTH(d->pitch/tfi->bpp));
    if(d->depth.format) {
        enum adreno_rb_depth_format dfmt = (d->depth.format==1u) ? DEPTHX_24_8 : DEPTHX_16;
        uint32_t dctl = (d->depth.test_enable ? (A3XX_RB_DEPTH_CONTROL_Z_TEST_ENABLE | A3XX_RB_DEPTH_CONTROL_Z_READ_ENABLE) : 0u) |
                        (d->depth.test_enable && d->depth.write_enable ? A3XX_RB_DEPTH_CONTROL_Z_WRITE_ENABLE : 0u) |
                        A3XX_RB_DEPTH_CONTROL_ZFUNC((enum adreno_compare_func)d->depth.func);
        reg(s,REG_A3XX_RB_DEPTH_CONTROL,dctl);
        reg(s,REG_A3XX_RB_DEPTH_INFO,A3XX_RB_DEPTH_INFO_DEPTH_FORMAT(dfmt)|
            A3XX_RB_DEPTH_INFO_DEPTH_BASE(d->depth.address));
        reg(s,REG_A3XX_RB_DEPTH_PITCH,A3XX_RB_DEPTH_PITCH(d->depth.pitch));
        reg(s,REG_A3XX_RB_STENCIL_CONTROL,d->depth.stencil_enable ?
            (A3XX_RB_STENCIL_CONTROL_STENCIL_ENABLE | A3XX_RB_STENCIL_CONTROL_STENCIL_READ |
             (d->depth.stencil_enable_bf ? A3XX_RB_STENCIL_CONTROL_STENCIL_ENABLE_BF : 0u) |
             A3XX_RB_STENCIL_CONTROL_FUNC((enum adreno_compare_func)d->depth.stencil_func) |
             A3XX_RB_STENCIL_CONTROL_FAIL((enum adreno_stencil_op)d->depth.stencil_fail) |
             A3XX_RB_STENCIL_CONTROL_ZFAIL((enum adreno_stencil_op)d->depth.stencil_zfail) |
             A3XX_RB_STENCIL_CONTROL_ZPASS((enum adreno_stencil_op)d->depth.stencil_pass) |
             (d->depth.stencil_enable_bf ? (
                 A3XX_RB_STENCIL_CONTROL_FUNC_BF((enum adreno_compare_func)d->depth.stencil_func_bf) |
                 A3XX_RB_STENCIL_CONTROL_FAIL_BF((enum adreno_stencil_op)d->depth.stencil_fail_bf) |
                 A3XX_RB_STENCIL_CONTROL_ZFAIL_BF((enum adreno_stencil_op)d->depth.stencil_zfail_bf) |
                 A3XX_RB_STENCIL_CONTROL_ZPASS_BF((enum adreno_stencil_op)d->depth.stencil_pass_bf)) : 0u)) : 0u);
        reg(s,REG_A3XX_RB_STENCILREFMASK,d->depth.stencil_enable ?
            (A3XX_RB_STENCILREFMASK_STENCILREF(d->depth.stencil_ref) |
             A3XX_RB_STENCILREFMASK_STENCILMASK(d->depth.stencil_read_mask) |
             A3XX_RB_STENCILREFMASK_STENCILWRITEMASK(d->depth.stencil_write_mask)) : 0u);
        reg(s,REG_A3XX_RB_STENCILREFMASK_BF,(d->depth.stencil_enable && d->depth.stencil_enable_bf) ?
            (A3XX_RB_STENCILREFMASK_BF_STENCILREF(d->depth.stencil_ref) |
             A3XX_RB_STENCILREFMASK_BF_STENCILMASK(d->depth.stencil_read_mask) |
             A3XX_RB_STENCILREFMASK_BF_STENCILWRITEMASK(d->depth.stencil_write_mask)) : 0u);
    } else {
        reg(s,REG_A3XX_RB_DEPTH_CONTROL,0);reg(s,REG_A3XX_RB_STENCIL_CONTROL,0);
        reg(s,REG_A3XX_RB_STENCILREFMASK,0);reg(s,REG_A3XX_RB_STENCILREFMASK_BF,0);
    }
    uint32_t poly_off = (d->poly_offset_scale || d->poly_offset_offset) ? A3XX_GRAS_SU_MODE_CONTROL_POLY_OFFSET : 0u;
    reg(s,REG_A3XX_GRAS_SU_MODE_CONTROL,d->cull|poly_off|(2u<<A3XX_GRAS_SU_MODE_CONTROL_LINEHALFWIDTH__SHIFT));
    reg(s,REG_A3XX_GRAS_SU_POLY_OFFSET_SCALE,d->poly_offset_scale);
    reg(s,REG_A3XX_GRAS_SU_POLY_OFFSET_OFFSET,d->poly_offset_offset);
    reg(s,REG_A3XX_GRAS_CL_CLIP_CNTL,A3XX_GRAS_CL_CLIP_CNTL_ZERO_GB_SCALE_Z|
        ((!d->custom_shaders || d->fs_meta.barycentric_regid!=252u) ?
            A3XX_GRAS_CL_CLIP_CNTL_IJ_PERSP_CENTER : 0u)|
        (d->depth_clip_disable?A3XX_GRAS_CL_CLIP_CNTL_ZCLIP_DISABLE:0u));
    uint32_t stride_vpc = d->custom_shaders ? ((d->fs_meta.total_input_components + 3u) / 4u) : 2u;
    if(stride_vpc > 0u && stride_vpc < 2u) stride_vpc = 2u;
    reg(s,REG_A3XX_PC_PRIM_VTX_CNTL,A3XX_PC_PRIM_VTX_CNTL_STRIDE_IN_VPC(stride_vpc)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_FRONT_PTYPE(PC_DRAW_TRIANGLES)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_BACK_PTYPE(PC_DRAW_TRIANGLES));
    wait_idle(s);
    if(d->has_viewport && d->vp_w && d->vp_h) {
        reg(s,REG_A3XX_GRAS_CL_VPORT_XOFFSET,half_integer(d->vp_x*2u + d->vp_w - 1u));
        reg(s,REG_A3XX_GRAS_CL_VPORT_XSCALE,half_integer(d->vp_w));
        reg(s,REG_A3XX_GRAS_CL_VPORT_YOFFSET,half_integer(d->vp_y*2u + d->vp_h - 1u));
        reg(s,REG_A3XX_GRAS_CL_VPORT_YSCALE,half_integer(d->vp_h)|0x80000000u);
        reg(s,REG_A3XX_GRAS_CL_VPORT_ZOFFSET,d->vp_zmin);
        reg(s,REG_A3XX_GRAS_CL_VPORT_ZSCALE,d->vp_zmax);
    } else {
        reg(s,REG_A3XX_GRAS_CL_VPORT_XOFFSET,half_integer(d->width-1));
        reg(s,REG_A3XX_GRAS_CL_VPORT_XSCALE,half_integer(d->width));
        reg(s,REG_A3XX_GRAS_CL_VPORT_YOFFSET,half_integer(d->height-1));
        reg(s,REG_A3XX_GRAS_CL_VPORT_YSCALE,half_integer(d->height)|0x80000000u);
        reg(s,REG_A3XX_GRAS_CL_VPORT_ZOFFSET,0);reg(s,REG_A3XX_GRAS_CL_VPORT_ZSCALE,0x3f800000u);
    }
    reg(s,REG_A3XX_RB_Z_CLAMP_MIN,0);reg(s,REG_A3XX_RB_Z_CLAMP_MAX,0x00ffffffu);
}

#define PIPE(field) (textured?J250_TEX_##field:J250_##field)
static void program_state(struct stream *s,const struct j250_a3xx_draw *d,int textured)
{
    uint32_t i,hlsq0=A3XX_HLSQ_CONTROL_0_REG_FSTHREADSIZE(FOUR_QUADS)|
        A3XX_HLSQ_CONTROL_0_REG_FSSUPERTHREADENABLE|
        A3XX_HLSQ_CONTROL_0_REG_SPSHADERRESTART|A3XX_HLSQ_CONTROL_0_REG_SPCONSTFULLUPDATE;
    reg(s,REG_A3XX_HLSQ_CONTROL_0_REG,hlsq0);
    /* Synchronize CP shadow as required by the working compute baseline. */
    packet(s,CP_SET_CONSTANT,2);word(s,0x40200u);word(s,hlsq0);
    reg(s,REG_A3XX_HLSQ_CONTROL_1_REG,A3XX_HLSQ_CONTROL_1_REG_VSTHREADSIZE(TWO_QUADS)|
        A3XX_HLSQ_CONTROL_1_REG_VSSUPERTHREADENABLE|
        A3XX_HLSQ_CONTROL_1_REG_FRAGCOORDXYREGID(252)|A3XX_HLSQ_CONTROL_1_REG_FRAGCOORDZWREGID(252));
    reg(s,REG_A3XX_HLSQ_CONTROL_2_REG,A3XX_HLSQ_CONTROL_2_REG_PRIMALLOCTHRESHOLD(31)|
        A3XX_HLSQ_CONTROL_2_REG_FACENESSREGID(252));
    reg(s,REG_A3XX_HLSQ_CONTROL_3_REG,
        A3XX_HLSQ_CONTROL_3_REG_IJPERSPCENTERREGID(d->custom_shaders ? d->fs_meta.barycentric_regid : PIPE(FS_IJ_PERP_PIXEL_REGID))|
        A3XX_HLSQ_CONTROL_3_REG_IJNONPERSPCENTERREGID(252)|
        A3XX_HLSQ_CONTROL_3_REG_IJPERSPCENTROIDREGID(252)|
        A3XX_HLSQ_CONTROL_3_REG_IJNONPERSPCENTROIDREGID(252));
    uint32_t vs_grp = d->custom_shaders ? d->vs_meta.instruction_groups : PIPE(VS_INSTRUCTION_GROUPS);
    uint32_t fs_grp = d->custom_shaders ? d->fs_meta.instruction_groups : PIPE(FS_INSTRUCTION_GROUPS);
    uint32_t vs_full = d->custom_shaders ? d->vs_meta.full_registers : PIPE(VS_FULL_REGISTERS);
    uint32_t fs_full = d->custom_shaders ? d->fs_meta.full_registers : PIPE(FS_FULL_REGISTERS);
    uint32_t vs_half = d->custom_shaders ? d->vs_meta.half_registers : PIPE(VS_HALF_REGISTERS);
    uint32_t fs_half = d->custom_shaders ? d->fs_meta.half_registers : PIPE(FS_HALF_REGISTERS);
    uint32_t vs_in = d->custom_shaders ? d->vs_meta.total_input_components : PIPE(VS_TOTAL_INPUT_COMPONENTS);
    uint32_t vs_consts = d->custom_shaders ? d->vs_meta.constant_vec4s : 0u;
    uint32_t fs_sys = d->custom_shaders ? d->fs_meta.sysval_components : PIPE(FS_SYSTEM_INPUT_COMPONENTS);
    uint32_t fs_consts = d->custom_shaders ? d->fs_meta.constant_vec4s : PIPE(FS_CONSTANT_VEC4S);
    uint32_t fs_in = d->custom_shaders ? d->fs_meta.total_input_components : PIPE(FS_TOTAL_INPUT_COMPONENTS);
    uint32_t vs_pos = d->custom_shaders ? d->vs_meta.position_regid : PIPE(VS_POSITION_REGID);
    uint32_t vs_psize = d->custom_shaders ? (d->vs_meta.point_size_regid ? d->vs_meta.point_size_regid : 252u) : PIPE(VS_PSIZE_REGID);
    uint32_t fs_depth = d->custom_shaders ? d->fs_meta.depth_regid : 252u;
    /* fd3_program.c: BUFFER holds up to 128 instruction groups total; larger
     * pairs move one or both stages to the instruction cache.  The cache
     * window grows into the other stage's buffer space. */
    enum a3xx_instrbuffermode vs_buffer=BUFFER, fs_buffer=BUFFER;
    uint32_t vs_bufsz=vs_grp, fs_bufsz=fs_grp, fs_obj_off;
    if(vs_grp+fs_grp>128u) {
        if(fs_grp<112u) { vs_buffer=CACHE; vs_bufsz=256u-fs_grp; }
        else if(vs_grp<112u) { fs_buffer=CACHE; fs_bufsz=256u-vs_grp; }
        else { vs_buffer=fs_buffer=CACHE; vs_bufsz=fs_bufsz=192u; }
    }
    fs_obj_off = (fs_buffer==BUFFER) ? (128u-fs_bufsz) : (256u-fs_bufsz);
    reg(s,REG_A3XX_HLSQ_VS_CONTROL_REG,A3XX_HLSQ_VS_CONTROL_REG_CONSTSTARTOFFSET(0)|
        A3XX_HLSQ_VS_CONTROL_REG_CONSTLENGTH(vs_consts)|
        A3XX_HLSQ_VS_CONTROL_REG_INSTRLENGTH(vs_bufsz));
    reg(s,REG_A3XX_HLSQ_FS_CONTROL_REG,A3XX_HLSQ_FS_CONTROL_REG_CONSTSTARTOFFSET(128)|
        A3XX_HLSQ_FS_CONTROL_REG_CONSTLENGTH(fs_consts)|
        A3XX_HLSQ_FS_CONTROL_REG_INSTRLENGTH(fs_bufsz));
    reg(s,REG_A3XX_SP_SP_CTRL_REG,A3XX_SP_SP_CTRL_REG_SLEEPMODE(1)|
        A3XX_SP_SP_CTRL_REG_CONSTMODE((vs_consts+fs_consts)>256u?1u:0u));
    reg(s,REG_A3XX_SP_VS_LENGTH_REG,vs_grp);
    reg(s,REG_A3XX_SP_VS_CTRL_REG0,A3XX_SP_VS_CTRL_REG0_THREADMODE(MULTI)|
        A3XX_SP_VS_CTRL_REG0_INSTRBUFFERMODE(vs_buffer)|
        (vs_buffer==CACHE?A3XX_SP_VS_CTRL_REG0_CACHEINVALID:0u)|
        A3XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT(vs_half)|
        A3XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT(vs_full)|
        A3XX_SP_VS_CTRL_REG0_THREADSIZE(TWO_QUADS)|A3XX_SP_VS_CTRL_REG0_SUPERTHREADMODE|
        A3XX_SP_VS_CTRL_REG0_LENGTH(vs_bufsz));
    reg(s,REG_A3XX_SP_VS_CTRL_REG1,A3XX_SP_VS_CTRL_REG1_INITIALOUTSTANDING(vs_in)|
        A3XX_SP_VS_CTRL_REG1_CONSTLENGTH(vs_consts)|
        A3XX_SP_VS_CTRL_REG1_CONSTFOOTPRINT(vs_consts?vs_consts-1u:0u));
    /* A constant fragment shader has zero VPC stride. Exporting the legacy
     * color in that case disagrees with both the PC and fragment stage. */
    uint32_t vs_out_vars = d->custom_shaders ? d->vs_meta.varying_count : (textured?2u:1u);
    reg(s,REG_A3XX_SP_VS_PARAM_REG,A3XX_SP_VS_PARAM_REG_POSREGID(vs_pos)|
        A3XX_SP_VS_PARAM_REG_PSIZEREGID(vs_psize)|A3XX_SP_VS_PARAM_REG_TOTALVSOUTVAR(vs_out_vars));
    if(d->custom_shaders) {
        const struct j250_a3xx_shader_meta *vm=&d->vs_meta;
        uint32_t pair, reg_cnt = (vm->varying_count + 1u) / 2u;
        uint32_t vpc_cnt = (vm->varying_count + 3u) / 4u;
        for(pair=0; pair<reg_cnt; pair++) {
            uint32_t a = pair*2u, b = a + 1u;
            reg(s,REG_A3XX_SP_VS_OUT_REG(pair),
                A3XX_SP_VS_OUT_REG_A_REGID(vm->varying_regids[a])|A3XX_SP_VS_OUT_REG_A_COMPMASK(vm->varying_masks[a]&15u)|
                (b<vm->varying_count?(A3XX_SP_VS_OUT_REG_B_REGID(vm->varying_regids[b])|A3XX_SP_VS_OUT_REG_B_COMPMASK(vm->varying_masks[b]&15u)):0u));
        }
        for(pair=0; pair<vpc_cnt; pair++) {
            uint32_t base = pair*4u;
            reg(s,REG_A3XX_SP_VS_VPC_DST_REG(pair),
                A3XX_SP_VS_VPC_DST_REG_OUTLOC0(vm->varying_locs[base])|
                A3XX_SP_VS_VPC_DST_REG_OUTLOC1(base+1u<vm->varying_count?vm->varying_locs[base+1u]:8u)|
                A3XX_SP_VS_VPC_DST_REG_OUTLOC2(base+2u<vm->varying_count?vm->varying_locs[base+2u]:8u)|
                A3XX_SP_VS_VPC_DST_REG_OUTLOC3(base+3u<vm->varying_count?vm->varying_locs[base+3u]:8u));
        }
    } else {
        reg(s,REG_A3XX_SP_VS_OUT_REG(0),textured?
            A3XX_SP_VS_OUT_REG_A_REGID(J250_TEX_VS_COLOR_OUTPUT)|A3XX_SP_VS_OUT_REG_A_COMPMASK(15)|
            A3XX_SP_VS_OUT_REG_B_REGID(J250_TEX_VS_UV_OUTPUT)|A3XX_SP_VS_OUT_REG_B_COMPMASK(3):
            A3XX_SP_VS_OUT_REG_A_REGID(J250_VS_COLOR_OUTPUT)|A3XX_SP_VS_OUT_REG_A_COMPMASK(15));
        reg(s,REG_A3XX_SP_VS_VPC_DST_REG(0),A3XX_SP_VS_VPC_DST_REG_OUTLOC0(8)|
            A3XX_SP_VS_VPC_DST_REG_OUTLOC1(textured?12:8)|A3XX_SP_VS_VPC_DST_REG_OUTLOC2(8)|A3XX_SP_VS_VPC_DST_REG_OUTLOC3(8));
    }
    reg(s,REG_A3XX_SP_VS_OBJ_OFFSET_REG,0);reg(s,REG_A3XX_SP_VS_OBJ_START_REG,d->vs_address);
    reg(s,REG_A3XX_SP_FS_LENGTH_REG,fs_grp);
    reg(s,REG_A3XX_SP_FS_CTRL_REG0,A3XX_SP_FS_CTRL_REG0_THREADMODE(MULTI)|
        A3XX_SP_FS_CTRL_REG0_INSTRBUFFERMODE(fs_buffer)|
        (fs_buffer==CACHE?A3XX_SP_FS_CTRL_REG0_CACHEINVALID:0u)|
        A3XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT(fs_half)|
        A3XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT(fs_full)|
        A3XX_SP_FS_CTRL_REG0_INOUTREGOVERLAP|A3XX_SP_FS_CTRL_REG0_THREADSIZE(FOUR_QUADS)|
        A3XX_SP_FS_CTRL_REG0_SUPERTHREADMODE|
        ((d->custom_shaders && (d->fs_meta.flags&J250_A3XX_META_NEEDS_PIXEL_LOD))?A3XX_SP_FS_CTRL_REG0_PIXLODENABLE:0u)|
        A3XX_SP_FS_CTRL_REG0_LENGTH(fs_bufsz));
    reg(s,REG_A3XX_SP_FS_CTRL_REG1,A3XX_SP_FS_CTRL_REG1_INITIALOUTSTANDING(fs_sys)|
        A3XX_SP_FS_CTRL_REG1_CONSTLENGTH(fs_consts)|
        A3XX_SP_FS_CTRL_REG1_CONSTFOOTPRINT(fs_consts?fs_consts-1u:0u)|
        A3XX_SP_FS_CTRL_REG1_HALFPRECVAROFFSET(63));
    reg(s,REG_A3XX_SP_FS_OBJ_OFFSET_REG,
        A3XX_SP_FS_OBJ_OFFSET_REG_CONSTOBJECTOFFSET(vs_consts>128u?vs_consts:128u)|
        A3XX_SP_FS_OBJ_OFFSET_REG_SHADEROBJOFFSET(fs_obj_off));
    reg(s,REG_A3XX_SP_FS_OBJ_START_REG,d->fs_address);
    reg(s,REG_A3XX_SP_FS_OUTPUT_REG,A3XX_SP_FS_OUTPUT_REG_DEPTH_REGID(fs_depth));
    for(i=0;i<4;i++) {
        uint32_t creg = d->custom_shaders ? d->fs_meta.color_regid[i] : (i?252u:PIPE(FS_COLOR_REGID));
        reg(s,REG_A3XX_SP_FS_MRT_REG(i),A3XX_SP_FS_MRT_REG_REGID(creg));
    }
    reg(s,REG_A3XX_VPC_ATTR,A3XX_VPC_ATTR_TOTALATTR(fs_in)|A3XX_VPC_ATTR_THRDASSIGN(1)|A3XX_VPC_ATTR_LMSIZE(1));
    reg(s,REG_A3XX_VPC_PACK,A3XX_VPC_PACK_NUMFPNONPOSVAR(fs_in)|A3XX_VPC_PACK_NUMNONPOSVSVAR(fs_in));
    uint32_t vinterp[4]={0,0,0,0}, flatshade[2]={0,0};
    if(d->custom_shaders && d->vs_meta.varying_count<=16u) {
        for(i=0;i<d->vs_meta.varying_count;i++) {
            uint32_t mode=d->vs_meta.varying_interp[i];
            if(mode==1u) {
                uint32_t loc=(d->vs_meta.varying_locs[i]>=8u)?(d->vs_meta.varying_locs[i]-8u):0u;
                uint32_t comp;
                for(comp=0;comp<4u;comp++) {
                    uint32_t c=loc+comp;
                    if(c<64u) {
                        vinterp[c/16u]|=(1u<<((c%16u)*2u));
                        flatshade[c/32u]|=(1u<<(c%32u));
                    }
                }
            }
        }
    }
    for(i=0;i<4;i++) {
        reg(s,REG_A3XX_VPC_VARYING_INTERP_MODE(i),vinterp[i]);
        reg(s,REG_A3XX_VPC_VARYING_PS_REPL_MODE(i),0);
    }
    reg(s,REG_A3XX_SP_FS_FLAT_SHAD_MODE_REG_0,flatshade[0]);
    reg(s,REG_A3XX_SP_FS_FLAT_SHAD_MODE_REG_1,flatshade[1]);
    if(vs_buffer==BUFFER) {
        packet(s,CP_LOAD_STATE,2);
        word(s,CP_LOAD_STATE_0_STATE_SRC(SS_INDIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_VERT_SHADER)|
            CP_LOAD_STATE_0_NUM_UNIT(vs_grp));
        word(s,d->vs_address|CP_LOAD_STATE_1_STATE_TYPE(ST_SHADER));
        reg(s,REG_A3XX_VFD_PERFCOUNTER0_SELECT,0);
    }
    if(fs_buffer==BUFFER) {
        packet(s,CP_LOAD_STATE,2);
        word(s,CP_LOAD_STATE_0_STATE_SRC(SS_INDIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_SHADER)|
            CP_LOAD_STATE_0_NUM_UNIT(fs_grp));
        word(s,d->fs_address|CP_LOAD_STATE_1_STATE_TYPE(ST_SHADER));
        reg(s,REG_A3XX_VFD_PERFCOUNTER0_SELECT,0);
    }
    if(d->custom_shaders && d->vs_const_vec4s && d->vs_const_address) {
        packet(s,CP_LOAD_STATE,2);
        word(s,CP_LOAD_STATE_0_DST_OFF(0)|CP_LOAD_STATE_0_STATE_SRC(SS_INDIRECT)|
            CP_LOAD_STATE_0_STATE_BLOCK(SB_VERT_SHADER)|CP_LOAD_STATE_0_NUM_UNIT(d->vs_const_vec4s*2u));
        word(s,d->vs_const_address|CP_LOAD_STATE_1_STATE_TYPE(ST_CONSTANTS));
    }
    if(d->custom_shaders && d->fs_const_vec4s && d->fs_const_address) {
        packet(s,CP_LOAD_STATE,2);
        /* SB_FRAG_SHADER addresses are stage-relative (fd3_emit_const_bo).
         * HLSQ and SP already select the fragment constant bank. */
        word(s,CP_LOAD_STATE_0_DST_OFF(0)|CP_LOAD_STATE_0_STATE_SRC(SS_INDIRECT)|
            CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_SHADER)|CP_LOAD_STATE_0_NUM_UNIT(d->fs_const_vec4s*2u));
        word(s,d->fs_const_address|CP_LOAD_STATE_1_STATE_TYPE(ST_CONSTANTS));
    }
    /* render_state already set the VPC stride in vec4s, not components. */
    packet(s,CP_EVENT_WRITE,1);word(s,HLSQ_FLUSH);
}

static void vertices(struct stream *s,const struct j250_a3xx_draw *d,int textured)
{
    unsigned i,count;
    if(d->custom_shaders && d->vtx_attr_count) {
        count=d->vtx_attr_count;
        for(i=0;i<count;i++) {
            const struct j250_a3xx_vtx_attr *a=&d->vtx_attrs[i];
            uint32_t next=(i+1u<count)?A3XX_VFD_FETCH_INSTR_0_SWITCHNEXT:0u;
            uint32_t next_dec=(i+1u<count)?A3XX_VFD_DECODE_INSTR_SWITCHNEXT:0u;
            uint32_t fs=a->shift_cnt?a->shift_cnt:16u;
            reg(s,REG_A3XX_VFD_FETCH_INSTR_0(i),
                A3XX_VFD_FETCH_INSTR_0_FETCHSIZE(fs-1u)|
                A3XX_VFD_FETCH_INSTR_0_BUFSTRIDE(a->stride)|
                A3XX_VFD_FETCH_INSTR_0_INDEXCODE(i)|
                (a->per_instance?A3XX_VFD_FETCH_INSTR_0_INSTANCED:0u)|
                A3XX_VFD_FETCH_INSTR_0_STEPRATE(a->step_rate?a->step_rate:1u)|next);
            reg(s,REG_A3XX_VFD_FETCH_INSTR_1(i),a->address);
            reg(s,REG_A3XX_VFD_DECODE_INSTR(i),
                A3XX_VFD_DECODE_INSTR_CONSTFILL|
                A3XX_VFD_DECODE_INSTR_WRITEMASK(a->write_mask&15u)|
                A3XX_VFD_DECODE_INSTR_FORMAT((enum a3xx_vtx_fmt)a->vfmt)|
                A3XX_VFD_DECODE_INSTR_SWAP((enum a3xx_color_swap)a->swap)|
                A3XX_VFD_DECODE_INSTR_REGID(a->regid)|
                A3XX_VFD_DECODE_INSTR_SHIFTCNT(fs)|
                A3XX_VFD_DECODE_INSTR_LASTCOMPVALID|
                (a->is_int?A3XX_VFD_DECODE_INSTR_INT:0u)|next_dec);
        }
        reg(s,REG_A3XX_VFD_CONTROL_0,
            A3XX_VFD_CONTROL_0_TOTALATTRTOVS(d->vs_meta.total_input_components)|
            A3XX_VFD_CONTROL_0_PACKETSIZE(2)|
            A3XX_VFD_CONTROL_0_STRMDECINSTRCNT(count)|
            A3XX_VFD_CONTROL_0_STRMFETCHINSTRCNT(count));
    } else {
        uint32_t stride=d->vertex_stride?d->vertex_stride:(textured?48u:32u);
        count=textured?3u:2u;
        if(stride<count*16u)count=stride/16u;
        for(i=0;i<count;i++) {
            reg(s,REG_A3XX_VFD_FETCH_INSTR_0(i),A3XX_VFD_FETCH_INSTR_0_FETCHSIZE(15)|
                A3XX_VFD_FETCH_INSTR_0_BUFSTRIDE(stride)|A3XX_VFD_FETCH_INSTR_0_INDEXCODE(i)|
                A3XX_VFD_FETCH_INSTR_0_STEPRATE(1)|(i+1u<count?A3XX_VFD_FETCH_INSTR_0_SWITCHNEXT:0));
            reg(s,REG_A3XX_VFD_FETCH_INSTR_1(i),d->vertex_address+i*16u);
            reg(s,REG_A3XX_VFD_DECODE_INSTR(i),A3XX_VFD_DECODE_INSTR_CONSTFILL|
                A3XX_VFD_DECODE_INSTR_WRITEMASK(15)|A3XX_VFD_DECODE_INSTR_FORMAT(VFMT_32_32_32_32_FLOAT)|
                A3XX_VFD_DECODE_INSTR_SWAP(WZYX)|A3XX_VFD_DECODE_INSTR_REGID(
                    i==2?J250_TEX_VS_INPUT_UV_REGID:i?PIPE(VS_INPUT_COLOR_REGID):PIPE(VS_INPUT_POSITION_REGID))|
                A3XX_VFD_DECODE_INSTR_SHIFTCNT(16)|A3XX_VFD_DECODE_INSTR_LASTCOMPVALID|
                (i+1u<count?A3XX_VFD_DECODE_INSTR_SWITCHNEXT:0));
        }
        reg(s,REG_A3XX_VFD_CONTROL_0,A3XX_VFD_CONTROL_0_TOTALATTRTOVS(PIPE(VS_TOTAL_INPUT_COMPONENTS))|
            A3XX_VFD_CONTROL_0_PACKETSIZE(2)|A3XX_VFD_CONTROL_0_STRMDECINSTRCNT(count)|
            A3XX_VFD_CONTROL_0_STRMFETCHINSTRCNT(count));
    }
    reg(s,REG_A3XX_VFD_CONTROL_1,A3XX_VFD_CONTROL_1_MAXSTORAGE(1)|
        A3XX_VFD_CONTROL_1_REGID4VTX(252)|A3XX_VFD_CONTROL_1_REGID4INST(252));
    reg(s,REG_A3XX_VFD_VS_THREADING_THRESHOLD,A3XX_VFD_VS_THREADING_THRESHOLD_REGID_THRESHOLD(15)|
        A3XX_VFD_VS_THREADING_THRESHOLD_REGID_VTXCNT(252));
    {
        uint32_t vfd_min=0u,vfd_max=0xffffffffu;
        if(d->index_bounds_valid) {
            int64_t bias=d->index_size?(int64_t)d->base_vertex_offset:0;
            int64_t mn=(int64_t)d->index_min+bias,mx=(int64_t)d->index_max+bias;
            vfd_min=(mn>0xffffffffll)?0xffffffffu:(mn<0?0u:(uint32_t)mn);
            vfd_max=(mx>0xffffffffll)?0xffffffffu:(mx<0?0u:(uint32_t)mx);
        } else if(!d->index_size && d->vertex_count) {
            /* Preserve the legacy non-indexed auto-range when the caller did
             * not supply explicit bounds. */
            vfd_min=0u;vfd_max=d->vertex_count-1u;
        }
        reg(s,REG_A3XX_VFD_INDEX_MIN,vfd_min);reg(s,REG_A3XX_VFD_INDEX_MAX,vfd_max);
    }
    reg(s,REG_A3XX_VFD_INSTANCEID_OFFSET,d->base_instance);
    reg(s,REG_A3XX_VFD_INDEX_OFFSET,d->index_size?(uint32_t)d->base_vertex_offset:d->draw_start);
}

static void emit_single_tex(struct stream *s,uint32_t slot,const struct j250_a3xx_tex_binding *tb)
{
    static const enum a3xx_tex_clamp wrap[]={A3XX_TEX_CLAMP_TO_EDGE,A3XX_TEX_REPEAT,A3XX_TEX_MIRROR_REPEAT};
    const struct a3xx_fmt_info *tfi=fmt_info(tb->layout);
    uint32_t i, levels = tb->levels ? tb->levels : 1u;
    uint32_t max_lod = tb->max_lod ? tb->max_lod : ((levels > 1u) ? ((levels - 1u) << 6) : 8u);
    if(levels > 16u) levels = 16u;
    packet(s,CP_LOAD_STATE,4);
    word(s,CP_LOAD_STATE_0_DST_OFF(16u+slot)|CP_LOAD_STATE_0_STATE_SRC(SS_DIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_TEX)|CP_LOAD_STATE_0_NUM_UNIT(1));
    word(s,CP_LOAD_STATE_1_STATE_TYPE(ST_SHADER));
    word(s,A3XX_TEX_SAMP_0_XY_MIN(tb->min_filter==J250_A3XX_LINEAR?A3XX_TEX_LINEAR:A3XX_TEX_NEAREST)|
        A3XX_TEX_SAMP_0_XY_MAG(tb->mag_filter==J250_A3XX_LINEAR?A3XX_TEX_LINEAR:A3XX_TEX_NEAREST)|
        (tb->mip_filter?A3XX_TEX_SAMP_0_MIPFILTER_LINEAR:0u)|
        A3XX_TEX_SAMP_0_WRAP_S(wrap[tb->address_u%3u])|A3XX_TEX_SAMP_0_WRAP_T(wrap[tb->address_v%3u])|
        A3XX_TEX_SAMP_0_WRAP_R(wrap[tb->address_w%3u]));
    word(s,(max_lod<<A3XX_TEX_SAMP_1_MAX_LOD__SHIFT)|(tb->min_lod<<A3XX_TEX_SAMP_1_MIN_LOD__SHIFT));
    packet(s,CP_LOAD_STATE,6);
    word(s,CP_LOAD_STATE_0_DST_OFF(16u+slot)|CP_LOAD_STATE_0_STATE_SRC(SS_DIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_TEX)|CP_LOAD_STATE_0_NUM_UNIT(1));
    word(s,CP_LOAD_STATE_1_STATE_TYPE(ST_CONSTANTS));
    word(s,A3XX_TEX_CONST_0_TILE_MODE(LINEAR)|A3XX_TEX_CONST_0_TYPE(A3XX_TEX_2D)|
        A3XX_TEX_CONST_0_FMT(tfi->tex_fmt)|
        (tfi->srgb?A3XX_TEX_CONST_0_SRGB:0u)|
        A3XX_TEX_CONST_0_SWIZ_X(tfi->swiz_x)|
        A3XX_TEX_CONST_0_SWIZ_Y(tfi->swiz_y)|
        A3XX_TEX_CONST_0_SWIZ_Z(tfi->swiz_z)|
        A3XX_TEX_CONST_0_SWIZ_W(tfi->swiz_w)|
        A3XX_TEX_CONST_0_MIPLVLS(levels-1u));
    word(s,A3XX_TEX_CONST_1_PITCHALIGN(3)|A3XX_TEX_CONST_1_WIDTH(tb->width)|A3XX_TEX_CONST_1_HEIGHT(tb->height));
    word(s,A3XX_TEX_CONST_2_PITCH(tb->pitch)|A3XX_TEX_CONST_2_INDX(16u*slot));word(s,0);
    packet(s,CP_LOAD_STATE,18);
    word(s,CP_LOAD_STATE_0_DST_OFF(256u+16u*slot)|CP_LOAD_STATE_0_STATE_SRC(SS_DIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_MIPADDR)|CP_LOAD_STATE_0_NUM_UNIT(16));
    word(s,CP_LOAD_STATE_1_STATE_TYPE(ST_CONSTANTS));
    for(i=0;i<16u;i++){
        uint32_t addr=(i<levels)?(tb->address+tb->mip_offsets[tb->first_mip+i]):0u;
        word(s,addr);
    }
}

static void texture_state(struct stream *s,const struct j250_a3xx_textured_draw *t)
{
    if(t->tex_count){
        uint32_t k;
        for(k=0;k<t->tex_count && k<J250_A3XX_MAX_TEXTURES;k++){
            if(t->textures[k].address)emit_single_tex(s,k,&t->textures[k]);
        }
    } else if(t->texture_address) {
        struct j250_a3xx_tex_binding tb={0};
        tb.address=t->texture_address;tb.bytes=t->texture_bytes;
        tb.width=t->texture_width;tb.height=t->texture_height;tb.pitch=t->texture_pitch;
        tb.layout=t->texture_layout;tb.levels=1u;
        tb.min_filter=t->min_filter;tb.mag_filter=t->mag_filter;
        tb.address_u=t->address_u;tb.address_v=t->address_v;
        emit_single_tex(s,0u,&tb);
    }
}
static void draw_call(struct stream *s,const struct j250_a3xx_draw *d)
{
    uint32_t prim=d->custom_shaders&&d->prim_type?d->prim_type:DI_PT_TRILIST;
    uint32_t inst=d->custom_shaders&&d->instance_count?d->instance_count:1u;
    /* freedreno DRAW() always asserts the pre-draw initiator and stores
     * instance_count-1 in bits 24..31 (freedreno_util.h, fd_draw_emit). */
    uint32_t draw_inst=(inst?inst-1u:0u)&0xffu;
    if(d->custom_shaders && d->index_size) {
        enum pc_di_index_size isz=(d->index_size==4u)?INDEX_SIZE_32_BIT:INDEX_SIZE_16_BIT;
        packet(s,CP_DRAW_INDX,5);word(s,0);
        word(s,CP_DRAW_INDX_1_PRIM_TYPE(prim)|CP_DRAW_INDX_1_SOURCE_SELECT(DI_SRC_SEL_DMA)|
            CP_DRAW_INDX_1_INDEX_SIZE(isz)|CP_DRAW_INDX_1_VIS_CULL(IGNORE_VISIBILITY)|
            CP_DRAW_INDX_1_PRE_DRAW_INITIATOR_ENABLE|
            CP_DRAW_INDX_1_NUM_INSTANCES(draw_inst));
        word(s,d->vertex_count);
        word(s,d->index_address);
        /* CP_DRAW_INDX takes the consumed byte count, not the remaining
         * allocation capacity. validate() checked this product in 64 bits. */
        word(s,d->vertex_count*d->index_size);
    } else {
        packet(s,CP_DRAW_INDX,3);word(s,0);
        word(s,prim|(DI_SRC_SEL_AUTO_INDEX<<6)|(IGNORE_VISIBILITY<<9)|
            CP_DRAW_INDX_1_PRE_DRAW_INITIATOR_ENABLE|(draw_inst<<24));
        word(s,d->vertex_count);
    }
}
static void build(struct stream *s,const struct j250_a3xx_draw *d,const struct j250_a3xx_textured_draw *texture)
{
    restore(s,d,texture!=NULL);render_state(s,d);program_state(s,d,texture!=NULL);
    if(texture)texture_state(s,texture);
    vertices(s,d,texture!=NULL);
    draw_call(s,d);
    packet(s,CP_EVENT_WRITE,1);word(s,HLSQ_FLUSH);wait_idle(s);
    packet(s,CP_EVENT_WRITE,1);word(s,CACHE_FLUSH);wait_idle(s);
    protected_mode(s,1);
}
int j250_a3xx_build_draw(const struct j250_a3xx_draw *d,uint32_t *out,size_t capacity,size_t *written)
{
    struct stream s={0};int result;
    if(written)*written=0;
    if(!out || !written)return J250_A3XX_RASTER_INVALID;
    result=validate(d,NULL,0);if(result)return result;
    build(&s,d,NULL);
    if(s.n>J250_A3XX_RASTER_WORDS || capacity<s.n)return J250_A3XX_RASTER_CAPACITY;
    s.words=out;s.capacity=capacity;s.n=0;build(&s,d,NULL);*written=s.n;
    return J250_A3XX_RASTER_OK;
}
const uint32_t *j250_a3xx_vertex_program(size_t *bytes)
{ if(bytes)*bytes=sizeof(j250_a3xx_vs_code);return j250_a3xx_vs_code; }
const uint32_t *j250_a3xx_fragment_program(size_t *bytes)
{ if(bytes)*bytes=sizeof(j250_a3xx_fs_code);return j250_a3xx_fs_code; }
int j250_a3xx_build_textured_draw(const struct j250_a3xx_textured_draw *d,uint32_t *out,size_t capacity,size_t *written)
{
    struct stream s={0};int result;
    if(written)*written=0;
    if(!out || !written || !d)return J250_A3XX_RASTER_INVALID;
    result=validate(&d->draw,d,0);if(result)return result;
    build(&s,&d->draw,d);
    if(s.n>J250_A3XX_TEXTURED_WORDS || capacity<s.n)return J250_A3XX_RASTER_CAPACITY;
    s.words=out;s.capacity=capacity;s.n=0;build(&s,&d->draw,d);*written=s.n;
    return J250_A3XX_RASTER_OK;
}
const uint32_t *j250_a3xx_textured_vertex_program(size_t *bytes)
{ if(bytes)*bytes=sizeof(j250_a3xx_tex_vs_code);return j250_a3xx_tex_vs_code; }
const uint32_t *j250_a3xx_textured_fragment_program(size_t *bytes)
{ if(bytes)*bytes=sizeof(j250_a3xx_tex_fs_code);return j250_a3xx_tex_fs_code; }

/* The tile workflow follows Mesa 24.3.0 fd3_gmem.c: restore with ENABLE_GMEM
 * clear, render with ENABLE_GMEM set, then RB_RESOLVE_PASS to system memory.
 * Applications never provide these shaders, vertex uploads or command words. */

static int validate_tile(const struct j250_a3xx_gmem_draw *g)
{
    const struct j250_a3xx_draw *d;
    uint32_t addresses[40],sizes[40],count=0,i,j,tw,th;
    int result;
    if(!g || g->textured>1u)return J250_A3XX_RASTER_INVALID;
    d=&g->scene.draw;
    result=validate(d,g->textured?&g->scene:NULL,1);
    if(result)return result;
    tw=gmem_tile_w(d);th=gmem_tile_h(d);
    if(g->tile_x>=d->width || g->tile_y>=d->height ||
        (((g->tile_x%tw)||(g->tile_y%th)) &&
        (g->tile_x<gmem_origin(d,d->left)||g->tile_y<gmem_origin(d,d->top)||
         (g->tile_x-gmem_origin(d,d->left))%tw||(g->tile_y-gmem_origin(d,d->top))%th)) ||
       (g->restore_vs_address&31u) || (g->restore_fs_address&31u) ||
       (g->resolve_vs_address&31u) || (g->resolve_fs_address&31u) ||
       (g->auxiliary_vertex_address&31u))return J250_A3XX_RASTER_INVALID;
    /* Restoring untouched pixels requires READ even for a replace draw. */
    if(!allowed(d,d->target_address,d->target_bytes,3u))
        return J250_A3XX_RASTER_ADDRESS;
#define RANGE(a,n) do {addresses[count]=(a);sizes[count++]=(uint32_t)(n);} while(0)
    RANGE(d->target_address,d->target_bytes);
    if(!d->custom_shaders || !d->vtx_attr_count)RANGE(d->vertex_address,d->vertex_bytes);
    RANGE(d->vs_address,d->vs_bytes);RANGE(d->fs_address,d->fs_bytes);
    RANGE(d->vs_private_address,d->private_bytes);RANGE(d->fs_private_address,d->private_bytes);
    if(g->textured){
        if(g->scene.tex_count){
            for(j=0;j<g->scene.tex_count;j++)
                if(g->scene.textures[j].address && count<35u)
                    RANGE(g->scene.textures[j].address,g->scene.textures[j].bytes);
        }else{
            RANGE(g->scene.texture_address,g->scene.texture_bytes);
        }
    }
    i=count;
    RANGE(g->restore_vs_address,sizeof(j250_a3xx_tex_vs_code));
    RANGE(g->restore_fs_address,sizeof(j250_a3xx_tex_fs_code));
    RANGE(g->resolve_vs_address,sizeof(j250_a3xx_vs_code));
    RANGE(g->resolve_fs_address,sizeof(j250_a3xx_fs_code));
    RANGE(g->auxiliary_vertex_address,J250_A3XX_GMEM_VERTEX_WORDS*4u);
#undef RANGE
    for(;i<count;i++){
        if(!allowed(d,addresses[i],sizes[i],J250_A3XX_RASTER_READ))
            return J250_A3XX_RASTER_ADDRESS;
        for(j=0;j<i;j++)if(overlap(addresses[i],sizes[i],addresses[j],sizes[j]))
            return J250_A3XX_RASTER_ADDRESS;
    }
    return J250_A3XX_RASTER_OK;
}

static int validate_gmem(const struct j250_a3xx_gmem_draw *g)
{
    int result=validate_tile(g);
    if(result||!g->second)return result;
    if(g->second->second&&g->second->second->second)return J250_A3XX_RASTER_INVALID;
    for(const struct j250_a3xx_gmem_draw *next=g->second;next;next=next->second){
    const struct j250_a3xx_draw *a=&g->scene.draw,*b=&next->scene.draw;
    if(a->depth.format||b->depth.format||a->mrt_count>1||b->mrt_count>1||
       a->target_address!=b->target_address||a->target_bytes!=b->target_bytes||
       a->width!=b->width||a->height!=b->height||a->pitch!=b->pitch||
       a->color_layout!=b->color_layout||a->clip!=b->clip||
       (a->clip&&(a->left!=b->left||a->top!=b->top||a->right!=b->right||a->bottom!=b->bottom))||
       next->tile_x!=g->tile_x||next->tile_y!=g->tile_y||
       next->auxiliary_vertex_address!=g->auxiliary_vertex_address||
       next->restore_vs_address!=g->restore_vs_address||next->restore_fs_address!=g->restore_fs_address||
       next->resolve_vs_address!=g->resolve_vs_address||next->resolve_fs_address!=g->resolve_fs_address)
        return J250_A3XX_RASTER_INVALID;
    result=validate_tile(next);if(result)return result;
    }
    return J250_A3XX_RASTER_OK;
}

/* Correctly rounded n/d for 0<=n<=d<=4096. Integer-only long division avoids
 * floating-point register use and division helper imports in the miniport. */
static uint32_t unit_ratio(uint32_t n,uint32_t d)
{
    uint32_t exponent=127u,fraction=0,i;
    if(!n)return 0;
    while(n<d){n<<=1;--exponent;}
    n-=d;
    for(i=0;i<23u;i++){
        n<<=1;fraction<<=1;
        if(n>=d){n-=d;fraction|=1u;}
    }
    if(n*2u>d || (n*2u==d && (fraction&1u)))++fraction;
    if(fraction==0x800000u){fraction=0;++exponent;}
    return (exponent<<23)|fraction;
}

/* Keep the GMEM pitch and grid unchanged. Only restore/resolve the
 * intersecting 32-pixel blocks, with identical UV and screen origins. */
static uint32_t tile_start(uint32_t pos,uint32_t bin,uint32_t lo,uint32_t clip)
{
    uint32_t start=lo&~31u;
    return clip&&start>pos&&start<pos+bin?start:pos;
}
static uint32_t tile_end(uint32_t pos,uint32_t bin,uint32_t size,uint32_t hi,uint32_t clip)
{
    uint32_t end=pos+bin,limit=(hi+32u)&~31u;
    if(end>size)end=size;
    return clip&&limit>pos&&limit<end?limit:end;
}
static uint32_t tile_left(const struct j250_a3xx_gmem_draw *g)
{
    const struct j250_a3xx_draw *d=&g->scene.draw;
    return tile_start(g->tile_x,gmem_tile_w(d),g->sole_window?g->sole_window->window_left:d->left,d->clip);
}
static uint32_t tile_top(const struct j250_a3xx_gmem_draw *g)
{
    const struct j250_a3xx_draw *d=&g->scene.draw;
    return tile_start(g->tile_y,gmem_tile_h(d),g->sole_window?g->sole_window->window_top:d->top,d->clip);
}
static uint32_t tile_width(const struct j250_a3xx_gmem_draw *g)
{
    const struct j250_a3xx_draw *d=&g->scene.draw;
    return tile_end(g->tile_x,gmem_tile_w(d),d->width,g->sole_window?g->sole_window->window_right:d->right,d->clip)-tile_left(g);
}
static uint32_t tile_height(const struct j250_a3xx_gmem_draw *g)
{
    const struct j250_a3xx_draw *d=&g->scene.draw;
    return tile_end(g->tile_y,gmem_tile_h(d),d->height,g->sole_window?g->sole_window->window_bottom:d->bottom,d->clip)-tile_top(g);
}

int j250_a3xx_build_gmem_vertices(const struct j250_a3xx_gmem_draw *g,
                                uint32_t *out,size_t capacity,size_t *written)
{
    uint32_t uv[4],i,j,w,h;
    int result;
    if(written)*written=0;
    if(!out || !written)return J250_A3XX_RASTER_INVALID;
    result=validate_gmem(g);if(result)return result;
    if(capacity<J250_A3XX_GMEM_VERTEX_WORDS)return J250_A3XX_RASTER_CAPACITY;
    w=tile_width(g);h=tile_height(g);
    uv[0]=unit_ratio(tile_left(g),g->scene.draw.width);
    uv[1]=unit_ratio(tile_left(g)+w,g->scene.draw.width);
    uv[2]=unit_ratio(tile_top(g),g->scene.draw.height);
    uv[3]=unit_ratio(tile_top(g)+h,g->scene.draw.height);
    /* Explicit UVs on both axes avoid RECTLIST diagonal interpolation. */
    for(i=0;i<4;i++){
        uint32_t right=i&1u,bottom=i>>1;
        uint32_t *v=out+i*12u;
        v[0]=right?0x3f800000u:0xbf800000u;
        v[1]=bottom?0xbf800000u:0x3f800000u;
        v[2]=0;v[3]=0x3f800000u;
        for(j=4;j<8;j++)v[j]=0x3f800000u;
        v[8]=uv[right];v[9]=uv[2u+bottom];v[10]=0;v[11]=0x3f800000u;
    }
    /* RECTLIST uses opposite corners, matching Freedreno's solid VBO. */
    for(i=0;i<2;i++){
        uint32_t *v=out+48u+i*8u;
        v[0]=i?0x3f800000u:0xbf800000u;
        v[1]=i?0xbf800000u:0x3f800000u;
        v[2]=v[3]=0x3f800000u;
        for(j=4;j<8;j++)v[j]=0x3f800000u;
    }
    *written=J250_A3XX_GMEM_VERTEX_WORDS;return J250_A3XX_RASTER_OK;
}

static void draw_primitive(struct stream *s,uint32_t primitive,uint32_t count)
{
    packet(s,CP_DRAW_INDX,3);word(s,0);
    word(s,primitive|(DI_SRC_SEL_AUTO_INDEX<<6)|(IGNORE_VISIBILITY<<9)|(1u<<14));
    word(s,count);
}
static void draw_finish(struct stream *s)
{
    packet(s,CP_EVENT_WRITE,1);word(s,HLSQ_FLUSH);wait_idle(s);
#ifndef J250_TEST_CONTIGUOUS_TILES
    /* Standalone streams publish their own color writes. Contiguous tiles
     * keep intermediate color in GMEM; raster_gmem_submit and submit append
     * CACHE_FLUSH_TS plus an idle wait after every resolve. */
    packet(s,CP_EVENT_WRITE,1);word(s,CACHE_FLUSH);wait_idle(s);
#endif
}
static void tile_surface(struct stream *s,const struct j250_a3xx_draw *d,int restore_alpha,uint32_t tw)
{
    reg(s,REG_A3XX_RB_MRT_BUF_INFO(0),
        A3XX_RB_MRT_BUF_INFO_COLOR_FORMAT(RB_R8G8B8A8_UNORM)|
        A3XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE(TILE_32X32)|
        A3XX_RB_MRT_BUF_INFO_COLOR_SWAP(d->color_layout==J250_A3XX_RGBA8?WZYX:WXYZ)|
        A3XX_RB_MRT_BUF_INFO_COLOR_BUF_PITCH(tw*4u));
    reg(s,REG_A3XX_RB_MRT_BUF_BASE(0),0); /* GMEM base, never a user GPU VA */
    if(restore_alpha)reg(s,REG_A3XX_RB_MRT_CONTROL(0),
        A3XX_RB_MRT_CONTROL_ROP_CODE(ROP_COPY)|A3XX_RB_MRT_CONTROL_COMPONENT_ENABLE(15));
    reg(s,REG_A3XX_RB_MODE_CONTROL,A3XX_RB_MODE_CONTROL_RENDER_MODE(RB_RENDERING_PASS)|
        A3XX_RB_MODE_CONTROL_MARB_CACHE_SPLIT_MODE);
}
static void tile_scissor(struct stream *s,const struct j250_a3xx_gmem_draw *g)
{
    uint32_t x=tile_left(g),y=tile_top(g);
    reg(s,REG_A3XX_RB_WINDOW_OFFSET,A3XX_RB_WINDOW_OFFSET_X(x)|
        A3XX_RB_WINDOW_OFFSET_Y(y));
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_TL,
        A3XX_GRAS_SC_SCREEN_SCISSOR_TL_X(x)|A3XX_GRAS_SC_SCREEN_SCISSOR_TL_Y(y));
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_BR,
        A3XX_GRAS_SC_SCREEN_SCISSOR_BR_X(x+tile_width(g)-1u)|
        A3XX_GRAS_SC_SCREEN_SCISSOR_BR_Y(y+tile_height(g)-1u));
}
static void build_gmem(struct stream *s,const struct j250_a3xx_gmem_draw *g)
{
    const struct j250_a3xx_draw *d=&g->scene.draw;
    struct j250_a3xx_textured_draw restore_texture={0};
    struct j250_a3xx_draw *r=&restore_texture.draw;
    uint32_t w=tile_width(g),h=tile_height(g),tw=gmem_tile_w(d),th=gmem_tile_h(d);

    *r=*d;r->blend=0;r->cull=0;r->clip=0;r->depth.format=0;
    /* Restore and resolve use fixed shaders and the auxiliary corner VBO.
     * Never pair those programs with the scene's shader metadata or fetches. */
    r->custom_shaders=0;r->vtx_attr_count=0;r->vertex_stride=0;
    /* Both auxiliary passes use auto indices in their own VBO. */
    r->index_size=0;r->index_bounds_valid=0;r->draw_start=0;
    r->base_vertex_offset=0;r->base_instance=0;
    r->vertex_address=g->auxiliary_vertex_address;r->vertex_count=4;
    r->vs_address=g->restore_vs_address;r->fs_address=g->restore_fs_address;
    restore_texture.texture_address=d->target_address;
    restore_texture.texture_bytes=d->target_bytes;
    restore_texture.texture_width=d->width;restore_texture.texture_height=d->height;
    restore_texture.texture_pitch=d->pitch;restore_texture.texture_layout=d->color_layout;

    /* A contiguous batch has one context and disjoint destination tiles.
     * The previous resolve ended with CACHE_FLUSH_TS and WAIT_FOR_IDLE.
     * Keep fixed state and cached read-only inputs until the next doorbell. */
#ifdef J250_TEST_CONTIGUOUS_TILES
    if(g->same_submission)protected_mode(s,0);
    else
#endif
        restore(s,d,1);
    render_state(s,r);
    reg(s,REG_A3XX_VSC_BIN_SIZE,A3XX_VSC_BIN_SIZE_WIDTH(tw)|
        A3XX_VSC_BIN_SIZE_HEIGHT(th));
    /* Restore destination through the exact existing texture shader. BGRX
     * samples alpha=1, and all four GMEM lanes are initialized on restore. */
    tile_surface(s,r,1,tw);
    reg(s,REG_A3XX_RB_RENDER_CONTROL,A3XX_RB_RENDER_CONTROL_ENABLE_GMEM|
        A3XX_RB_RENDER_CONTROL_BIN_WIDTH(tw)|
        A3XX_RB_RENDER_CONTROL_ALPHA_TEST_FUNC(FUNC_ALWAYS));
    reg(s,REG_A3XX_RB_DEPTH_INFO,0);reg(s,REG_A3XX_RB_DEPTH_PITCH,0);
    reg(s,REG_A3XX_RB_STENCIL_INFO,0);reg(s,REG_A3XX_RB_STENCIL_PITCH,0);
    reg(s,REG_A3XX_RB_WINDOW_OFFSET,0);
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_TL,0);
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_BR,
        A3XX_GRAS_SC_SCREEN_SCISSOR_BR_X(w-1u)|A3XX_GRAS_SC_SCREEN_SCISSOR_BR_Y(h-1u));
    reg(s,REG_A3XX_GRAS_SC_WINDOW_SCISSOR_TL,0);
    reg(s,REG_A3XX_GRAS_SC_WINDOW_SCISSOR_BR,
        A3XX_GRAS_SC_WINDOW_SCISSOR_BR_X(w-1u)|A3XX_GRAS_SC_WINDOW_SCISSOR_BR_Y(h-1u));
    wait_idle(s);
    reg(s,REG_A3XX_GRAS_CL_VPORT_XOFFSET,half_integer(w-1u));
    reg(s,REG_A3XX_GRAS_CL_VPORT_XSCALE,half_integer(w));
    reg(s,REG_A3XX_GRAS_CL_VPORT_YOFFSET,half_integer(h-1u));
    reg(s,REG_A3XX_GRAS_CL_VPORT_YSCALE,half_integer(h)|0x80000000u);
    program_state(s,r,1);texture_state(s,&restore_texture);vertices(s,r,1);
    reg(s,REG_A3XX_GRAS_SC_CONTROL,A3XX_GRAS_SC_CONTROL_RENDER_MODE(RB_RENDERING_PASS)|
        A3XX_GRAS_SC_CONTROL_MSAA_SAMPLES(MSAA_ONE));
    reg(s,REG_A3XX_PC_PRIM_VTX_CNTL,A3XX_PC_PRIM_VTX_CNTL_STRIDE_IN_VPC(2)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_FRONT_PTYPE(PC_DRAW_TRIANGLES)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_BACK_PTYPE(PC_DRAW_TRIANGLES)|
        A3XX_PC_PRIM_VTX_CNTL_PROVOKING_VTX_LAST);
    draw_primitive(s,DI_PT_TRISTRIP,4);draw_finish(s);

    /* Render original geometry with the original full-frame viewport. The
     * tile's global screen scissor and RB offset select only this GMEM tile. */
    for(const struct j250_a3xx_gmem_draw *pass=g;pass;pass=pass->second){
    if(g->second&&!g->measure_all&&!gmem_hits(pass,g->tile_x,g->tile_y,tw,th))continue;
    const struct j250_a3xx_draw *scene=&pass->scene.draw;
    render_state(s,scene);tile_surface(s,scene,0,tw);
    if(g->second){
        reg(s,REG_A3XX_GRAS_SC_WINDOW_SCISSOR_TL,A3XX_GRAS_SC_WINDOW_SCISSOR_TL_X(pass->window_left)|
            A3XX_GRAS_SC_WINDOW_SCISSOR_TL_Y(pass->window_top));
        reg(s,REG_A3XX_GRAS_SC_WINDOW_SCISSOR_BR,A3XX_GRAS_SC_WINDOW_SCISSOR_BR_X(pass->window_right)|
            A3XX_GRAS_SC_WINDOW_SCISSOR_BR_Y(pass->window_bottom));
    }
    if(d->depth.format){
        enum adreno_rb_depth_format dfmt = (d->depth.format==1u) ? DEPTHX_24_8 : DEPTHX_16;
        reg(s,REG_A3XX_RB_DEPTH_INFO,A3XX_RB_DEPTH_INFO_DEPTH_FORMAT(dfmt)|
            A3XX_RB_DEPTH_INFO_DEPTH_BASE(0x10000u));
        reg(s,REG_A3XX_RB_DEPTH_PITCH,A3XX_RB_DEPTH_PITCH(tw*(d->depth.format==1u?4u:2u)));
    }
    reg(s,REG_A3XX_GRAS_SC_CONTROL,A3XX_GRAS_SC_CONTROL_RENDER_MODE(RB_RENDERING_PASS)|
        A3XX_GRAS_SC_CONTROL_MSAA_SAMPLES(MSAA_ONE));
    reg(s,REG_A3XX_RB_RENDER_CONTROL,A3XX_RB_RENDER_CONTROL_ENABLE_GMEM|
        A3XX_RB_RENDER_CONTROL_BIN_WIDTH(tw));
    packet(s,CP_SET_BIN,3);word(s,0);
    word(s,CP_SET_BIN_1_X1(tile_left(g))|CP_SET_BIN_1_Y1(tile_top(g)));
    word(s,CP_SET_BIN_2_X2(tile_left(g)+w-1u)|CP_SET_BIN_2_Y2(tile_top(g)+h-1u));
    tile_scissor(s,g);program_state(s,scene,pass->textured!=0);
    if(pass->textured)texture_state(s,&pass->scene);
    vertices(s,scene,pass->textured!=0);
    draw_call(s,scene);draw_finish(s);
    }

    /* Resolve uses the opposite full-frame corners and preserves the tile's
     * offset and screen scissor. RB_COPY writes only that rectangle. */
    r->vertex_address=g->auxiliary_vertex_address+48u*4u;r->vertex_count=2;
    r->vs_address=g->resolve_vs_address;r->fs_address=g->resolve_fs_address;
    render_state(s,r);tile_surface(s,r,0,tw);tile_scissor(s,g);
    reg(s,REG_A3XX_GRAS_SU_MODE_CONTROL,0);
    reg(s,REG_A3XX_GRAS_CL_CLIP_CNTL,0);
    reg(s,REG_A3XX_RB_MODE_CONTROL,A3XX_RB_MODE_CONTROL_RENDER_MODE(RB_RESOLVE_PASS)|
        A3XX_RB_MODE_CONTROL_MARB_CACHE_SPLIT_MODE);
    reg(s,REG_A3XX_RB_RENDER_CONTROL,A3XX_RB_RENDER_CONTROL_DISABLE_COLOR_PIPE|
        A3XX_RB_RENDER_CONTROL_ENABLE_GMEM|
        A3XX_RB_RENDER_CONTROL_BIN_WIDTH(tw));
    reg(s,REG_A3XX_GRAS_SC_CONTROL,A3XX_GRAS_SC_CONTROL_RENDER_MODE(RB_RESOLVE_PASS)|
        A3XX_GRAS_SC_CONTROL_MSAA_SAMPLES(MSAA_ONE)|A3XX_GRAS_SC_CONTROL_RASTER_MODE(1));
    reg(s,REG_A3XX_PC_PRIM_VTX_CNTL,A3XX_PC_PRIM_VTX_CNTL_STRIDE_IN_VPC(0)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_FRONT_PTYPE(PC_DRAW_TRIANGLES)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_BACK_PTYPE(PC_DRAW_TRIANGLES)|
        A3XX_PC_PRIM_VTX_CNTL_PROVOKING_VTX_LAST);
    program_state(s,r,0);vertices(s,r,0);
    reg(s,REG_A3XX_RB_COPY_CONTROL,A3XX_RB_COPY_CONTROL_MSAA_RESOLVE(MSAA_ONE)|
        A3XX_RB_COPY_CONTROL_MODE(RB_COPY_RESOLVE)|A3XX_RB_COPY_CONTROL_GMEM_BASE(0));
    reg(s,REG_A3XX_RB_COPY_DEST_BASE,d->target_address>>1);
    reg(s,REG_A3XX_RB_COPY_DEST_PITCH,A3XX_RB_COPY_DEST_PITCH_PITCH(d->pitch));
    reg(s,REG_A3XX_RB_COPY_DEST_INFO,A3XX_RB_COPY_DEST_INFO_TILE(LINEAR)|
        A3XX_RB_COPY_DEST_INFO_FORMAT(RB_R8G8B8A8_UNORM)|
        A3XX_RB_COPY_DEST_INFO_SWAP(d->color_layout==J250_A3XX_RGBA8?WZYX:WXYZ)|
        A3XX_RB_COPY_DEST_INFO_COMPONENT_ENABLE(15)|A3XX_RB_COPY_DEST_INFO_ENDIAN(ENDIAN_NONE));
    draw_primitive(s,DI_PT_RECTLIST,2);draw_finish(s);protected_mode(s,1);
}

int j250_a3xx_measure_gmem_draw(const struct j250_a3xx_gmem_draw *g,size_t *written)
{
    struct stream s={0};
    int result;
    if(!written)return J250_A3XX_RASTER_INVALID;
    *written=0;
    result=validate_gmem(g);if(result)return result;
    build_gmem(&s,g);
    if(s.n>(g->second?(g->second->second?3u:2u):1u)*J250_A3XX_GMEM_WORDS)return J250_A3XX_RASTER_CAPACITY;
    *written=s.n;
    return J250_A3XX_RASTER_OK;
}

int j250_a3xx_build_gmem_draw(const struct j250_a3xx_gmem_draw *g,
                            uint32_t *out,size_t capacity,size_t *written)
{
    struct stream s={out,0,capacity};int result;
    if(written)*written=0;
    if(!out || !written)return J250_A3XX_RASTER_INVALID;
    result=validate_gmem(g);if(result)return result;
    /* Preserve the no-write-on-short-buffer contract for small callers. */
    size_t bound=(g->second?(g->second->second?3u:2u):1u)*J250_A3XX_GMEM_WORDS;
    if(capacity<bound){
        struct stream sizing={0};
        build_gmem(&sizing,g);
        if(sizing.n>capacity)return J250_A3XX_RASTER_CAPACITY;
    }
    build_gmem(&s,g);
    if(s.n>bound||capacity<s.n)return J250_A3XX_RASTER_CAPACITY;
    *written=s.n;
    return J250_A3XX_RASTER_OK;
}
#undef PIPE
