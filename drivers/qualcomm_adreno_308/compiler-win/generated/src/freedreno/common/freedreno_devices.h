/* Copyright © 2021 Google, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "freedreno_dev_info.h"
#include "util/u_debug.h"
#include "util/log.h"

#include <stdlib.h>

/* Map python to C: */
#define True true
#define False false

static const struct fd_dev_info __info0 = {.chip=2,.gmem_align_w=32,.gmem_align_h=32,.tile_align_w=32,.tile_align_h=32,.tile_max_w=512,.tile_max_h=-1,.num_vsc_pipes=8,.cs_shared_mem_size=0,.num_sp_cores=0,.wave_granularity=2,.fibers_per_sp=0,.threadsize_base=8,.max_waves=16,.highest_bank_bit=0,.ubwc_swizzle=7,.macrotile_mode=0,};
static const struct fd_dev_info __info1 = {.chip=3,.gmem_align_w=32,.gmem_align_h=32,.tile_align_w=32,.tile_align_h=32,.tile_max_w=992,.tile_max_h=480,.num_vsc_pipes=8,.cs_shared_mem_size=32768,.num_sp_cores=0,.wave_granularity=2,.fibers_per_sp=0,.threadsize_base=8,.max_waves=16,.highest_bank_bit=0,.ubwc_swizzle=7,.macrotile_mode=0,};
static const struct fd_dev_info __info2 = {.chip=4,.gmem_align_w=32,.gmem_align_h=32,.tile_align_w=32,.tile_align_h=32,.tile_max_w=1024,.tile_max_h=480,.num_vsc_pipes=8,.cs_shared_mem_size=32768,.num_sp_cores=0,.wave_granularity=2,.fibers_per_sp=0,.threadsize_base=32,.max_waves=16,.highest_bank_bit=0,.ubwc_swizzle=7,.macrotile_mode=0,};
static const struct fd_dev_info __info3 = {.chip=5,.gmem_align_w=64,.gmem_align_h=32,.tile_align_w=64,.tile_align_h=32,.tile_max_w=1024,.tile_max_h=4064,.num_vsc_pipes=16,.cs_shared_mem_size=32768,.num_sp_cores=1,.wave_granularity=2,.fibers_per_sp=1024,.threadsize_base=32,.max_waves=16,.highest_bank_bit=14,.ubwc_swizzle=7,.macrotile_mode=0,};
static const struct fd_dev_info __info4 = {.chip=5,.gmem_align_w=64,.gmem_align_h=32,.tile_align_w=64,.tile_align_h=32,.tile_max_w=1024,.tile_max_h=4064,.num_vsc_pipes=16,.cs_shared_mem_size=32768,.num_sp_cores=2,.wave_granularity=2,.fibers_per_sp=1024,.threadsize_base=32,.max_waves=16,.highest_bank_bit=14,.ubwc_swizzle=7,.macrotile_mode=0,};
static const struct fd_dev_info __info5 = {.chip=5,.gmem_align_w=64,.gmem_align_h=32,.tile_align_w=64,.tile_align_h=32,.tile_max_w=1024,.tile_max_h=4064,.num_vsc_pipes=16,.cs_shared_mem_size=32768,.num_sp_cores=4,.wave_granularity=2,.fibers_per_sp=1024,.threadsize_base=32,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=7,.macrotile_mode=0,};
static const struct fd_dev_info __info6 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=32,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=16,.cs_shared_mem_size=16384,.num_sp_cores=1,.wave_granularity=1,.fibers_per_sp=2048,.threadsize_base=64,.max_waves=16,.highest_bank_bit=13,.ubwc_swizzle=7,.macrotile_mode=0,.num_ccu=1,.a6xx={.magic={.PC_POWER_CNTL=0,.TPL1_DBG_ECO_CNTL=0,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=0,.UCHE_CLIENT_PF=4,.PC_MODE_CNTL=15,.SP_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=1,.VPC_DBG_ECO_CNTL=0,.UCHE_UNKNOWN_0E12=268435456,},.has_cp_reg_write=True,.has_8bpp_ubwc=True,.has_gmem_fast_clear=False,.has_hw_multiview=False,.has_fs_tex_prefetch=False,.has_sampler_minmax=False,.supports_double_threadsize=False,.sysmem_per_ccu_depth_cache_size=8192,.sysmem_per_ccu_color_cache_size=8192,.gmem_ccu_color_cache_fraction=1,.prim_alloc_threshold=7,.vs_max_inputs_count=16,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=48,.instr_cache_size=64,.indirect_draw_wfm_quirk=True,.depth_bounds_require_depth_test_quirk=True,},.a7xx={},};
static const struct fd_dev_info __info7 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=32,.tile_align_h=32,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=1,.wave_granularity=2,.fibers_per_sp=2048,.threadsize_base=64,.max_waves=16,.highest_bank_bit=14,.ubwc_swizzle=6,.macrotile_mode=0,.num_ccu=1,.a6xx={.magic={.PC_POWER_CNTL=0,.TPL1_DBG_ECO_CNTL=1081344,.GRAS_DBG_ECO_CNTL=2176,.SP_CHICKEN_BITS=1072,.UCHE_CLIENT_PF=4,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=524288,.RB_UNKNOWN_8E01=1,.VPC_DBG_ECO_CNTL=0,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=True,.has_8bpp_ubwc=True,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=96,.instr_cache_size=64,.indirect_draw_wfm_quirk=True,.depth_bounds_require_depth_test_quirk=True,},.a7xx={},};
static const struct fd_dev_info __info8 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=32,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=1,.wave_granularity=2,.fibers_per_sp=2048,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=1,.a6xx={.magic={.PC_POWER_CNTL=0,.TPL1_DBG_ECO_CNTL=16809984,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=1024,.UCHE_CLIENT_PF=4,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=16777216,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=True,.has_8bpp_ubwc=True,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=96,.instr_cache_size=64,.indirect_draw_wfm_quirk=True,.depth_bounds_require_depth_test_quirk=True,},.a7xx={},};
static const struct fd_dev_info __info9 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=2,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=2,.a6xx={.magic={.PC_POWER_CNTL=0,.TPL1_DBG_ECO_CNTL=16809984,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=5120,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=50331648,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=True,.has_8bpp_ubwc=False,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=64,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_dp2acc=True,.has_lrz_dir_tracking=True,.enable_lrz_fast_clear=True,.lrz_track_quirk=False,.has_lrz_feedback=True,.has_per_view_viewport=True,.has_scalar_alu=True,.has_early_preamble=True,},.a7xx={},};
static const struct fd_dev_info __info10 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=32,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=2,.wave_granularity=2,.fibers_per_sp=2048,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=0,.num_ccu=2,.a6xx={.magic={.PC_POWER_CNTL=1,.TPL1_DBG_ECO_CNTL=1081344,.GRAS_DBG_ECO_CNTL=2176,.SP_CHICKEN_BITS=5168,.UCHE_CLIENT_PF=4,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=84934656,.HLSQ_DBG_ECO_CNTL=524288,.RB_UNKNOWN_8E01=1,.VPC_DBG_ECO_CNTL=0,.UCHE_UNKNOWN_0E12=268435457,},.has_cp_reg_write=True,.has_8bpp_ubwc=True,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=96,.instr_cache_size=64,.indirect_draw_wfm_quirk=True,.depth_bounds_require_depth_test_quirk=True,},.a7xx={},};
static const struct fd_dev_info __info11 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=32,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=2,.wave_granularity=2,.fibers_per_sp=8192,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=0,.num_ccu=2,.a6xx={.magic={.PC_POWER_CNTL=1,.TPL1_DBG_ECO_CNTL=32768,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=1056,.UCHE_CLIENT_PF=4,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=1,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=True,.has_8bpp_ubwc=False,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=96,.instr_cache_size=64,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.indirect_draw_wfm_quirk=True,.depth_bounds_require_depth_test_quirk=True,.has_dp2acc=False,},.a7xx={},};
static const struct fd_dev_info __info12 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=64,.tile_align_h=32,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=4,.wave_granularity=2,.fibers_per_sp=8192,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=0,.num_ccu=4,.a6xx={.magic={.PC_POWER_CNTL=3,.TPL1_DBG_ECO_CNTL=1081344,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=5168,.UCHE_CLIENT_PF=4,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=1,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=True,.has_8bpp_ubwc=False,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=96,.instr_cache_size=64,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.indirect_draw_wfm_quirk=True,.depth_bounds_require_depth_test_quirk=True,.has_dp2acc=False,},.a7xx={},};
static const struct fd_dev_info __info13 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=3,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=16,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=3,.a6xx={.magic={.PC_POWER_CNTL=2,.TPL1_DBG_ECO_CNTL=16809984,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=5120,.UCHE_CLIENT_PF=4,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=16777216,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=True,.has_8bpp_ubwc=False,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=64,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_dp2acc=True,.has_lrz_dir_tracking=True,.enable_lrz_fast_clear=True,.lrz_track_quirk=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.has_scalar_alu=True,.has_early_preamble=True,},.a7xx={},};
static const struct fd_dev_info __info14 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=32,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=2,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=14,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=2,.a6xx={.magic={.PC_POWER_CNTL=1,.TPL1_DBG_ECO_CNTL=83918848,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=5120,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=6,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=False,.has_8bpp_ubwc=False,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=64,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.has_scalar_alu=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,},.a7xx={},};
static const struct fd_dev_info __info15 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=3,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=16,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=3,.a6xx={.magic={.PC_POWER_CNTL=2,.TPL1_DBG_ECO_CNTL=83918848,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=5120,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=16777216,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=False,.has_8bpp_ubwc=False,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=64,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.has_scalar_alu=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,},.a7xx={},};
static const struct fd_dev_info __info16 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=16,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=3,.wave_granularity=2,.fibers_per_sp=8192,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=3,.a6xx={.magic={.PC_POWER_CNTL=2,.TPL1_DBG_ECO_CNTL=83918848,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=5120,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=6,.RB_DBG_ECO_CNTL=68157440,.RB_DBG_ECO_CNTL_blit=68157440,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1,},.has_cp_reg_write=False,.has_8bpp_ubwc=False,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=64,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.has_scalar_alu=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,},.a7xx={},};
static const struct fd_dev_info __info17 = {.chip=6,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=64,.tile_align_h=32,.tile_max_w=1024,.tile_max_h=1008,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=8,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=16,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=8,.a6xx={.magic={.PC_POWER_CNTL=7,.TPL1_DBG_ECO_CNTL=79691776,.GRAS_DBG_ECO_CNTL=0,.SP_CHICKEN_BITS=5120,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=18874368,.RB_DBG_ECO_CNTL=1048576,.RB_DBG_ECO_CNTL_blit=1048576,.HLSQ_DBG_ECO_CNTL=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33555456,.UCHE_UNKNOWN_0E12=1,},.magic_raw={{43762, 12582912}},.has_cp_reg_write=False,.has_8bpp_ubwc=False,.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=65536,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=2,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=5,.line_width_min=1.0,.line_width_max=1.0,.reg_size_vec4=64,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.has_scalar_alu=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.broken_ds_ubwc_quirk=True,},.a7xx={},};
static const struct fd_dev_info __info18 = {.chip=7,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=64,.tile_align_h=32,.tile_max_w=1728,.tile_max_h=1728,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=4,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=16,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=4,.a6xx={.magic={.TPL1_DBG_ECO_CNTL=16777216,.GRAS_DBG_ECO_CNTL=2048,.SP_CHICKEN_BITS=5184,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=63,.SP_DBG_ECO_CNTL=268435456,.RB_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL_blit=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=52428800,.RB_UNKNOWN_8E06=34078720,},.magic_raw={{3607, 8650756}, {46594, 263972}, {44552, 9216}, {44553, 0}, {44554, 0}, {3600, 0}, {3601, 64}, {44652, 32768}, {40448, 537395200}, {40484, 570195712}, {42496, 0}, {44550, 0}, {44650, 0}, {44651, 128}, {44659, 0}, {43778, 0}, {43777, 0}, {43810, 0}, {45840, 0}, {33056, 156305472}, {33057, 2658}, {3298, 0}, {3299, 0}, {3300, 0}, {3301, 0}, {3302, 0}, {3303, 0}, {32935, 0}, {36473, 0}, {34969, 0}, {35061, 0}, {35060, 0}, {43437, 0}, {33012, 0}},.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=262144,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=3,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=8,.reg_size_vec4=96,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.line_width_min=1.0,.line_width_max=127.5,.has_scalar_alu=True,.has_coherent_ubwc_flag_caches=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.has_early_preamble=True,},.a7xx={.supports_ibo_ubwc=True,.fs_must_have_non_zero_constlen_quirk=True,.enable_tp_ubwc_flag_hint=True,.cmdbuf_start_a725_quirk=True,},};
static const struct fd_dev_info __info19 = {.chip=7,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=64,.tile_align_h=32,.tile_max_w=1728,.tile_max_h=1728,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=4,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=16,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=4,.a6xx={.magic={.TPL1_DBG_ECO_CNTL=16777216,.GRAS_DBG_ECO_CNTL=2048,.SP_CHICKEN_BITS=5184,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=63,.SP_DBG_ECO_CNTL=268435456,.RB_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL_blit=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=52428800,.RB_UNKNOWN_8E06=34078720,},.magic_raw={{3607, 8650756}, {46594, 263972}, {44552, 9216}, {44553, 0}, {44554, 0}, {3600, 0}, {3601, 64}, {44652, 32768}, {40448, 537395200}, {40484, 570195712}, {42496, 0}, {44550, 0}, {44650, 0}, {44651, 128}, {44659, 0}, {43778, 0}, {43777, 0}, {43810, 0}, {45840, 0}, {33056, 156305472}, {33057, 2658}, {3298, 0}, {3299, 0}, {3300, 0}, {3301, 0}, {3302, 0}, {3303, 0}, {32935, 0}, {36473, 0}, {34969, 0}, {35061, 0}, {35060, 0}, {43437, 0}, {33012, 0}},.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=262144,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=3,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=8,.reg_size_vec4=96,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.line_width_min=1.0,.line_width_max=127.5,.has_scalar_alu=True,.has_coherent_ubwc_flag_caches=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.has_early_preamble=True,},.a7xx={.supports_ibo_ubwc=True,.fs_must_have_non_zero_constlen_quirk=True,.enable_tp_ubwc_flag_hint=True,},};
static const struct fd_dev_info __info20 = {.chip=7,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=32,.tile_max_w=1728,.tile_max_h=1728,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=3,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=3,.a6xx={.magic={.TPL1_DBG_ECO_CNTL=286261248,.GRAS_DBG_ECO_CNTL=18432,.SP_CHICKEN_BITS=268440576,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=31,.SP_DBG_ECO_CNTL=268435456,.RB_DBG_ECO_CNTL=1,.RB_DBG_ECO_CNTL_blit=1,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=0,.RB_UNKNOWN_8E06=34078720,},.magic_raw={{3607, 0}, {46594, 263972}, {44552, 1024}, {44553, 4392960}, {44554, 0}, {3600, 0}, {3601, 0}, {44652, 0}, {40448, 1048576}, {40484, 22566400}, {42496, 32768}, {44550, 0}, {44650, 0}, {44651, 128}, {44659, 0}, {43778, 0}, {43777, 0}, {43810, 0}, {45840, 0}, {33056, 156305472}, {33057, 2658}, {32777, 0}, {32778, 0}, {32779, 0}, {32780, 0}, {3298, 0}, {3299, 0}, {3300, 0}, {3301, 0}, {3302, 0}, {3303, 0}, {32935, 0}, {36473, 0}, {34969, 0}, {35061, 0}, {35892, 0}, {35060, 0}, {43437, 0}, {32776, 0}, {33012, 0}},.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=262144,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=3,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=8,.reg_size_vec4=96,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.line_width_min=1.0,.line_width_max=127.5,.has_scalar_alu=True,.has_coherent_ubwc_flag_caches=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.has_early_preamble=True,},.a7xx={.stsc_duplication_quirk=True,.has_event_write_sample_count=True,.ubwc_unorm_snorm_int_compatible=True,.supports_ibo_ubwc=True,.fs_must_have_non_zero_constlen_quirk=True,.enable_tp_ubwc_flag_hint=True,.has_64b_ssbo_atomics=True,},};
static const struct fd_dev_info __info21 = {.chip=7,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=32,.tile_max_w=1728,.tile_max_h=1728,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=6,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=16,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=6,.a6xx={.magic={.TPL1_DBG_ECO_CNTL=286261248,.GRAS_DBG_ECO_CNTL=18432,.SP_CHICKEN_BITS=268440576,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=63,.SP_DBG_ECO_CNTL=268435456,.RB_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL_blit=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=0,.RB_UNKNOWN_8E06=34078720,},.magic_raw={{3607, 262148}, {46594, 263972}, {44552, 1024}, {44553, 4392960}, {44554, 0}, {3600, 0}, {3601, 0}, {44652, 0}, {40448, 1048576}, {40484, 559437312}, {42496, 32768}, {44550, 0}, {44650, 0}, {44651, 128}, {44659, 0}, {43778, 0}, {43777, 0}, {43810, 0}, {45840, 0}, {33056, 156305472}, {33057, 2658}, {32777, 0}, {32778, 0}, {32779, 0}, {32780, 0}, {3298, 0}, {3299, 0}, {3300, 0}, {3301, 0}, {3302, 0}, {3303, 0}, {32935, 0}, {36473, 0}, {34969, 0}, {35061, 0}, {35892, 0}, {35060, 0}, {43437, 0}, {32776, 0}, {33012, 0}, {33013, 0}},.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=262144,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=3,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=8,.reg_size_vec4=96,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.line_width_min=1.0,.line_width_max=127.5,.has_scalar_alu=True,.has_coherent_ubwc_flag_caches=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.has_early_preamble=True,},.a7xx={.stsc_duplication_quirk=True,.has_event_write_sample_count=True,.ubwc_unorm_snorm_int_compatible=True,.supports_ibo_ubwc=True,.fs_must_have_non_zero_constlen_quirk=True,.enable_tp_ubwc_flag_hint=False,.has_64b_ssbo_atomics=True,},};
static const struct fd_dev_info __info22 = {.chip=7,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=32,.tile_max_w=1728,.tile_max_h=1728,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=6,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=16,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=6,.a6xx={.magic={.TPL1_DBG_ECO_CNTL=286261248,.GRAS_DBG_ECO_CNTL=18432,.SP_CHICKEN_BITS=268440576,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=63,.SP_DBG_ECO_CNTL=268435456,.RB_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL_blit=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=0,.RB_UNKNOWN_8E06=34078720,},.magic_raw={{3607, 262148}, {46594, 263972}, {44552, 1024}, {44553, 4392960}, {44554, 0}, {3600, 0}, {3601, 0}, {44652, 0}, {40448, 1048576}, {40484, 559437312}, {42496, 32768}, {44550, 0}, {44650, 0}, {44651, 128}, {44659, 0}, {43778, 0}, {43777, 0}, {43810, 0}, {45840, 0}, {33056, 156305472}, {33057, 2658}, {32777, 0}, {32778, 0}, {32779, 0}, {32780, 0}, {3298, 0}, {3299, 0}, {3300, 0}, {3301, 0}, {3302, 0}, {3303, 0}, {32935, 0}, {36473, 0}, {34969, 0}, {35061, 0}, {35892, 0}, {35060, 0}, {43437, 0}, {32776, 0}, {33012, 0}, {33013, 0}},.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=262144,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=3,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=8,.reg_size_vec4=96,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.line_width_min=1.0,.line_width_max=127.5,.has_scalar_alu=True,.has_coherent_ubwc_flag_caches=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.has_early_preamble=True,},.a7xx={.stsc_duplication_quirk=True,.has_event_write_sample_count=True,.ubwc_unorm_snorm_int_compatible=True,.supports_ibo_ubwc=True,.fs_must_have_non_zero_constlen_quirk=True,.enable_tp_ubwc_flag_hint=False,.has_64b_ssbo_atomics=True,.compute_constlen_quirk=True,},};
static const struct fd_dev_info __info23 = {.chip=7,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=32,.tile_max_w=1728,.tile_max_h=1728,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=6,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=6,.a6xx={.magic={.TPL1_DBG_ECO_CNTL=286261248,.GRAS_DBG_ECO_CNTL=18432,.SP_CHICKEN_BITS=268440576,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=63,.SP_DBG_ECO_CNTL=268435456,.RB_DBG_ECO_CNTL=0,.RB_DBG_ECO_CNTL_blit=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=0,.RB_UNKNOWN_8E06=34078720,},.magic_raw={{3607, 262148}, {46594, 1792}, {44552, 1024}, {44553, 4392992}, {44554, 0}, {3600, 0}, {3601, 128}, {44652, 0}, {40448, 1048576}, {40484, 559437312}, {42496, 32768}, {44550, 0}, {44650, 0}, {44651, 128}, {44659, 0}, {43778, 0}, {43777, 0}, {43810, 0}, {45840, 0}, {33056, 156305472}, {33057, 2658}, {32777, 0}, {32778, 0}, {32779, 0}, {32780, 0}, {3298, 0}, {3299, 0}, {3300, 0}, {3301, 0}, {3302, 0}, {3303, 0}, {32935, 0}, {36473, 0}, {34969, 0}, {35061, 0}, {35060, 0}, {43437, 0}, {33012, 0}, {33013, 0}},.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=262144,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=3,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=8,.reg_size_vec4=96,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.line_width_min=1.0,.line_width_max=127.5,.has_scalar_alu=True,.has_coherent_ubwc_flag_caches=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.has_early_preamble=True,},.a7xx={.stsc_duplication_quirk=True,.has_event_write_sample_count=True,.ubwc_unorm_snorm_int_compatible=True,.supports_ibo_ubwc=True,.fs_must_have_non_zero_constlen_quirk=True,.enable_tp_ubwc_flag_hint=False,.has_64b_ssbo_atomics=True,.cmdbuf_start_a725_quirk=True,},};
static const struct fd_dev_info __info24 = {.chip=7,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=32,.tile_max_w=1728,.tile_max_h=1728,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=6,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=15,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=6,.a6xx={.magic={.TPL1_DBG_ECO_CNTL=286261248,.GRAS_DBG_ECO_CNTL=18432,.SP_CHICKEN_BITS=268440576,.UCHE_CLIENT_PF=132,.PC_MODE_CNTL=63,.SP_DBG_ECO_CNTL=268435456,.RB_DBG_ECO_CNTL=1,.RB_DBG_ECO_CNTL_blit=0,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=0,.RB_UNKNOWN_8E06=34078720,},.magic_raw={{3607, 262148}, {46594, 263972}, {44552, 1024}, {44553, 4392960}, {44554, 0}, {3600, 0}, {3601, 0}, {44652, 0}, {40448, 1048576}, {40484, 559437312}, {42496, 32768}, {44550, 0}, {44650, 0}, {44651, 128}, {44659, 0}, {43778, 0}, {43777, 0}, {43810, 0}, {45840, 0}, {33056, 156305472}, {33057, 2658}, {32777, 0}, {32778, 0}, {32779, 0}, {32780, 0}, {3298, 0}, {3299, 0}, {3300, 0}, {3301, 0}, {3302, 0}, {3303, 0}, {32935, 0}, {36473, 0}, {34969, 0}, {35061, 0}, {35892, 0}, {35060, 0}, {43437, 0}, {32776, 0}, {33012, 0}, {33013, 0}},.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=262144,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=3,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=8,.reg_size_vec4=96,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.line_width_min=1.0,.line_width_max=127.5,.has_scalar_alu=True,.has_coherent_ubwc_flag_caches=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.has_early_preamble=True,},.a7xx={.stsc_duplication_quirk=True,.has_event_write_sample_count=True,.ubwc_unorm_snorm_int_compatible=True,.supports_ibo_ubwc=True,.fs_must_have_non_zero_constlen_quirk=True,.enable_tp_ubwc_flag_hint=True,.has_64b_ssbo_atomics=True,},};
static const struct fd_dev_info __info25 = {.chip=7,.gmem_align_w=16,.gmem_align_h=4,.tile_align_w=96,.tile_align_h=32,.tile_max_w=1728,.tile_max_h=1728,.num_vsc_pipes=32,.cs_shared_mem_size=32768,.num_sp_cores=6,.wave_granularity=2,.fibers_per_sp=4096,.threadsize_base=64,.max_waves=16,.highest_bank_bit=16,.ubwc_swizzle=6,.macrotile_mode=1,.num_ccu=6,.a6xx={.magic={.TPL1_DBG_ECO_CNTL=286261248,.GRAS_DBG_ECO_CNTL=18432,.SP_CHICKEN_BITS=268436480,.PC_MODE_CNTL=16159,.SP_DBG_ECO_CNTL=268435456,.RB_DBG_ECO_CNTL=1,.RB_DBG_ECO_CNTL_blit=1,.RB_UNKNOWN_8E01=0,.VPC_DBG_ECO_CNTL=33554432,.UCHE_UNKNOWN_0E12=1073741824,.RB_UNKNOWN_8E06=34086912,},.magic_raw={{3607, 0}, {3600, 0}, {3601, 128}, {44552, 0}, {44553, 4397056}, {44554, 8388608}, {44652, 0}, {40448, 1048576}, {40484, 22566400}, {42496, 32768}, {44550, 0}, {44650, 0}, {44651, 128}, {44659, 0}, {43778, 0}, {43777, 0}, {43810, 0}, {45840, 0}, {33056, 156305472}, {33057, 2658}, {32777, 0}, {32778, 0}, {32779, 0}, {32780, 0}, {3298, 0}, {3299, 0}, {3300, 0}, {3301, 0}, {3302, 0}, {3303, 0}, {32935, 0}, {34969, 0}, {35061, 0}, {35892, 0}, {35060, 0}, {43437, 0}, {32776, 0}, {33012, 0}, {37642, 0}, {38410, 1}, {43522, 0}, {43523, 0}},.has_gmem_fast_clear=True,.has_hw_multiview=True,.has_fs_tex_prefetch=True,.has_sampler_minmax=True,.supports_double_threadsize=True,.sysmem_per_ccu_depth_cache_size=262144,.sysmem_per_ccu_color_cache_size=65536,.gmem_ccu_color_cache_fraction=3,.prim_alloc_threshold=7,.vs_max_inputs_count=32,.max_sets=8,.reg_size_vec4=96,.instr_cache_size=127,.supports_multiview_mask=True,.has_z24uint_s8uint=True,.tess_use_shared=True,.storage_16bit=True,.has_tex_filter_cubic=True,.has_separate_chroma_filter=True,.has_sample_locations=True,.has_lpac=True,.has_shading_rate=True,.has_getfiberid=True,.has_dp2acc=True,.has_dp4acc=True,.enable_lrz_fast_clear=True,.has_lrz_dir_tracking=True,.has_lrz_feedback=True,.has_per_view_viewport=True,.line_width_min=1.0,.line_width_max=127.5,.has_scalar_alu=True,.has_coherent_ubwc_flag_caches=True,.has_isam_v=True,.has_ssbo_imm_offsets=True,.has_early_preamble=True,},.a7xx={.has_event_write_sample_count=True,.load_inline_uniforms_via_preamble_ldgk=True,.load_shader_consts_via_preamble=True,.has_gmem_vpc_attr_buf=True,.sysmem_vpc_attr_buf_size=131072,.gmem_vpc_attr_buf_size=49152,.ubwc_unorm_snorm_int_compatible=True,.supports_ibo_ubwc=True,.has_generic_clear=True,.r8g8_faulty_fast_clear_quirk=True,.gs_vpc_adjacency_quirk=True,.storage_8bit=True,.ubwc_all_formats_compatible=True,.has_compliant_dp4acc=True,.ubwc_coherency_quirk=True,.has_persistent_counter=True,.has_64b_ssbo_atomics=True,},};

static const struct fd_dev_rec fd_dev_recs[] = {
   { {200, 0x20000ff}, "FD200", &__info0 },
   { {201, 0x20001ff}, "FD201", &__info0 },
   { {205, 0x20005ff}, "FD205", &__info0 },
   { {220, 0x20200ff}, "FD220", &__info0 },
   { {305, 0x30005ff}, "FD305", &__info1 },
   { {307, 0x30007ff}, "FD307", &__info1 },
   { {320, 0x30200ff}, "FD320", &__info1 },
   { {330, 0x30300ff}, "FD330", &__info1 },
   { {0, 0x3000512}, "FD305B", &__info1 },
   { {0, 0x3000620}, "FD306A", &__info1 },
   { {405, 0x40005ff}, "FD405", &__info2 },
   { {420, 0x40200ff}, "FD420", &__info2 },
   { {430, 0x40300ff}, "FD430", &__info2 },
   { {505, 0x50005ff}, "FD505", &__info3 },
   { {506, 0x50006ff}, "FD506", &__info3 },
   { {508, 0x50008ff}, "FD508", &__info3 },
   { {509, 0x50009ff}, "FD509", &__info3 },
   { {510, 0x50100ff}, "FD510", &__info4 },
   { {512, 0x50102ff}, "FD512", &__info4 },
   { {530, 0x50300ff}, "FD530", &__info5 },
   { {540, 0x50400ff}, "FD540", &__info5 },
   { {605, 0x60005ff}, "FD605", &__info6 },
   { {608, 0x60008ff}, "FD608", &__info6 },
   { {610, 0x60100ff}, "FD610", &__info6 },
   { {612, 0x60102ff}, "FD612", &__info6 },
   { {615, 0x60105ff}, "FD615", &__info7 },
   { {616, 0x60106ff}, "FD616", &__info7 },
   { {618, 0x60108ff}, "FD618", &__info7 },
   { {619, 0x60109ff}, "FD619", &__info7 },
   { {620, 0x60200ff}, "FD620", &__info8 },
   { {0, 0xffff06020100}, "FD621", &__info9 },
   { {630, 0x60300ff}, "FD630", &__info10 },
   { {640, 0x60400ff}, "FD640", &__info11 },
   { {680, 0x60800ff}, "FD680", &__info12 },
   { {650, 0x60500ff}, "FD650", &__info13 },
   { {0, 0xbe06030500}, "Adreno 8c Gen 3", &__info14 },
   { {0, 0x7506030500}, "Adreno 7c+ Gen 3", &__info14 },
   { {0, 0x6006030500}, "Adreno 7c+ Gen 3 Lite", &__info14 },
   { {0, 0xac06030500}, "FD643", &__info14 },
   { {0, 0xffff06030500}, "Adreno 7c+ Gen 3", &__info14 },
   { {660, 0x60600ff}, "FD660", &__info15 },
   { {0, 0x6060201}, "FD644", &__info16 },
   { {0, 0xffff06060300}, "FD663", &__info16 },
   { {690, 0x60900ff}, "FD690", &__info17 },
   { {0, 0xffff06090000}, "FD690", &__info17 },
   { {0, 0x7030002}, "FD725", &__info18 },
   { {0, 0xffff07030002}, "FD725", &__info18 },
   { {0, 0x7030001}, "FD730", &__info19 },
   { {0, 0xffff07030001}, "FD730", &__info19 },
   { {0, 0x43030b00}, "FD735", &__info20 },
   { {740, 0x70400ff}, "FD740", &__info21 },
   { {0, 0x43050a01}, "FD740", &__info21 },
   { {0, 0xffff43050a01}, "FD740", &__info21 },
   { {0, 0xffff43050c01}, "Adreno X1-85", &__info22 },
   { {0, 0x43050a00}, "FDA32", &__info23 },
   { {0, 0xffff43050a00}, "FDA32", &__info23 },
   { {0, 0x43050b00}, "FD740v3", &__info24 },
   { {0, 0xffff43050b00}, "FD740v3", &__info24 },
   { {0, 0x43051401}, "FD750", &__info25 },
   { {0, 0xffff43051401}, "FD750", &__info25 },
};

void
fd_dev_info_apply_dbg_options(struct fd_dev_info *info)
{
    const char *env = debug_get_option("FD_DEV_FEATURES", NULL);
    if (!env || !*env)
        return;

    char *features = strdup(env);
    char *feature, *feature_end;
    feature = strtok_r(features, ":", &feature_end);
    while (feature != NULL) {
        char *name, *name_end;
        name = strtok_r(feature, "=", &name_end);

        if (!name) {
            mesa_loge("Invalid feature \"%s\" in FD_DEV_FEATURES", feature);
            exit(1);
        }

        char *value = strtok_r(NULL, "=", &name_end);

        feature = strtok_r(NULL, ":", &feature_end);

  
        if (strcmp(name, "has_cp_reg_write") == 0) {
            info->a6xx.has_cp_reg_write = debug_parse_bool_option(value, info->a6xx.has_cp_reg_write);
            continue;
        }
  
        if (strcmp(name, "has_8bpp_ubwc") == 0) {
            info->a6xx.has_8bpp_ubwc = debug_parse_bool_option(value, info->a6xx.has_8bpp_ubwc);
            continue;
        }
  
        if (strcmp(name, "has_gmem_fast_clear") == 0) {
            info->a6xx.has_gmem_fast_clear = debug_parse_bool_option(value, info->a6xx.has_gmem_fast_clear);
            continue;
        }
  
        if (strcmp(name, "has_hw_multiview") == 0) {
            info->a6xx.has_hw_multiview = debug_parse_bool_option(value, info->a6xx.has_hw_multiview);
            continue;
        }
  
        if (strcmp(name, "has_fs_tex_prefetch") == 0) {
            info->a6xx.has_fs_tex_prefetch = debug_parse_bool_option(value, info->a6xx.has_fs_tex_prefetch);
            continue;
        }
  
        if (strcmp(name, "has_sampler_minmax") == 0) {
            info->a6xx.has_sampler_minmax = debug_parse_bool_option(value, info->a6xx.has_sampler_minmax);
            continue;
        }
  
        if (strcmp(name, "supports_double_threadsize") == 0) {
            info->a6xx.supports_double_threadsize = debug_parse_bool_option(value, info->a6xx.supports_double_threadsize);
            continue;
        }
  
        if (strcmp(name, "sysmem_per_ccu_depth_cache_size") == 0) {
            info->a6xx.sysmem_per_ccu_depth_cache_size = debug_parse_num_option(value, info->a6xx.sysmem_per_ccu_depth_cache_size);
            continue;
        }
  
        if (strcmp(name, "sysmem_per_ccu_color_cache_size") == 0) {
            info->a6xx.sysmem_per_ccu_color_cache_size = debug_parse_num_option(value, info->a6xx.sysmem_per_ccu_color_cache_size);
            continue;
        }
  
        if (strcmp(name, "gmem_ccu_color_cache_fraction") == 0) {
            info->a6xx.gmem_ccu_color_cache_fraction = debug_parse_num_option(value, info->a6xx.gmem_ccu_color_cache_fraction);
            continue;
        }
  
        if (strcmp(name, "prim_alloc_threshold") == 0) {
            info->a6xx.prim_alloc_threshold = debug_parse_num_option(value, info->a6xx.prim_alloc_threshold);
            continue;
        }
  
        if (strcmp(name, "vs_max_inputs_count") == 0) {
            info->a6xx.vs_max_inputs_count = debug_parse_num_option(value, info->a6xx.vs_max_inputs_count);
            continue;
        }
  
        if (strcmp(name, "max_sets") == 0) {
            info->a6xx.max_sets = debug_parse_num_option(value, info->a6xx.max_sets);
            continue;
        }
  
        if (strcmp(name, "line_width_min") == 0) {
            info->a6xx.line_width_min = debug_parse_num_option(value, info->a6xx.line_width_min);
            continue;
        }
  
        if (strcmp(name, "line_width_max") == 0) {
            info->a6xx.line_width_max = debug_parse_num_option(value, info->a6xx.line_width_max);
            continue;
        }
  
        if (strcmp(name, "reg_size_vec4") == 0) {
            info->a6xx.reg_size_vec4 = debug_parse_num_option(value, info->a6xx.reg_size_vec4);
            continue;
        }
  
        if (strcmp(name, "instr_cache_size") == 0) {
            info->a6xx.instr_cache_size = debug_parse_num_option(value, info->a6xx.instr_cache_size);
            continue;
        }
  
        if (strcmp(name, "indirect_draw_wfm_quirk") == 0) {
            info->a6xx.indirect_draw_wfm_quirk = debug_parse_bool_option(value, info->a6xx.indirect_draw_wfm_quirk);
            continue;
        }
  
        if (strcmp(name, "depth_bounds_require_depth_test_quirk") == 0) {
            info->a6xx.depth_bounds_require_depth_test_quirk = debug_parse_bool_option(value, info->a6xx.depth_bounds_require_depth_test_quirk);
            continue;
        }
  
        if (strcmp(name, "supports_multiview_mask") == 0) {
            info->a6xx.supports_multiview_mask = debug_parse_bool_option(value, info->a6xx.supports_multiview_mask);
            continue;
        }
  
        if (strcmp(name, "has_z24uint_s8uint") == 0) {
            info->a6xx.has_z24uint_s8uint = debug_parse_bool_option(value, info->a6xx.has_z24uint_s8uint);
            continue;
        }
  
        if (strcmp(name, "tess_use_shared") == 0) {
            info->a6xx.tess_use_shared = debug_parse_bool_option(value, info->a6xx.tess_use_shared);
            continue;
        }
  
        if (strcmp(name, "storage_16bit") == 0) {
            info->a6xx.storage_16bit = debug_parse_bool_option(value, info->a6xx.storage_16bit);
            continue;
        }
  
        if (strcmp(name, "has_tex_filter_cubic") == 0) {
            info->a6xx.has_tex_filter_cubic = debug_parse_bool_option(value, info->a6xx.has_tex_filter_cubic);
            continue;
        }
  
        if (strcmp(name, "has_separate_chroma_filter") == 0) {
            info->a6xx.has_separate_chroma_filter = debug_parse_bool_option(value, info->a6xx.has_separate_chroma_filter);
            continue;
        }
  
        if (strcmp(name, "has_sample_locations") == 0) {
            info->a6xx.has_sample_locations = debug_parse_bool_option(value, info->a6xx.has_sample_locations);
            continue;
        }
  
        if (strcmp(name, "has_dp2acc") == 0) {
            info->a6xx.has_dp2acc = debug_parse_bool_option(value, info->a6xx.has_dp2acc);
            continue;
        }
  
        if (strcmp(name, "has_lrz_dir_tracking") == 0) {
            info->a6xx.has_lrz_dir_tracking = debug_parse_bool_option(value, info->a6xx.has_lrz_dir_tracking);
            continue;
        }
  
        if (strcmp(name, "enable_lrz_fast_clear") == 0) {
            info->a6xx.enable_lrz_fast_clear = debug_parse_bool_option(value, info->a6xx.enable_lrz_fast_clear);
            continue;
        }
  
        if (strcmp(name, "lrz_track_quirk") == 0) {
            info->a6xx.lrz_track_quirk = debug_parse_bool_option(value, info->a6xx.lrz_track_quirk);
            continue;
        }
  
        if (strcmp(name, "has_lrz_feedback") == 0) {
            info->a6xx.has_lrz_feedback = debug_parse_bool_option(value, info->a6xx.has_lrz_feedback);
            continue;
        }
  
        if (strcmp(name, "has_per_view_viewport") == 0) {
            info->a6xx.has_per_view_viewport = debug_parse_bool_option(value, info->a6xx.has_per_view_viewport);
            continue;
        }
  
        if (strcmp(name, "has_scalar_alu") == 0) {
            info->a6xx.has_scalar_alu = debug_parse_bool_option(value, info->a6xx.has_scalar_alu);
            continue;
        }
  
        if (strcmp(name, "has_early_preamble") == 0) {
            info->a6xx.has_early_preamble = debug_parse_bool_option(value, info->a6xx.has_early_preamble);
            continue;
        }
  
        if (strcmp(name, "has_lpac") == 0) {
            info->a6xx.has_lpac = debug_parse_bool_option(value, info->a6xx.has_lpac);
            continue;
        }
  
        if (strcmp(name, "has_shading_rate") == 0) {
            info->a6xx.has_shading_rate = debug_parse_bool_option(value, info->a6xx.has_shading_rate);
            continue;
        }
  
        if (strcmp(name, "has_getfiberid") == 0) {
            info->a6xx.has_getfiberid = debug_parse_bool_option(value, info->a6xx.has_getfiberid);
            continue;
        }
  
        if (strcmp(name, "has_dp4acc") == 0) {
            info->a6xx.has_dp4acc = debug_parse_bool_option(value, info->a6xx.has_dp4acc);
            continue;
        }
  
        if (strcmp(name, "has_isam_v") == 0) {
            info->a6xx.has_isam_v = debug_parse_bool_option(value, info->a6xx.has_isam_v);
            continue;
        }
  
        if (strcmp(name, "has_ssbo_imm_offsets") == 0) {
            info->a6xx.has_ssbo_imm_offsets = debug_parse_bool_option(value, info->a6xx.has_ssbo_imm_offsets);
            continue;
        }
  
        if (strcmp(name, "broken_ds_ubwc_quirk") == 0) {
            info->a6xx.broken_ds_ubwc_quirk = debug_parse_bool_option(value, info->a6xx.broken_ds_ubwc_quirk);
            continue;
        }
  
        if (strcmp(name, "has_coherent_ubwc_flag_caches") == 0) {
            info->a6xx.has_coherent_ubwc_flag_caches = debug_parse_bool_option(value, info->a6xx.has_coherent_ubwc_flag_caches);
            continue;
        }
  
        if (strcmp(name, "supports_ibo_ubwc") == 0) {
            info->a7xx.supports_ibo_ubwc = debug_parse_bool_option(value, info->a7xx.supports_ibo_ubwc);
            continue;
        }
  
        if (strcmp(name, "fs_must_have_non_zero_constlen_quirk") == 0) {
            info->a7xx.fs_must_have_non_zero_constlen_quirk = debug_parse_bool_option(value, info->a7xx.fs_must_have_non_zero_constlen_quirk);
            continue;
        }
  
        if (strcmp(name, "enable_tp_ubwc_flag_hint") == 0) {
            info->a7xx.enable_tp_ubwc_flag_hint = debug_parse_bool_option(value, info->a7xx.enable_tp_ubwc_flag_hint);
            continue;
        }
  
        if (strcmp(name, "cmdbuf_start_a725_quirk") == 0) {
            info->a7xx.cmdbuf_start_a725_quirk = debug_parse_bool_option(value, info->a7xx.cmdbuf_start_a725_quirk);
            continue;
        }
  
        if (strcmp(name, "stsc_duplication_quirk") == 0) {
            info->a7xx.stsc_duplication_quirk = debug_parse_bool_option(value, info->a7xx.stsc_duplication_quirk);
            continue;
        }
  
        if (strcmp(name, "has_event_write_sample_count") == 0) {
            info->a7xx.has_event_write_sample_count = debug_parse_bool_option(value, info->a7xx.has_event_write_sample_count);
            continue;
        }
  
        if (strcmp(name, "ubwc_unorm_snorm_int_compatible") == 0) {
            info->a7xx.ubwc_unorm_snorm_int_compatible = debug_parse_bool_option(value, info->a7xx.ubwc_unorm_snorm_int_compatible);
            continue;
        }
  
        if (strcmp(name, "has_64b_ssbo_atomics") == 0) {
            info->a7xx.has_64b_ssbo_atomics = debug_parse_bool_option(value, info->a7xx.has_64b_ssbo_atomics);
            continue;
        }
  
        if (strcmp(name, "compute_constlen_quirk") == 0) {
            info->a7xx.compute_constlen_quirk = debug_parse_bool_option(value, info->a7xx.compute_constlen_quirk);
            continue;
        }
  
        if (strcmp(name, "load_inline_uniforms_via_preamble_ldgk") == 0) {
            info->a7xx.load_inline_uniforms_via_preamble_ldgk = debug_parse_bool_option(value, info->a7xx.load_inline_uniforms_via_preamble_ldgk);
            continue;
        }
  
        if (strcmp(name, "load_shader_consts_via_preamble") == 0) {
            info->a7xx.load_shader_consts_via_preamble = debug_parse_bool_option(value, info->a7xx.load_shader_consts_via_preamble);
            continue;
        }
  
        if (strcmp(name, "has_gmem_vpc_attr_buf") == 0) {
            info->a7xx.has_gmem_vpc_attr_buf = debug_parse_bool_option(value, info->a7xx.has_gmem_vpc_attr_buf);
            continue;
        }
  
        if (strcmp(name, "sysmem_vpc_attr_buf_size") == 0) {
            info->a7xx.sysmem_vpc_attr_buf_size = debug_parse_num_option(value, info->a7xx.sysmem_vpc_attr_buf_size);
            continue;
        }
  
        if (strcmp(name, "gmem_vpc_attr_buf_size") == 0) {
            info->a7xx.gmem_vpc_attr_buf_size = debug_parse_num_option(value, info->a7xx.gmem_vpc_attr_buf_size);
            continue;
        }
  
        if (strcmp(name, "has_generic_clear") == 0) {
            info->a7xx.has_generic_clear = debug_parse_bool_option(value, info->a7xx.has_generic_clear);
            continue;
        }
  
        if (strcmp(name, "r8g8_faulty_fast_clear_quirk") == 0) {
            info->a7xx.r8g8_faulty_fast_clear_quirk = debug_parse_bool_option(value, info->a7xx.r8g8_faulty_fast_clear_quirk);
            continue;
        }
  
        if (strcmp(name, "gs_vpc_adjacency_quirk") == 0) {
            info->a7xx.gs_vpc_adjacency_quirk = debug_parse_bool_option(value, info->a7xx.gs_vpc_adjacency_quirk);
            continue;
        }
  
        if (strcmp(name, "storage_8bit") == 0) {
            info->a7xx.storage_8bit = debug_parse_bool_option(value, info->a7xx.storage_8bit);
            continue;
        }
  
        if (strcmp(name, "ubwc_all_formats_compatible") == 0) {
            info->a7xx.ubwc_all_formats_compatible = debug_parse_bool_option(value, info->a7xx.ubwc_all_formats_compatible);
            continue;
        }
  
        if (strcmp(name, "has_compliant_dp4acc") == 0) {
            info->a7xx.has_compliant_dp4acc = debug_parse_bool_option(value, info->a7xx.has_compliant_dp4acc);
            continue;
        }
  
        if (strcmp(name, "ubwc_coherency_quirk") == 0) {
            info->a7xx.ubwc_coherency_quirk = debug_parse_bool_option(value, info->a7xx.ubwc_coherency_quirk);
            continue;
        }
  
        if (strcmp(name, "has_persistent_counter") == 0) {
            info->a7xx.has_persistent_counter = debug_parse_bool_option(value, info->a7xx.has_persistent_counter);
            continue;
        }

        mesa_loge("Invalid feature \"%s\" in FD_DEV_FEATURES", name);
        exit(1);
    }

    free(features);
}

