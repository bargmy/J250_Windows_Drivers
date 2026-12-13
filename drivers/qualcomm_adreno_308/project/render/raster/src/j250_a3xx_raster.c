/* SPDX-License-Identifier: MIT
 * Original bounded integration; pipeline sequencing and register fields follow
 * Mesa 24.3.0 freedreno a3xx fd3_emit/program/gmem/draw (Rob Clark, 2013).
 * See PROVENANCE.md. No Linux driver function or proprietary shader is used.
 */
#include "j250_a3xx_raster.h"
#include <stdbool.h>

/* Used only by unused generated field helpers. Dynamic FP is not used here. */
static inline uint32_t fui(float value)
{ union { float f; uint32_t u; } v; v.f=value; return v.u; }
extern uint16_t _mesa_float_to_half(float);
#include "adreno_common.xml.h"
#include "adreno_pm4.xml.h"
#include "a3xx.xml.h"
#include "j250_a3xx_programs.h"

struct stream { uint32_t *words; size_t n; };
static void word(struct stream *s,uint32_t value)
{ if(s->words)s->words[s->n]=value; ++s->n; }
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
static int validate(const struct j250_a3xx_draw *d,const struct j250_a3xx_textured_draw *texture,int gmem)
{
    uint32_t i,j,addresses[7],sizes[7],count=texture?7u:6u;uint64_t pixels,vertices;
    if(!d || d->color_layout>J250_A3XX_BGRX8 || d->blend>2u || (!gmem && d->blend) || d->cull>6u || (d->cull&3u)==3u || d->clip>1u ||
       (d->clip&&(d->left>d->right||d->top>d->bottom||d->right>=d->width||d->bottom>=d->height))||
        d->chip_id!=0x03000620u || !d->region_count ||
       d->region_count>J250_A3XX_RASTER_MAX_REGIONS ||
       !d->width || !d->height || d->width>J250_A3XX_RASTER_MAX_WIDTH || d->height>J250_A3XX_RASTER_MAX_HEIGHT ||
       (d->pitch&127u) || d->pitch<d->width*4u || d->pitch>J250_A3XX_RASTER_MAX_PITCH ||
       (d->target_address&31u) || (d->vertex_address&3u) ||
       (d->vs_address&31u) || (d->fs_address&31u) ||
       (d->vs_private_address&4095u) || (d->fs_private_address&4095u) ||
       !d->vertex_count || d->vertex_count%3u || d->vertex_count>65535u ||
       d->private_bytes<8192u || d->vs_bytes<(texture?sizeof(j250_a3xx_tex_vs_code):sizeof(j250_a3xx_vs_code)) ||
       d->fs_bytes<(texture?sizeof(j250_a3xx_tex_fs_code):sizeof(j250_a3xx_fs_code)))return J250_A3XX_RASTER_INVALID;
    if(texture && (texture->texture_layout>J250_A3XX_BGRX8 || !texture->texture_width || !texture->texture_height ||
       texture->texture_width>4096u || texture->texture_height>4096u ||
       (texture->texture_address&31u) || (texture->texture_pitch&127u) ||
       texture->texture_pitch<texture->texture_width*4u || texture->texture_pitch>16384u ||
       (uint64_t)texture->texture_height*texture->texture_pitch>texture->texture_bytes ||
       texture->min_filter>J250_A3XX_LINEAR || texture->mag_filter>J250_A3XX_LINEAR ||
       texture->address_u>J250_A3XX_MIRROR || texture->address_v>J250_A3XX_MIRROR))
        return J250_A3XX_RASTER_INVALID;
    for(i=0;i<d->region_count;i++) {
        const struct j250_a3xx_raster_region *r=d->regions+i;
        if(!range(r->address,r->bytes) || !r->access || (r->access&~3u))
            return J250_A3XX_RASTER_INVALID;
        for(j=0;j<i;j++)if(overlap(r->address,r->bytes,d->regions[j].address,
                                  d->regions[j].bytes))return J250_A3XX_RASTER_INVALID;
    }
    pixels=(uint64_t)d->height*d->pitch;vertices=(uint64_t)d->vertex_count*(texture?48u:32u);
    if(pixels>d->target_bytes || vertices>d->vertex_bytes)
        return J250_A3XX_RASTER_INVALID;
    addresses[0]=d->target_address;sizes[0]=d->target_bytes;
    addresses[1]=d->vertex_address;sizes[1]=d->vertex_bytes;
    addresses[2]=d->vs_address;sizes[2]=d->vs_bytes;
    addresses[3]=d->fs_address;sizes[3]=d->fs_bytes;
    addresses[4]=d->vs_private_address;sizes[4]=d->private_bytes;
    addresses[5]=d->fs_private_address;sizes[5]=d->private_bytes;
    if(texture){addresses[6]=texture->texture_address;sizes[6]=texture->texture_bytes;}
    for(i=0;i<count;i++) {
        uint32_t access=i==0?(d->blend?3u:2u):(i==4 || i==5?3u:1u);
        if(!allowed(d,addresses[i],sizes[i],access))return J250_A3XX_RASTER_ADDRESS;
        for(j=0;j<i;j++)if(overlap(addresses[i],sizes[i],addresses[j],sizes[j]))
            return J250_A3XX_RASTER_ADDRESS;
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
    for(i=0;i<4;i++)reg(s,REG_A3XX_RB_BLEND_RED+i,i==3?0x3c0000ffu:0);
    for(i=0;i<24;i++)reg(s,REG_A3XX_GRAS_CL_USER_PLANE(0)+i,0);
    reg(s,REG_A3XX_PC_VSTREAM_CONTROL,0);
    packet(s,CP_EVENT_WRITE,1);word(s,CACHE_FLUSH);
    wait_idle(s);
}

static void render_state(struct stream *s,const struct j250_a3xx_draw *d)
{
    uint32_t i;
    reg(s,REG_A3XX_RB_FRAME_BUFFER_DIMENSION,
        A3XX_RB_FRAME_BUFFER_DIMENSION_WIDTH(d->width)|A3XX_RB_FRAME_BUFFER_DIMENSION_HEIGHT(d->height));
    for(i=0;i<4;i++) {
        reg(s,REG_A3XX_RB_MRT_BUF_INFO(i),i?0:
            A3XX_RB_MRT_BUF_INFO_COLOR_FORMAT(RB_R8G8B8A8_UNORM)|
            A3XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE(LINEAR)|
            A3XX_RB_MRT_BUF_INFO_COLOR_SWAP(d->color_layout==J250_A3XX_RGBA8?WZYX:WXYZ)|
            A3XX_RB_MRT_BUF_INFO_COLOR_BUF_PITCH(d->pitch));
        reg(s,REG_A3XX_RB_MRT_BUF_BASE(i),i?0:A3XX_RB_MRT_BUF_BASE_COLOR_BUF_BASE(d->target_address));
        reg(s,REG_A3XX_SP_FS_IMAGE_OUTPUT_REG(i),i?0:
            A3XX_SP_FS_IMAGE_OUTPUT_REG_MRTFORMAT(RB_R8G8B8A8_UNORM));
        reg(s,REG_A3XX_RB_MRT_CONTROL(i),A3XX_RB_MRT_CONTROL_ROP_CODE(ROP_COPY)|
            ((!i&&d->blend)?(A3XX_RB_MRT_CONTROL_READ_DEST_ENABLE|A3XX_RB_MRT_CONTROL_BLEND|
                             A3XX_RB_MRT_CONTROL_BLEND2):0u)|
            A3XX_RB_MRT_CONTROL_COMPONENT_ENABLE(i?0:d->color_layout==J250_A3XX_BGRX8?7:15));
        reg(s,REG_A3XX_RB_MRT_BLEND_CONTROL(i),A3XX_RB_MRT_BLEND_CONTROL_CLAMP_ENABLE|
            A3XX_RB_MRT_BLEND_CONTROL_RGB_SRC_FACTOR(!i&&d->blend==2?FACTOR_SRC_ALPHA:FACTOR_ONE)|
            A3XX_RB_MRT_BLEND_CONTROL_RGB_DEST_FACTOR(!i&&d->blend?FACTOR_ONE_MINUS_SRC_ALPHA:FACTOR_ZERO)|
            A3XX_RB_MRT_BLEND_CONTROL_ALPHA_DEST_FACTOR(!i&&d->blend?FACTOR_ONE_MINUS_SRC_ALPHA:FACTOR_ZERO)|
            A3XX_RB_MRT_BLEND_CONTROL_ALPHA_SRC_FACTOR(FACTOR_ONE));
    }
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_TL,0);
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_BR,
        A3XX_GRAS_SC_SCREEN_SCISSOR_BR_X(d->width-1)|A3XX_GRAS_SC_SCREEN_SCISSOR_BR_Y(d->height-1));
    reg(s,REG_A3XX_GRAS_SC_WINDOW_SCISSOR_TL,d->clip?
        A3XX_GRAS_SC_WINDOW_SCISSOR_TL_X(d->left)|A3XX_GRAS_SC_WINDOW_SCISSOR_TL_Y(d->top):0);
    reg(s,REG_A3XX_GRAS_SC_WINDOW_SCISSOR_BR,
        A3XX_GRAS_SC_WINDOW_SCISSOR_BR_X(d->clip?d->right:d->width-1)|A3XX_GRAS_SC_WINDOW_SCISSOR_BR_Y(d->clip?d->bottom:d->height-1));
    reg(s,REG_A3XX_RB_MODE_CONTROL,A3XX_RB_MODE_CONTROL_RENDER_MODE(RB_RENDERING_PASS)|
        A3XX_RB_MODE_CONTROL_GMEM_BYPASS|A3XX_RB_MODE_CONTROL_MARB_CACHE_SPLIT_MODE);
    reg(s,REG_A3XX_RB_RENDER_CONTROL,A3XX_RB_RENDER_CONTROL_BIN_WIDTH(d->pitch/4));
    reg(s,REG_A3XX_RB_DEPTH_CONTROL,0);reg(s,REG_A3XX_RB_STENCIL_CONTROL,0);
    reg(s,REG_A3XX_RB_STENCILREFMASK,0);reg(s,REG_A3XX_RB_STENCILREFMASK_BF,0);
    reg(s,REG_A3XX_GRAS_SU_MODE_CONTROL,d->cull|(2u<<A3XX_GRAS_SU_MODE_CONTROL_LINEHALFWIDTH__SHIFT));
    reg(s,REG_A3XX_GRAS_SU_POLY_OFFSET_SCALE,0);reg(s,REG_A3XX_GRAS_SU_POLY_OFFSET_OFFSET,0);
    reg(s,REG_A3XX_GRAS_CL_CLIP_CNTL,A3XX_GRAS_CL_CLIP_CNTL_ZERO_GB_SCALE_Z|
        A3XX_GRAS_CL_CLIP_CNTL_IJ_PERSP_CENTER);
    reg(s,REG_A3XX_PC_PRIM_VTX_CNTL,A3XX_PC_PRIM_VTX_CNTL_STRIDE_IN_VPC(2)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_FRONT_PTYPE(PC_DRAW_TRIANGLES)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_BACK_PTYPE(PC_DRAW_TRIANGLES));
    wait_idle(s);
    reg(s,REG_A3XX_GRAS_CL_VPORT_XOFFSET,half_integer(d->width-1));
    reg(s,REG_A3XX_GRAS_CL_VPORT_XSCALE,half_integer(d->width));
    reg(s,REG_A3XX_GRAS_CL_VPORT_YOFFSET,half_integer(d->height-1));
    reg(s,REG_A3XX_GRAS_CL_VPORT_YSCALE,half_integer(d->height)|0x80000000u);
    reg(s,REG_A3XX_GRAS_CL_VPORT_ZOFFSET,0);reg(s,REG_A3XX_GRAS_CL_VPORT_ZSCALE,0x3f800000u);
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
    reg(s,REG_A3XX_HLSQ_CONTROL_3_REG,A3XX_HLSQ_CONTROL_3_REG_IJPERSPCENTERREGID(PIPE(FS_IJ_PERP_PIXEL_REGID))|
        A3XX_HLSQ_CONTROL_3_REG_IJNONPERSPCENTERREGID(252)|
        A3XX_HLSQ_CONTROL_3_REG_IJPERSPCENTROIDREGID(252)|
        A3XX_HLSQ_CONTROL_3_REG_IJNONPERSPCENTROIDREGID(252));
    reg(s,REG_A3XX_HLSQ_VS_CONTROL_REG,A3XX_HLSQ_VS_CONTROL_REG_INSTRLENGTH(PIPE(VS_INSTRUCTION_GROUPS)));
    reg(s,REG_A3XX_HLSQ_FS_CONTROL_REG,A3XX_HLSQ_FS_CONTROL_REG_CONSTSTARTOFFSET(128)|
        A3XX_HLSQ_FS_CONTROL_REG_CONSTLENGTH(PIPE(FS_CONSTANT_VEC4S))|
        A3XX_HLSQ_FS_CONTROL_REG_INSTRLENGTH(PIPE(FS_INSTRUCTION_GROUPS)));
    reg(s,REG_A3XX_SP_SP_CTRL_REG,A3XX_SP_SP_CTRL_REG_SLEEPMODE(1));
    reg(s,REG_A3XX_SP_VS_LENGTH_REG,PIPE(VS_INSTRUCTION_GROUPS));
    reg(s,REG_A3XX_SP_VS_CTRL_REG0,A3XX_SP_VS_CTRL_REG0_THREADMODE(MULTI)|
        A3XX_SP_VS_CTRL_REG0_INSTRBUFFERMODE(BUFFER)|
        A3XX_SP_VS_CTRL_REG0_FULLREGFOOTPRINT(PIPE(VS_FULL_REGISTERS))|
        A3XX_SP_VS_CTRL_REG0_THREADSIZE(TWO_QUADS)|A3XX_SP_VS_CTRL_REG0_SUPERTHREADMODE|
        A3XX_SP_VS_CTRL_REG0_LENGTH(PIPE(VS_INSTRUCTION_GROUPS)));
    reg(s,REG_A3XX_SP_VS_CTRL_REG1,A3XX_SP_VS_CTRL_REG1_INITIALOUTSTANDING(PIPE(VS_TOTAL_INPUT_COMPONENTS)));
    reg(s,REG_A3XX_SP_VS_PARAM_REG,A3XX_SP_VS_PARAM_REG_POSREGID(PIPE(VS_POSITION_REGID))|
        A3XX_SP_VS_PARAM_REG_PSIZEREGID(PIPE(VS_PSIZE_REGID))|A3XX_SP_VS_PARAM_REG_TOTALVSOUTVAR(textured?2:1));
    reg(s,REG_A3XX_SP_VS_OUT_REG(0),textured?
        A3XX_SP_VS_OUT_REG_A_REGID(J250_TEX_VS_UV_OUTPUT)|A3XX_SP_VS_OUT_REG_A_COMPMASK(3)|
        A3XX_SP_VS_OUT_REG_B_REGID(J250_TEX_VS_COLOR_OUTPUT)|A3XX_SP_VS_OUT_REG_B_COMPMASK(15):
        A3XX_SP_VS_OUT_REG_A_REGID(J250_VS_COLOR_OUTPUT)|A3XX_SP_VS_OUT_REG_A_COMPMASK(15));
    reg(s,REG_A3XX_SP_VS_VPC_DST_REG(0),A3XX_SP_VS_VPC_DST_REG_OUTLOC0(8)|
        A3XX_SP_VS_VPC_DST_REG_OUTLOC1(textured?10:8)|A3XX_SP_VS_VPC_DST_REG_OUTLOC2(8)|A3XX_SP_VS_VPC_DST_REG_OUTLOC3(8));
    reg(s,REG_A3XX_SP_VS_OBJ_OFFSET_REG,0);reg(s,REG_A3XX_SP_VS_OBJ_START_REG,d->vs_address);
    reg(s,REG_A3XX_SP_FS_LENGTH_REG,PIPE(FS_INSTRUCTION_GROUPS));
    reg(s,REG_A3XX_SP_FS_CTRL_REG0,A3XX_SP_FS_CTRL_REG0_THREADMODE(MULTI)|
        A3XX_SP_FS_CTRL_REG0_INSTRBUFFERMODE(BUFFER)|
        A3XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT(PIPE(FS_FULL_REGISTERS))|
        A3XX_SP_FS_CTRL_REG0_INOUTREGOVERLAP|A3XX_SP_FS_CTRL_REG0_THREADSIZE(FOUR_QUADS)|
        A3XX_SP_FS_CTRL_REG0_SUPERTHREADMODE|A3XX_SP_FS_CTRL_REG0_LENGTH(PIPE(FS_INSTRUCTION_GROUPS)));
    reg(s,REG_A3XX_SP_FS_CTRL_REG1,A3XX_SP_FS_CTRL_REG1_INITIALOUTSTANDING(PIPE(FS_SYSTEM_INPUT_COMPONENTS))|
        A3XX_SP_FS_CTRL_REG1_CONSTLENGTH(PIPE(FS_CONSTANT_VEC4S))|
        A3XX_SP_FS_CTRL_REG1_HALFPRECVAROFFSET(63));
    reg(s,REG_A3XX_SP_FS_OBJ_OFFSET_REG,A3XX_SP_FS_OBJ_OFFSET_REG_CONSTOBJECTOFFSET(128)|
        A3XX_SP_FS_OBJ_OFFSET_REG_SHADEROBJOFFSET(128-PIPE(FS_INSTRUCTION_GROUPS)));
    reg(s,REG_A3XX_SP_FS_OBJ_START_REG,d->fs_address);
    reg(s,REG_A3XX_SP_FS_OUTPUT_REG,A3XX_SP_FS_OUTPUT_REG_DEPTH_REGID(252));
    for(i=0;i<4;i++)reg(s,REG_A3XX_SP_FS_MRT_REG(i),A3XX_SP_FS_MRT_REG_REGID(i?252:PIPE(FS_COLOR_REGID)));
    reg(s,REG_A3XX_VPC_ATTR,A3XX_VPC_ATTR_TOTALATTR(PIPE(FS_TOTAL_INPUT_COMPONENTS))|A3XX_VPC_ATTR_THRDASSIGN(1)|A3XX_VPC_ATTR_LMSIZE(1));
    reg(s,REG_A3XX_VPC_PACK,A3XX_VPC_PACK_NUMFPNONPOSVAR(PIPE(FS_TOTAL_INPUT_COMPONENTS))|A3XX_VPC_PACK_NUMNONPOSVSVAR(PIPE(FS_TOTAL_INPUT_COMPONENTS)));
    for(i=0;i<4;i++) {
        reg(s,REG_A3XX_VPC_VARYING_INTERP_MODE(i),0);
        reg(s,REG_A3XX_VPC_VARYING_PS_REPL_MODE(i),0);
    }
    reg(s,REG_A3XX_SP_FS_FLAT_SHAD_MODE_REG_0,0);reg(s,REG_A3XX_SP_FS_FLAT_SHAD_MODE_REG_1,0);
    packet(s,CP_LOAD_STATE,2);
    word(s,CP_LOAD_STATE_0_STATE_SRC(SS_INDIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_VERT_SHADER)|
        CP_LOAD_STATE_0_NUM_UNIT(PIPE(VS_INSTRUCTION_GROUPS)));
    word(s,d->vs_address|CP_LOAD_STATE_1_STATE_TYPE(ST_SHADER));
    reg(s,REG_A3XX_VFD_PERFCOUNTER0_SELECT,0);
    packet(s,CP_LOAD_STATE,2);
    word(s,CP_LOAD_STATE_0_STATE_SRC(SS_INDIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_SHADER)|
        CP_LOAD_STATE_0_NUM_UNIT(PIPE(FS_INSTRUCTION_GROUPS)));
    word(s,d->fs_address|CP_LOAD_STATE_1_STATE_TYPE(ST_SHADER));
    reg(s,REG_A3XX_VFD_PERFCOUNTER0_SELECT,0);
    if(textured) {
        /* The exact immutable FS has one zero immediate at vec4 offset0.
         * Constant LOAD_STATE units are two dwords, unlike shader units. */
        packet(s,CP_LOAD_STATE,6);
        word(s,CP_LOAD_STATE_0_STATE_SRC(SS_DIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_SHADER)|CP_LOAD_STATE_0_NUM_UNIT(2));
        word(s,CP_LOAD_STATE_1_STATE_TYPE(ST_CONSTANTS));
        for(i=0;i<4;i++)word(s,0);
    }
    packet(s,CP_EVENT_WRITE,1);word(s,HLSQ_FLUSH);
}

static void vertices(struct stream *s,const struct j250_a3xx_draw *d,int textured)
{
    unsigned i,count=textured?3u:2u;
    for(i=0;i<count;i++) {
        reg(s,REG_A3XX_VFD_FETCH_INSTR_0(i),A3XX_VFD_FETCH_INSTR_0_FETCHSIZE(15)|
            A3XX_VFD_FETCH_INSTR_0_BUFSTRIDE(textured?48:32)|A3XX_VFD_FETCH_INSTR_0_INDEXCODE(i)|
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
    reg(s,REG_A3XX_VFD_CONTROL_1,A3XX_VFD_CONTROL_1_MAXSTORAGE(1)|
        A3XX_VFD_CONTROL_1_REGID4VTX(252)|A3XX_VFD_CONTROL_1_REGID4INST(252));
    reg(s,REG_A3XX_VFD_VS_THREADING_THRESHOLD,A3XX_VFD_VS_THREADING_THRESHOLD_REGID_THRESHOLD(15)|
        A3XX_VFD_VS_THREADING_THRESHOLD_REGID_VTXCNT(252));
    reg(s,REG_A3XX_VFD_INDEX_MIN,0);reg(s,REG_A3XX_VFD_INDEX_MAX,d->vertex_count-1);
    reg(s,REG_A3XX_VFD_INSTANCEID_OFFSET,0);reg(s,REG_A3XX_VFD_INDEX_OFFSET,0);
}

static void texture_state(struct stream *s,const struct j250_a3xx_textured_draw *t)
{
    static const enum a3xx_tex_clamp wrap[]={A3XX_TEX_CLAMP_TO_EDGE,A3XX_TEX_REPEAT,A3XX_TEX_MIRROR_REPEAT};
    unsigned i;
    packet(s,CP_LOAD_STATE,4);
    word(s,CP_LOAD_STATE_0_DST_OFF(16)|CP_LOAD_STATE_0_STATE_SRC(SS_DIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_TEX)|CP_LOAD_STATE_0_NUM_UNIT(1));
    word(s,CP_LOAD_STATE_1_STATE_TYPE(ST_SHADER));
    word(s,A3XX_TEX_SAMP_0_XY_MIN(t->min_filter==J250_A3XX_LINEAR?A3XX_TEX_LINEAR:A3XX_TEX_NEAREST)|
        A3XX_TEX_SAMP_0_XY_MAG(t->mag_filter==J250_A3XX_LINEAR?A3XX_TEX_LINEAR:A3XX_TEX_NEAREST)|
        A3XX_TEX_SAMP_0_WRAP_S(wrap[t->address_u])|A3XX_TEX_SAMP_0_WRAP_T(wrap[t->address_v])|
        A3XX_TEX_SAMP_0_WRAP_R(A3XX_TEX_CLAMP_TO_EDGE));
    /* Exact fixed-point MAX_LOD(0.125):8/64. Avoid CPU floating point. */
    word(s,8u<<A3XX_TEX_SAMP_1_MAX_LOD__SHIFT);
    packet(s,CP_LOAD_STATE,6);
    word(s,CP_LOAD_STATE_0_DST_OFF(16)|CP_LOAD_STATE_0_STATE_SRC(SS_DIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_TEX)|CP_LOAD_STATE_0_NUM_UNIT(1));
    word(s,CP_LOAD_STATE_1_STATE_TYPE(ST_CONSTANTS));
    word(s,A3XX_TEX_CONST_0_TILE_MODE(LINEAR)|A3XX_TEX_CONST_0_TYPE(A3XX_TEX_2D)|
        A3XX_TEX_CONST_0_FMT(TFMT_8_8_8_8_UNORM)|A3XX_TEX_CONST_0_SWIZ_X(t->texture_layout==J250_A3XX_RGBA8?A3XX_TEX_X:A3XX_TEX_Z)|
        A3XX_TEX_CONST_0_SWIZ_Y(A3XX_TEX_Y)|A3XX_TEX_CONST_0_SWIZ_Z(t->texture_layout==J250_A3XX_RGBA8?A3XX_TEX_Z:A3XX_TEX_X)|
        A3XX_TEX_CONST_0_SWIZ_W(t->texture_layout==J250_A3XX_BGRX8?A3XX_TEX_ONE:A3XX_TEX_W));
    word(s,A3XX_TEX_CONST_1_PITCHALIGN(3)|A3XX_TEX_CONST_1_WIDTH(t->texture_width)|A3XX_TEX_CONST_1_HEIGHT(t->texture_height));
    word(s,A3XX_TEX_CONST_2_PITCH(t->texture_pitch));word(s,0);
    packet(s,CP_LOAD_STATE,18);
    word(s,CP_LOAD_STATE_0_DST_OFF(256)|CP_LOAD_STATE_0_STATE_SRC(SS_DIRECT)|CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_MIPADDR)|CP_LOAD_STATE_0_NUM_UNIT(16));
    word(s,CP_LOAD_STATE_1_STATE_TYPE(ST_CONSTANTS));word(s,t->texture_address);
    for(i=1;i<16;i++)word(s,0);
}
static void build(struct stream *s,const struct j250_a3xx_draw *d,const struct j250_a3xx_textured_draw *texture)
{
    restore(s,d,texture!=NULL);render_state(s,d);program_state(s,d,texture!=NULL);
    if(texture)texture_state(s,texture);
    vertices(s,d,texture!=NULL);
    packet(s,CP_DRAW_INDX,3);word(s,0);
    word(s,DI_PT_TRILIST|(DI_SRC_SEL_AUTO_INDEX<<6)|(IGNORE_VISIBILITY<<9)|(1u<<14));
    word(s,d->vertex_count);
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
    s.words=out;s.n=0;build(&s,d,NULL);*written=s.n;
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
    s.words=out;s.n=0;build(&s,&d->draw,d);*written=s.n;
    return J250_A3XX_RASTER_OK;
}
const uint32_t *j250_a3xx_textured_vertex_program(size_t *bytes)
{ if(bytes)*bytes=sizeof(j250_a3xx_tex_vs_code);return j250_a3xx_tex_vs_code; }
const uint32_t *j250_a3xx_textured_fragment_program(size_t *bytes)
{ if(bytes)*bytes=sizeof(j250_a3xx_tex_fs_code);return j250_a3xx_tex_fs_code; }

/* The tile workflow follows Mesa 24.3.0 fd3_gmem.c: restore with ENABLE_GMEM
 * clear, render with ENABLE_GMEM set, then RB_RESOLVE_PASS to system memory.
 * Applications never provide these shaders, vertex uploads or command words. */
static int validate_gmem(const struct j250_a3xx_gmem_draw *g)
{
    const struct j250_a3xx_draw *d;
    uint32_t addresses[12],sizes[12],count=0,i,j;
    int result;
    if(!g || g->textured>1u)return J250_A3XX_RASTER_INVALID;
    d=&g->scene.draw;
    result=validate(d,g->textured?&g->scene:NULL,1);
    if(result)return result;
    if(g->tile_x>=d->width || g->tile_y>=d->height ||
       (g->tile_x&(J250_A3XX_GMEM_TILE_WIDTH-1u)) ||
       (g->tile_y&(J250_A3XX_GMEM_TILE_HEIGHT-1u)) ||
       (g->restore_vs_address&31u) || (g->restore_fs_address&31u) ||
       (g->resolve_vs_address&31u) || (g->resolve_fs_address&31u) ||
       (g->auxiliary_vertex_address&31u))return J250_A3XX_RASTER_INVALID;
    /* Restoring untouched pixels requires READ even for a replace draw. */
    if(!allowed(d,d->target_address,d->target_bytes,3u))
        return J250_A3XX_RASTER_ADDRESS;
#define RANGE(a,n) do {addresses[count]=(a);sizes[count++]=(uint32_t)(n);} while(0)
    RANGE(d->target_address,d->target_bytes);
    RANGE(d->vertex_address,d->vertex_bytes);
    RANGE(d->vs_address,d->vs_bytes);RANGE(d->fs_address,d->fs_bytes);
    RANGE(d->vs_private_address,d->private_bytes);RANGE(d->fs_private_address,d->private_bytes);
    if(g->textured)RANGE(g->scene.texture_address,g->scene.texture_bytes);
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

static uint32_t tile_width(const struct j250_a3xx_gmem_draw *g)
{
    uint32_t remaining=g->scene.draw.width-g->tile_x;
    return remaining<J250_A3XX_GMEM_TILE_WIDTH?remaining:J250_A3XX_GMEM_TILE_WIDTH;
}
static uint32_t tile_height(const struct j250_a3xx_gmem_draw *g)
{
    uint32_t remaining=g->scene.draw.height-g->tile_y;
    return remaining<J250_A3XX_GMEM_TILE_HEIGHT?remaining:J250_A3XX_GMEM_TILE_HEIGHT;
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
    uv[0]=unit_ratio(g->tile_x,g->scene.draw.width);
    uv[1]=unit_ratio(g->tile_x+w,g->scene.draw.width);
    uv[2]=unit_ratio(g->tile_y,g->scene.draw.height);
    uv[3]=unit_ratio(g->tile_y+h,g->scene.draw.height);
    for(i=0;i<2;i++){
        uint32_t right=i,bottom=i;
        uint32_t *v=out+i*12u;
        v[0]=right?0x3f800000u:0xbf800000u;
        v[1]=bottom?0xbf800000u:0x3f800000u;
        v[2]=0;v[3]=0x3f800000u;
        for(j=4;j<8;j++)v[j]=0x3f800000u;
        v[8]=uv[right];v[9]=uv[2u+bottom];v[10]=0;v[11]=0x3f800000u;
    }
    /* RECTLIST uses opposite corners, matching Freedreno's solid VBO. */
    for(i=0;i<2;i++){
        uint32_t *v=out+24u+i*8u;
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
    packet(s,CP_EVENT_WRITE,1);word(s,CACHE_FLUSH);wait_idle(s);
}
static void tile_surface(struct stream *s,const struct j250_a3xx_draw *d,int restore_alpha)
{
    reg(s,REG_A3XX_RB_MRT_BUF_INFO(0),
        A3XX_RB_MRT_BUF_INFO_COLOR_FORMAT(RB_R8G8B8A8_UNORM)|
        A3XX_RB_MRT_BUF_INFO_COLOR_TILE_MODE(TILE_32X32)|
        A3XX_RB_MRT_BUF_INFO_COLOR_SWAP(d->color_layout==J250_A3XX_RGBA8?WZYX:WXYZ)|
        A3XX_RB_MRT_BUF_INFO_COLOR_BUF_PITCH(J250_A3XX_GMEM_TILE_WIDTH*4u));
    reg(s,REG_A3XX_RB_MRT_BUF_BASE(0),0); /* GMEM base, never a user GPU VA */
    if(restore_alpha)reg(s,REG_A3XX_RB_MRT_CONTROL(0),
        A3XX_RB_MRT_CONTROL_ROP_CODE(ROP_COPY)|A3XX_RB_MRT_CONTROL_COMPONENT_ENABLE(15));
    reg(s,REG_A3XX_RB_MODE_CONTROL,A3XX_RB_MODE_CONTROL_RENDER_MODE(RB_RENDERING_PASS)|
        A3XX_RB_MODE_CONTROL_MARB_CACHE_SPLIT_MODE);
}
static void tile_scissor(struct stream *s,const struct j250_a3xx_gmem_draw *g)
{
    reg(s,REG_A3XX_RB_WINDOW_OFFSET,A3XX_RB_WINDOW_OFFSET_X(g->tile_x)|
        A3XX_RB_WINDOW_OFFSET_Y(g->tile_y));
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_TL,
        A3XX_GRAS_SC_SCREEN_SCISSOR_TL_X(g->tile_x)|A3XX_GRAS_SC_SCREEN_SCISSOR_TL_Y(g->tile_y));
    reg(s,REG_A3XX_GRAS_SC_SCREEN_SCISSOR_BR,
        A3XX_GRAS_SC_SCREEN_SCISSOR_BR_X(g->tile_x+tile_width(g)-1u)|
        A3XX_GRAS_SC_SCREEN_SCISSOR_BR_Y(g->tile_y+tile_height(g)-1u));
}
static void build_gmem(struct stream *s,const struct j250_a3xx_gmem_draw *g)
{
    const struct j250_a3xx_draw *d=&g->scene.draw;
    struct j250_a3xx_textured_draw restore_texture={0};
    struct j250_a3xx_draw *r=&restore_texture.draw;
    uint32_t w=tile_width(g),h=tile_height(g);

    *r=*d;r->blend=0;r->cull=0;r->clip=0;
    r->vertex_address=g->auxiliary_vertex_address;r->vertex_count=2;
    r->vs_address=g->restore_vs_address;r->fs_address=g->restore_fs_address;
    restore_texture.texture_address=d->target_address;
    restore_texture.texture_bytes=d->target_bytes;
    restore_texture.texture_width=d->width;restore_texture.texture_height=d->height;
    restore_texture.texture_pitch=d->pitch;restore_texture.texture_layout=d->color_layout;

    restore(s,d,1);render_state(s,r);
    reg(s,REG_A3XX_VSC_BIN_SIZE,A3XX_VSC_BIN_SIZE_WIDTH(J250_A3XX_GMEM_TILE_WIDTH)|
        A3XX_VSC_BIN_SIZE_HEIGHT(J250_A3XX_GMEM_TILE_HEIGHT));
    /* Restore destination through the exact existing texture shader. BGRX
     * samples alpha=1, and all four GMEM lanes are initialized on restore. */
    tile_surface(s,r,1);
    reg(s,REG_A3XX_RB_RENDER_CONTROL,A3XX_RB_RENDER_CONTROL_BIN_WIDTH(J250_A3XX_GMEM_TILE_WIDTH)|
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
        A3XX_GRAS_SC_CONTROL_MSAA_SAMPLES(MSAA_ONE)|A3XX_GRAS_SC_CONTROL_RASTER_MODE(1));
    reg(s,REG_A3XX_PC_PRIM_VTX_CNTL,A3XX_PC_PRIM_VTX_CNTL_STRIDE_IN_VPC(2)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_FRONT_PTYPE(PC_DRAW_TRIANGLES)|
        A3XX_PC_PRIM_VTX_CNTL_POLYMODE_BACK_PTYPE(PC_DRAW_TRIANGLES)|
        A3XX_PC_PRIM_VTX_CNTL_PROVOKING_VTX_LAST);
    draw_primitive(s,DI_PT_RECTLIST,2);draw_finish(s);

    /* Render original geometry with the original full-frame viewport. The
     * tile's global screen scissor and RB offset select only this GMEM tile. */
    render_state(s,d);tile_surface(s,d,0);
    reg(s,REG_A3XX_GRAS_SC_CONTROL,A3XX_GRAS_SC_CONTROL_RENDER_MODE(RB_RENDERING_PASS)|
        A3XX_GRAS_SC_CONTROL_MSAA_SAMPLES(MSAA_ONE));
    reg(s,REG_A3XX_RB_RENDER_CONTROL,A3XX_RB_RENDER_CONTROL_ENABLE_GMEM|
        A3XX_RB_RENDER_CONTROL_BIN_WIDTH(J250_A3XX_GMEM_TILE_WIDTH));
    packet(s,CP_SET_BIN,3);word(s,0);
    word(s,CP_SET_BIN_1_X1(g->tile_x)|CP_SET_BIN_1_Y1(g->tile_y));
    word(s,CP_SET_BIN_2_X2(g->tile_x+w-1u)|CP_SET_BIN_2_Y2(g->tile_y+h-1u));
    tile_scissor(s,g);program_state(s,d,g->textured!=0);
    if(g->textured)texture_state(s,&g->scene);
    vertices(s,d,g->textured!=0);
    draw_primitive(s,DI_PT_TRILIST,d->vertex_count);draw_finish(s);

    /* Resolve uses the opposite full-frame corners and preserves the tile's
     * offset and screen scissor. RB_COPY writes only that rectangle. */
    r->vertex_address=g->auxiliary_vertex_address+24u*4u;r->vertex_count=2;
    r->vs_address=g->resolve_vs_address;r->fs_address=g->resolve_fs_address;
    render_state(s,r);tile_surface(s,r,0);tile_scissor(s,g);
    reg(s,REG_A3XX_GRAS_SU_MODE_CONTROL,0);
    reg(s,REG_A3XX_GRAS_CL_CLIP_CNTL,0);
    reg(s,REG_A3XX_RB_MODE_CONTROL,A3XX_RB_MODE_CONTROL_RENDER_MODE(RB_RESOLVE_PASS)|
        A3XX_RB_MODE_CONTROL_MARB_CACHE_SPLIT_MODE);
    reg(s,REG_A3XX_RB_RENDER_CONTROL,A3XX_RB_RENDER_CONTROL_DISABLE_COLOR_PIPE|
        A3XX_RB_RENDER_CONTROL_ENABLE_GMEM|
        A3XX_RB_RENDER_CONTROL_BIN_WIDTH(J250_A3XX_GMEM_TILE_WIDTH));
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

int j250_a3xx_build_gmem_draw(const struct j250_a3xx_gmem_draw *g,
                            uint32_t *out,size_t capacity,size_t *written)
{
    struct stream s={0};int result;
    if(written)*written=0;
    if(!out || !written)return J250_A3XX_RASTER_INVALID;
    result=validate_gmem(g);if(result)return result;
    build_gmem(&s,g);
    if(s.n>J250_A3XX_GMEM_WORDS || capacity<s.n)return J250_A3XX_RASTER_CAPACITY;
    s.words=out;s.n=0;build_gmem(&s,g);*written=s.n;
    return J250_A3XX_RASTER_OK;
}
#undef PIPE
