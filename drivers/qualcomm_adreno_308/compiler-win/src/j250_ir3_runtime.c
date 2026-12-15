/* SPDX-License-Identifier: MIT
 * Original bounded library wrapper around genuine Mesa24.3 compiler code.
 * Its frontend pass order matches the verified standalone IR3 tool patch.
 */
#include "j250_ir3_runtime.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <j250_mscrt_float.h> /* build-created alias to the genuine CRT header */
static SRWLOCK compile_lock = SRWLOCK_INIT;
#endif
#include "compiler/glsl_types.h"
#include "pipe/p_shader_tokens.h"
#include "nir/tgsi_to_nir.h"
#include "tgsi/tgsi_text.h"
#include "freedreno_dev_info.h"
#include "ir3/ir3.h"
#include "ir3/ir3_compiler.h"
#include "ir3/ir3_nir.h"

static int copy_metadata(const struct ir3_shader_variant *v,
                         struct j250_ir3_binary *out)
{
    const struct ir3_const_state *c=ir3_const_state(v);
    unsigned i;
    if(!c || v->inputs_count>J250_IR3_MAX_IO || v->outputs_count>J250_IR3_MAX_IO ||
       c->immediates_size>J250_IR3_MAX_IMMEDIATE_WORDS ||
       c->immediates_count>c->immediates_size ||
       c->ubo_state.num_enabled>J250_IR3_MAX_PUSH_RANGES || v->num_samp<0 ||
       v->constant_data_size>v->info.size ||
       v->info.constant_data_offset>v->info.size-v->constant_data_size ||
       v->bindless_tex || v->bindless_samp || v->bindless_ubo || v->bindless_ibo ||
       v->has_ssbo || v->num_ibos || v->shared_size || v->fb_read ||
       c->preamble_size || c->global_size || c->image_dims.mask)return -1;
    out->abi_version=J250_IR3_ABI_VERSION;out->structure_bytes=sizeof(*out);
    out->chip_id=J250_IR3_CHIP_ID;
    out->bytes=v->info.size;out->stage=v->type;
    out->instruction_groups=v->instrlen;
    out->full_registers=v->info.max_reg+1;out->half_registers=v->info.max_half_reg+1;
    out->constants=v->constlen;out->samplers=v->num_samp;
    out->varying_components=v->total_in;out->input_components=v->sysval_in;
    out->instruction_dwords=v->info.sizedwords;out->instruction_count=v->info.instrs_count;
    out->branch_depth=v->branchstack;out->loop_count=v->loops;
    out->private_bytes=v->pvtmem_size;out->subgroup_size=v->info.subgroup_size;
    out->hardware_thread_quads=v->type==MESA_SHADER_VERTEX?2u:4u;
#define FLAG(member,bit) do{if(v->member)out->flags|=(bit);}while(0)
    FLAG(writes_pos,J250_IR3_WRITES_POSITION);FLAG(writes_smask,J250_IR3_WRITES_SAMPLE_MASK);
    FLAG(writes_psize,J250_IR3_WRITES_POINT_SIZE);FLAG(writes_viewport,J250_IR3_WRITES_VIEWPORT);
    FLAG(writes_stencilref,J250_IR3_WRITES_STENCIL);FLAG(need_pixlod,J250_IR3_NEEDS_PIXEL_LOD);
    FLAG(need_full_quad,J250_IR3_NEEDS_FULL_QUAD);FLAG(need_driver_params,J250_IR3_NEEDS_DRIVER_PARAMS);
    FLAG(no_earlyz,J250_IR3_NO_EARLY_Z);FLAG(has_kill,J250_IR3_HAS_KILL);
    FLAG(frag_face,J250_IR3_FRAGMENT_FACE);FLAG(color0_mrt,J250_IR3_COLOR0_MRT);
    FLAG(pvtmem_per_wave,J250_IR3_PRIVATE_PER_WAVE);
    FLAG(info.double_threadsize,J250_IR3_DOUBLE_THREADSIZE);
#undef FLAG
    out->inputs_count=v->inputs_count;out->outputs_count=v->outputs_count;
    out->varying_count=v->varying_in;out->fragcoord_component_mask=v->fragcoord_compmask;
    for(i=0;i<v->inputs_count;++i){
        struct j250_ir3_input *d=&out->inputs[i];
        d->slot=v->inputs[i].slot;d->regid=v->inputs[i].regid;
        d->component_mask=v->inputs[i].compmask;d->input_location=v->inputs[i].inloc;
        d->flags=(v->inputs[i].sysval?J250_IR3_IN_SYSVAL:0u)|
            (v->inputs[i].bary?J250_IR3_IN_BARYCENTRIC:0u)|
            (v->inputs[i].rasterflat?J250_IR3_IN_RASTERFLAT:0u)|
            (v->inputs[i].half?J250_IR3_IN_HALF:0u)|(v->inputs[i].flat?J250_IR3_IN_FLAT:0u);
    }
    for(i=0;i<v->outputs_count;++i){
        struct j250_ir3_output *d=&out->outputs[i];
        d->slot=v->outputs[i].slot;d->regid=v->outputs[i].regid;
        d->view=v->outputs[i].view;d->half=v->outputs[i].half;
    }
    out->position_regid=v->type==MESA_SHADER_VERTEX?ir3_find_output_regid(v,VARYING_SLOT_POS):J250_IR3_INVALID_REGID;
    out->point_size_regid=v->type==MESA_SHADER_VERTEX?ir3_find_output_regid(v,VARYING_SLOT_PSIZ):J250_IR3_INVALID_REGID;
    out->depth_regid=v->type==MESA_SHADER_FRAGMENT?ir3_find_output_regid(v,FRAG_RESULT_DEPTH):J250_IR3_INVALID_REGID;
    for(i=0;i<8;++i)out->color_regid[i]=v->type==MESA_SHADER_FRAGMENT?
        ir3_find_output_regid(v,v->color0_mrt?FRAG_RESULT_COLOR:FRAG_RESULT_DATA0+i):J250_IR3_INVALID_REGID;
    for(i=0;i<7;++i)out->barycentric_regid[i]=ir3_find_sysval_regid(v,SYSTEM_VALUE_BARYCENTRIC_PERSP_PIXEL+i);
    out->fragcoord_regid=ir3_find_sysval_regid(v,SYSTEM_VALUE_FRAG_COORD);
    out->front_face_regid=ir3_find_sysval_regid(v,SYSTEM_VALUE_FRONT_FACE);
    out->num_ubos=c->num_ubos;out->num_app_ubos=c->num_app_ubos;
    out->num_driver_params=c->num_driver_params;
    out->constant_data_offset=v->info.constant_data_offset;out->constant_data_bytes=v->constant_data_size;
    out->ubo_const_offset=c->offsets.ubo*16u;out->driver_const_offset=c->offsets.driver_param*16u;
    out->immediate_const_offset=c->offsets.immediate*16u;
    out->primitive_map_const_offset=c->offsets.primitive_map*16u;
    out->primitive_param_const_offset=c->offsets.primitive_param*16u;
    out->immediate_words=c->immediates_size;
    if(c->immediates_size)memcpy(out->immediates,c->immediates,c->immediates_size*sizeof(uint32_t));
    out->push_range_count=c->ubo_state.num_enabled;out->push_bytes=c->ubo_state.size;
    for(i=0;i<out->push_range_count;++i){
        const struct ir3_ubo_range *s=&c->ubo_state.range[i];
        struct j250_ir3_push_range *d=&out->push_ranges[i];
        if(s->ubo.bindless || s->ubo.global || s->ubo.global_base || s->end<s->start)return -1;
        d->ubo_index=s->ubo.block;d->constant_offset=s->offset;
        d->source_start=s->start;d->source_end=s->end;
    }
#define UBO(dst,src) do{out->dst.index=c->src.idx;out->dst.bytes=c->src.size;}while(0)
    UBO(constants_ubo,consts_ubo);UBO(driver_params_ubo,driver_params_ubo);
    UBO(primitive_map_ubo,primitive_map_ubo);UBO(primitive_params_ubo,primitive_param_ubo);
#undef UBO
    out->pipeline_ready=1;
    return 0;
}

void j250_ir3_binary_free(struct j250_ir3_binary *out)
{
    if(out){free(out->words);memset(out,0,sizeof(*out));}
}
static int compile_tgsi(const char *text,size_t bytes,struct j250_ir3_binary *out)
{
    static const struct fd_dev_id id={.gpu_id=306,.chip_id=0x03000620};
    const struct ir3_compiler_options compiler_options={.disable_cache=true};
    const struct ir3_shader_nir_options nir_options={0};
    const struct ir3_shader_options shader_options={0};
    const struct ir3_shader_key key={0};
    const nir_shader_compiler_options *options;
    /* Windows callers hold compile_lock. Other hosts own per-call state. */
#ifdef _WIN32
    static struct ir3_compiler *compiler=NULL;
    static struct tgsi_token *scratch=NULL;
    static int glsl_init=0;
#else
    struct ir3_compiler *compiler=NULL;
    struct tgsi_token *scratch=NULL;
    int glsl_init=0;
#endif
    struct tgsi_token *tokens=NULL;
    struct ir3_shader *shader=NULL;
    struct ir3_shader_variant *variant=NULL;
    nir_shader *nir=NULL;
    char *terminated=NULL;int status=-1;
    if(!out)return -1;memset(out,0,sizeof(*out));
    if(!text || !bytes || bytes>4u*1024u*1024u || memchr(text,0,bytes))return -1;
    if(!scratch)scratch=malloc(262144u*sizeof(*scratch));
    tokens=scratch;
    terminated=malloc(bytes+1u);
    if(!terminated || !tokens)goto done;
    memset(tokens,0,262144u*sizeof(*tokens));
    memcpy(terminated,text,bytes);terminated[bytes]=0;
    if(!tgsi_text_translate(terminated,tokens,262144u))goto done;
    if(!compiler)compiler=ir3_compiler_create(NULL,&id,fd_dev_info_raw(&id),&compiler_options);
    if(!compiler)goto done;
    if(!glsl_init){glsl_type_singleton_init_or_ref();glsl_init=1;}
    options=ir3_get_compiler_options(compiler);
    nir=tgsi_to_nir_noscreen(tokens,options);
    if(!nir || (nir->info.stage!=MESA_SHADER_VERTEX && nir->info.stage!=MESA_SHADER_FRAGMENT))goto done;
    NIR_PASS_V(nir,nir_lower_vars_to_ssa);
    NIR_PASS_V(nir,nir_lower_reg_intrinsics_to_ssa);
    NIR_PASS_V(nir,nir_lower_global_vars_to_local);
    NIR_PASS_V(nir,nir_split_var_copies);
    NIR_PASS_V(nir,nir_lower_var_copies);
    NIR_PASS_V(nir,nir_lower_system_values);
    NIR_PASS_V(nir,nir_lower_compute_system_values,NULL);
    if(options->lower_uniforms_to_ubo)NIR_PASS_V(nir,nir_lower_uniforms_to_ubo,false,false);
    if(options->lower_int64_options)NIR_PASS_V(nir,nir_lower_int64);
    NIR_PASS_V(nir,nir_lower_samplers);
    ir3_nir_lower_io_to_temporaries(nir);
    ir3_finalize_nir(compiler,&nir_options,nir);
    shader=ir3_shader_from_nir(compiler,nir,&shader_options,NULL);
    if(!shader)goto done;
    nir=NULL; /* shader owns NIR after successful construction */
    variant=ir3_shader_create_variant(shader,&key,false);
    if(!variant || !variant->bin || !variant->info.size || variant->info.size>1024u*1024u)goto done;
    if(copy_metadata(variant,out))goto done;
    out->words=malloc(variant->info.size);
    if(!out->words)goto done;
    memcpy(out->words,variant->bin,variant->info.size);
    status=0;
done:
    if(variant)ralloc_free(variant);
    if(shader)ir3_shader_destroy(shader);
    if(nir)ralloc_free(nir);
    free(terminated);
    if(tokens!=scratch)free(tokens);
#ifndef _WIN32
    if(compiler)ir3_compiler_destroy(compiler);
    if(glsl_init)glsl_type_singleton_decref();
    free(scratch);
#endif
    if(status)j250_ir3_binary_free(out);
    return status;
}

int j250_ir3_compile_tgsi(const char *text,size_t bytes,struct j250_ir3_binary *out)
{
    int result;
#ifdef _WIN32
    unsigned saved_fp;
    AcquireSRWLockExclusive(&compile_lock);
    saved_fp=_controlfp(0,0);
    _controlfp(_RC_NEAR|_DN_SAVE,_MCW_RC|_MCW_DN);
#endif
    result=compile_tgsi(text,bytes,out);
#ifdef _WIN32
    _controlfp(saved_fp,_MCW_RC|_MCW_DN);
    ReleaseSRWLockExclusive(&compile_lock);
#endif
    return result;
}

int j250_ir3_compile_d3d9(const void *bytes,size_t size,
    struct j250_ir3_binary *out,struct j250_d3d9_error *error)
{
    struct j250_d3d9_program program={0};
    char *tgsi=NULL;size_t required=0;int result=-1;enum j250_d3d9_status sizing;
    if(error)memset(error,0,sizeof(*error));
    if(!out)return -1;
    memset(out,0,sizeof(*out));
    if(!bytes || !size || size>J250_D3D9_MAX_WORDS*4u)return -1;
    program.capacity=J250_D3D9_MAX_INSTRUCTIONS;
    program.instructions=calloc(program.capacity,sizeof(*program.instructions));
    if(!program.instructions)goto done_d3d;
    if(j250_d3d9_decode(bytes,size,&program,error)!=J250_D3D9_OK)goto done_d3d;
    sizing=j250_d3d9_emit_tgsi(&program,NULL,0,&required,error);
    if((sizing!=J250_D3D9_OK && sizing!=J250_D3D9_OUTPUT_TOO_SMALL) ||
       !required || required>4u*1024u*1024u)goto done_d3d;
    if(error)memset(error,0,sizeof(*error));
    tgsi=malloc(required);if(!tgsi)goto done_d3d;
    if(j250_d3d9_emit_tgsi(&program,tgsi,required,&required,error)!=J250_D3D9_OK)goto done_d3d;
    result=j250_ir3_compile_tgsi(tgsi,required-1u,out);
done_d3d:
    free(tgsi);free(program.instructions);
    return result;
}
