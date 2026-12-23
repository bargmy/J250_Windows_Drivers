/* SPDX-License-Identifier: MIT */
#include "j250_render_core.h"
#include <string.h>

#define SLOT_BITS J250_RENDER_SLOT_BITS
#define SLOT_MASK ((1u << SLOT_BITS) - 1u)
#define GENERATION_MAX (UINT32_MAX >> SLOT_BITS)
#define ALL_BINDS 0x000001ffu

_Static_assert(sizeof(struct j250_render_resource_desc) == J250_RENDER_RESOURCE_DESC_BYTES,
               "resource wire layout");
_Static_assert(sizeof(struct j250_render_batch_header) == J250_RENDER_BATCH_HEADER_BYTES,
               "batch wire layout");
_Static_assert(sizeof(struct j250_render_command) == J250_RENDER_COMMAND_BYTES,
               "command wire layout");
_Static_assert(J250_RENDER_MAX_RESOURCES <= SLOT_MASK, "handle slot fits low bits");

static uint32_t read32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void read_words(uint32_t *out, const void *source, uint32_t words)
{
    const uint8_t *p = (const uint8_t *)source;
    uint32_t i;
    for (i = 0; i < words; ++i) out[i] = read32(p + 4u * i);
}

static uint64_t align_up(uint64_t n, uint32_t alignment)
{
    return (n + alignment - 1u) & ~(uint64_t)(alignment - 1u);
}

static uint32_t pixel_bytes(uint32_t format)
{
    switch (format) {
    case J250_RENDER_FORMAT_R8:
    case J250_RENDER_FORMAT_A8:
        return 1u;
    case J250_RENDER_FORMAT_R16:
    case J250_RENDER_FORMAT_B5G6R5:
    case J250_RENDER_FORMAT_B5G5R5A1:
    case J250_RENDER_FORMAT_D16:
        return 2u;
    case J250_RENDER_FORMAT_BGRA8:
    case J250_RENDER_FORMAT_BGRX8:
    case J250_RENDER_FORMAT_RGBA8:
    case J250_RENDER_FORMAT_RGBX8:
    case J250_RENDER_FORMAT_D24S8:
    case J250_RENDER_FORMAT_R32:
    case J250_RENDER_FORMAT_BGRA8_SRGB:
    case J250_RENDER_FORMAT_RGBA8_SRGB:
    case J250_RENDER_FORMAT_R16G16F:
    case J250_RENDER_FORMAT_R32F:
    case J250_RENDER_FORMAT_R10G10B10A2:
    case J250_RENDER_FORMAT_D32F:
        return 4u;
    case J250_RENDER_FORMAT_R16G16B16A16F:
        return 8u;
    case J250_RENDER_FORMAT_R32G32B32A32F:
        return 16u;
    case J250_RENDER_FORMAT_BC1:
        return 8u; /* bytes per 4x4 block */
    case J250_RENDER_FORMAT_BC2:
    case J250_RENDER_FORMAT_BC3:
        return 16u; /* bytes per 4x4 block */
    default:
        return 0u;
    }
}

static uint32_t handle_of(uint32_t index, const struct j250_render_resource *r)
{
    return (r->generation << SLOT_BITS) | (index + 1u);
}

static int resource_index(const struct j250_resource_manager *m, uint32_t handle,
                          uint32_t *index)
{
    uint32_t slot = handle & SLOT_MASK, generation = handle >> SLOT_BITS;
    const struct j250_render_resource *r;
    if (!m || !index || !slot || slot > J250_RENDER_MAX_RESOURCES || !generation)
        return J250_RENDER_STALE_HANDLE;
    --slot;
    r = &m->resource[slot];
    if ((r->state != J250_RESOURCE_LIVE && r->state != J250_RESOURCE_ZOMBIE) ||
        r->generation != generation) return J250_RENDER_STALE_HANDLE;
    *index = slot;
    return J250_RENDER_OK;
}

static void free_resource(struct j250_resource_manager *m, uint32_t slot)
{
    struct j250_render_resource *r = &m->resource[slot];
    uint32_t generation = r->generation;
    m->live_pages-=r->allocation_bytes/J250_RENDER_PAGE_BYTES;
    memset(r, 0, sizeof(*r));
    r->generation = generation;
    r->state = generation == GENERATION_MAX ? J250_RESOURCE_RETIRED : J250_RESOURCE_FREE;
    --m->live_count;
}

int j250_rm_init(struct j250_resource_manager *m, uint32_t bytes, uint32_t max_dimension)
{
    if (!m || !bytes || (bytes & (J250_RENDER_PAGE_BYTES - 1u)) ||
        !max_dimension || max_dimension > 32768u ||
        (max_dimension & (max_dimension - 1u))) return J250_RENDER_INVALID;
    memset(m, 0, sizeof(*m));
    m->capacity_bytes = bytes;
    m->max_dimension = max_dimension;
    return J250_RENDER_OK;
}

static int make_layout(const struct j250_resource_manager *m,
                       struct j250_render_resource *r)
{
    const struct j250_render_resource_desc *d = &r->desc;
    uint32_t i, face, level, width, height, bpp, max_levels, largest;
    uint64_t end = 0;
    if (d->size != sizeof(*d) || d->version != J250_RENDER_ABI_VERSION ||
        !d->bind_flags || (d->bind_flags & ~ALL_BINDS)) return J250_RENDER_INVALID;
    for (i = 0; i < 6u; ++i) if (d->reserved[i]) return J250_RENDER_INVALID;
    if (d->kind == J250_RENDER_BUFFER) {
        if (d->format != J250_RENDER_FORMAT_RAW || !d->byte_length ||
            d->width || d->height || d->levels || d->array_size ||
            (d->bind_flags & (J250_RENDER_BIND_RENDER_TARGET | J250_RENDER_BIND_DEPTH_STENCIL)))
            return J250_RENDER_INVALID;
        end = align_up(d->byte_length, J250_RENDER_PAGE_BYTES);
        if (end > m->capacity_bytes) return J250_RENDER_NO_MEMORY;
        r->allocation_bytes = (uint32_t)end;
        r->subresource_count = 1u;
        r->sub[0].bytes = d->byte_length;
        r->sub[0].width = d->byte_length;
        r->sub[0].height = 1u;
        r->sub[0].row_pitch = d->byte_length;
        return J250_RENDER_OK;
    }
    if (d->kind != J250_RENDER_TEXTURE2D) return J250_RENDER_UNSUPPORTED;
    bpp = pixel_bytes(d->format);
    if (!bpp || d->byte_length || !d->width || !d->height ||
        d->width > m->max_dimension || d->height > m->max_dimension ||
        !d->levels || d->levels > J250_RENDER_MAX_LEVELS || !d->array_size ||
        d->array_size > J250_RENDER_MAX_ARRAY_SIZE ||
        (d->bind_flags & (J250_RENDER_BIND_VERTEX_BUFFER | J250_RENDER_BIND_INDEX_BUFFER |
                          J250_RENDER_BIND_CONSTANT_BUFFER | J250_RENDER_BIND_SHADER_BINARY))) return J250_RENDER_INVALID;
    if (j250_render_is_depth_format(d->format)) {
        if (d->bind_flags & J250_RENDER_BIND_RENDER_TARGET) return J250_RENDER_INVALID;
    } else if (d->bind_flags & J250_RENDER_BIND_DEPTH_STENCIL) return J250_RENDER_INVALID;
    if (j250_render_is_bc_format(d->format) || d->format==J250_RENDER_FORMAT_R8) {
        if (d->bind_flags & (J250_RENDER_BIND_RENDER_TARGET | J250_RENDER_BIND_DEPTH_STENCIL))
            return J250_RENDER_INVALID;
    }
    largest = d->width > d->height ? d->width : d->height;
    max_levels = 1u;
    while (largest > 1u) { largest >>= 1; ++max_levels; }
    if (d->levels > max_levels || d->array_size * d->levels > J250_RESOURCE_LAYOUT_COUNT)
        return J250_RENDER_INVALID;
    for (face = 0; face < d->array_size; ++face) {
        width = d->width; height = d->height;
        for (level = 0; level < d->levels; ++level) {
            struct j250_render_subresource *sub = &r->sub[r->subresource_count];
            uint32_t row_elems = j250_render_is_bc_format(d->format) ? ((width + 3u) >> 2) : width;
            uint32_t row_count = j250_render_is_bc_format(d->format) ? ((height + 3u) >> 2) : height;
            uint64_t pitch = align_up((uint64_t)row_elems * bpp, J250_RENDER_ROW_ALIGNMENT);
            uint64_t length = pitch * row_count;
            end = align_up(end, J250_RENDER_ROW_ALIGNMENT);
            if (end + length > m->capacity_bytes) return J250_RENDER_NO_MEMORY;
            sub->offset = (uint32_t)end;
            sub->bytes = (uint32_t)length;
            sub->row_pitch = (uint32_t)pitch;
            sub->width = width; sub->height = height;
            ++r->subresource_count;
            end += length;
            if (width > 1u) width >>= 1;
            if (height > 1u) height >>= 1;
        }
    }
    end = align_up(end, J250_RENDER_PAGE_BYTES);
    if (end > m->capacity_bytes) return J250_RENDER_NO_MEMORY;
    r->allocation_bytes = (uint32_t)end;
    return J250_RENDER_OK;
}

static int find_range(const struct j250_resource_manager *m, uint32_t bytes,
                      uint32_t *offset)
{
    uint32_t i, passes;
    uint64_t candidate = 0;
    for (passes = 0; passes <= J250_RENDER_MAX_RESOURCES; ++passes) {
        uint64_t next = candidate;
        if (candidate + bytes > m->capacity_bytes) return J250_RENDER_NO_MEMORY;
        for (i = 0; i < J250_RENDER_MAX_RESOURCES; ++i) {
            const struct j250_render_resource *r = &m->resource[i];
            uint64_t start, end;
            if (r->state != J250_RESOURCE_LIVE && r->state != J250_RESOURCE_ZOMBIE) continue;
            start = r->segment_offset; end = start + r->allocation_bytes;
            if (candidate < end && start < candidate + bytes && end > next) next = end;
        }
        if (next == candidate) { *offset = (uint32_t)candidate; return J250_RENDER_OK; }
        candidate = align_up(next, J250_RENDER_PAGE_BYTES);
    }
    return J250_RENDER_NO_MEMORY;
}

int j250_rm_create(struct j250_resource_manager *m, uint32_t owner,
                   const void *wire, size_t bytes, uint32_t *handle)
{
    struct j250_render_resource made;
    uint32_t descriptor_words[16];
    uint32_t slot, offset;
    int result;
    if (handle) *handle = 0u;
    if (!m || !m->capacity_bytes || !owner || !wire || !handle ||
        bytes != J250_RENDER_RESOURCE_DESC_BYTES) return J250_RENDER_INVALID;
    memset(&made, 0, sizeof(made));
    read_words(descriptor_words, wire, 16u);
    memcpy(&made.desc, descriptor_words, sizeof(made.desc));
    result = make_layout(m, &made);
    if (result != J250_RENDER_OK) return result;
    /* VidMm placement is independent of slot order. Rotate to avoid scanning
     * thousands of live resources and repeatedly aging the same handle. */
    slot = m->external_placement ? m->next_slot : 0u;
    for (uint32_t i = 0; ; ++i) {
        if (i == J250_RENDER_MAX_RESOURCES) return J250_RENDER_NO_MEMORY;
        if (m->resource[slot].state == J250_RESOURCE_FREE) break;
        if (++slot == J250_RENDER_MAX_RESOURCES) slot = 0u;
    }
    /* VidMm assigns the actual segment range at page-in. A second permanent
     * reservation here would charge evicted resources against the aperture. */
    if (m->external_placement) offset=UINT32_MAX;
    else {
        result = find_range(m, made.allocation_bytes, &offset);
        if (result != J250_RENDER_OK) return result;
    }
    made.state = J250_RESOURCE_LIVE;
    made.generation = m->resource[slot].generation + 1u;
    made.owner = owner;
    made.segment_offset = offset;
    m->resource[slot] = made;
    if (m->external_placement)
        m->next_slot = slot + 1u == J250_RENDER_MAX_RESOURCES ? 0u : slot + 1u;
    ++m->live_count;
    m->live_pages+=made.allocation_bytes/J250_RENDER_PAGE_BYTES;
    *handle = handle_of(slot, &m->resource[slot]);
    return J250_RENDER_OK;
}

int j250_rm_lookup(const struct j250_resource_manager *m, uint32_t owner,
                   uint32_t handle, const struct j250_render_resource **out)
{
    uint32_t slot;
    int result;
    if (out) *out = NULL;
    if (!out || !owner) return J250_RENDER_INVALID;
    result = resource_index(m, handle, &slot);
    if (result != J250_RENDER_OK) return result;
    if (m->resource[slot].state != J250_RESOURCE_LIVE) return J250_RENDER_STALE_HANDLE;
    if (m->resource[slot].owner != owner) return J250_RENDER_ACCESS_DENIED;
    *out = &m->resource[slot];
    return J250_RENDER_OK;
}

int j250_rm_lookup_retained(const struct j250_resource_manager *m, uint32_t handle,
                            const struct j250_render_resource **out)
{
    uint32_t slot;
    int result;
    if (out) *out = NULL;
    if (!out) return J250_RENDER_INVALID;
    result = resource_index(m, handle, &slot);
    if (result != J250_RENDER_OK) return result;
    if (!m->resource[slot].references) return J250_RENDER_STALE_HANDLE;
    *out = &m->resource[slot];
    return J250_RENDER_OK;
}

int j250_rm_destroy(struct j250_resource_manager *m, uint32_t owner, uint32_t handle)
{
    const struct j250_render_resource *view;
    uint32_t slot;
    int result = j250_rm_lookup(m, owner, handle, &view);
    if (result != J250_RENDER_OK) return result;
    slot = (handle & SLOT_MASK) - 1u;
    m->resource[slot].state = J250_RESOURCE_ZOMBIE;
    if (!view->references) free_resource(m, slot);
    return J250_RENDER_OK;
}

int j250_rm_acquire(struct j250_resource_manager *m, uint32_t owner, uint32_t handle)
{
    const struct j250_render_resource *view;
    int result = j250_rm_lookup(m, owner, handle, &view);
    if (result != J250_RENDER_OK) return result;
    if (view->references == UINT32_MAX) return J250_RENDER_EXHAUSTED;
    ++m->resource[(handle & SLOT_MASK) - 1u].references;
    return J250_RENDER_OK;
}

int j250_rm_release(struct j250_resource_manager *m, uint32_t handle)
{
    uint32_t slot;
    struct j250_render_resource *r;
    int result = resource_index(m, handle, &slot);
    if (result != J250_RENDER_OK) return result;
    r = &m->resource[slot];
    if (!r->references) return J250_RENDER_INVALID;
    --r->references;
    if (!r->references && r->state == J250_RESOURCE_ZOMBIE) free_resource(m, slot);
    return J250_RENDER_OK;
}

static int add_reference(struct j250_render_job *job, uint32_t handle)
{
    uint32_t i;
    for (i = 0; i < job->reference_count; ++i)
        if (job->references[i] == handle) return J250_RENDER_OK;
    if (job->reference_count == J250_RENDER_MAX_JOB_REFS) return J250_RENDER_INVALID;
    job->references[job->reference_count++] = handle;
    return J250_RENDER_OK;
}

static int get_resource(struct j250_resource_manager *m, struct j250_render_job *job,
                        uint32_t handle, uint32_t bind, uint32_t kind,
                        const struct j250_render_resource **out)
{
    int result = j250_rm_lookup(m, job->owner_id, handle, out);
    if (result != J250_RENDER_OK) return result;
    if ((*out)->desc.kind != kind) return J250_RENDER_INVALID;
    if (((*out)->desc.bind_flags & bind) != bind) return J250_RENDER_ACCESS_DENIED;
    if ((*out)->references == UINT32_MAX) return J250_RENDER_EXHAUSTED;
    return add_reference(job, handle);
}

static int rectangle(const struct j250_render_resource *r, uint32_t subresource,
                      uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
    const struct j250_render_subresource *sub;
    if (subresource >= r->subresource_count || !width || !height) return 0;
    sub = &r->sub[subresource];
    return x < sub->width && y < sub->height &&
           width <= sub->width - x && height <= sub->height - y;
}

static int command_valid(struct j250_resource_manager *m, struct j250_render_job *job,
                         const struct j250_render_command *command)
{
    const uint32_t *w = command->word;
    const struct j250_render_resource *src, *dst;
    uint32_t first_reserved, i;
    int result;
    if (w[1] != J250_RENDER_COMMAND_BYTES) return J250_RENDER_INVALID;
    switch (w[0]) {
    case J250_RENDER_TEXTURE_VERTEX: first_reserved=16u;break;
    case J250_RENDER_COLOR_VERTEX:
        if(w[11]||w[12]||w[13]||(w[14]&63u))return J250_RENDER_INVALID;
        first_reserved=16u;break;
    case J250_RENDER_COPY_BUFFER: first_reserved = 7u; break;
    case J250_RENDER_FILL_BUFFER: first_reserved = 6u; break;
    case J250_RENDER_COPY_TEXTURE2D: first_reserved = 12u; break;
    case J250_RENDER_CLEAR_TEXTURE2D: first_reserved = 9u; break;
    case J250_RENDER_CUSTOM_STATE: first_reserved = 16u; break;
    case J250_RENDER_CUSTOM_DRAW: first_reserved = 6u; break;
    case J250_RENDER_CUSTOM_CONSTANTS: first_reserved = 16u; break;
    case J250_RENDER_CUSTOM_ATTR: first_reserved = 7u; break;
    case J250_RENDER_CUSTOM_VARYINGS: first_reserved = 14u; break;
    case J250_RENDER_CUSTOM_TEXTURE: first_reserved = 10u; break;
    case J250_RENDER_CUSTOM_BLEND: first_reserved = 9u; break;
    case J250_RENDER_CUSTOM_RASTER: first_reserved = 12u; break;
    default: return J250_RENDER_UNSUPPORTED;
    }
    for (i = first_reserved; i < 16u; ++i) if (w[i]) return J250_RENDER_INVALID;
    switch (w[0]) {
    case J250_RENDER_TEXTURE_VERTEX:
    case J250_RENDER_COLOR_VERTEX:
        if((w[15]&0xc00000c0u)||(w[14]&0xc0000080u)||
           (w[0]!=J250_RENDER_TEXTURE_VERTEX&&(w[14]&J250_TEXTURE_RGB_ONLY))||(w[15]&3u)==3u||
           (w[15]&12u)==12u||(!(w[15]&32u)&&((w[14]|w[15])>>8)))return J250_RENDER_INVALID;
        if(w[0]==J250_RENDER_TEXTURE_VERTEX){
            if(w[11]==w[2]||((w[14]>>2)&3u)>2u||((w[14]>>4)&3u)>2u||
               (w[12]&0x7fffffffu)>0x47800000u||(w[13]&0x7fffffffu)>0x47800000u)
                return J250_RENDER_INVALID;
            result=get_resource(m,job,w[11],J250_RENDER_BIND_SHADER_RESOURCE,J250_RENDER_TEXTURE2D,&src);
            if(result!=J250_RENDER_OK)return result;
            if(!j250_render_color32(src->desc.format)||src->desc.levels!=1u||
               src->desc.array_size!=1u||(src->sub[0].row_pitch&127u))return J250_RENDER_UNSUPPORTED;
        }
        result=get_resource(m,job,w[2],J250_RENDER_BIND_RENDER_TARGET,J250_RENDER_TEXTURE2D,&dst);
        if(result!=J250_RENDER_OK)return result;
        if(w[15]&32u){
            uint32_t x=(w[14]>>8)&1023u,y=w[14]>>18,r=(w[15]>>8)&1023u,b=w[15]>>18;
            if(x>r||y>b||r>=dst->desc.width||b>=dst->desc.height)return J250_RENDER_INVALID;
        }
        if(!j250_render_color32(dst->desc.format)||dst->desc.width>4096u||
           dst->desc.levels!=1u||dst->desc.array_size!=1u||(dst->sub[0].row_pitch&127u))
            return J250_RENDER_UNSUPPORTED;
        for(i=0;i<8;i++){
            uint32_t v=w[3+i];
            if((v&0x7fffffffu)>0x3f800000u||(i>=2&&v>0x3f800000u)||
               (i==3&&v!=0x3f800000u))return J250_RENDER_INVALID;
        }
        return J250_RENDER_OK;
    case J250_RENDER_COPY_BUFFER:
        result = get_resource(m, job, w[2], J250_RENDER_BIND_COPY_SOURCE, J250_RENDER_BUFFER, &src);
        if (result != J250_RENDER_OK) return result;
        result = get_resource(m, job, w[3], J250_RENDER_BIND_COPY_DESTINATION, J250_RENDER_BUFFER, &dst);
        if (result != J250_RENDER_OK) return result;
        if (!w[6] || w[4] >= src->desc.byte_length || w[5] >= dst->desc.byte_length ||
            w[6] > src->desc.byte_length - w[4] || w[6] > dst->desc.byte_length - w[5])
            return J250_RENDER_INVALID;
        if (w[2] == w[3] && (uint64_t)w[4] < (uint64_t)w[5] + w[6] &&
            (uint64_t)w[5] < (uint64_t)w[4] + w[6]) return J250_RENDER_OVERLAP;
        return J250_RENDER_OK;
    case J250_RENDER_FILL_BUFFER:
        result = get_resource(m, job, w[2], J250_RENDER_BIND_COPY_DESTINATION, J250_RENDER_BUFFER, &dst);
        if (result != J250_RENDER_OK) return result;
        if (!w[4] || ((w[3] | w[4]) & 3u) || w[3] >= dst->desc.byte_length ||
            w[4] > dst->desc.byte_length - w[3]) return J250_RENDER_INVALID;
        return J250_RENDER_OK;
    case J250_RENDER_COPY_TEXTURE2D:
        result = get_resource(m, job, w[2], J250_RENDER_BIND_COPY_SOURCE, J250_RENDER_TEXTURE2D, &src);
        if (result != J250_RENDER_OK) return result;
        result = get_resource(m, job, w[3], J250_RENDER_BIND_COPY_DESTINATION, J250_RENDER_TEXTURE2D, &dst);
        if (result != J250_RENDER_OK) return result;
        if (src->desc.format != dst->desc.format ||
            !rectangle(src, w[4], w[6], w[7], w[10], w[11]) ||
            !rectangle(dst, w[5], w[8], w[9], w[10], w[11])) return J250_RENDER_INVALID;
        if (w[2] == w[3] && w[4] == w[5] &&
            (uint64_t)w[6] < (uint64_t)w[8] + w[10] &&
            (uint64_t)w[8] < (uint64_t)w[6] + w[10] &&
            (uint64_t)w[7] < (uint64_t)w[9] + w[11] &&
            (uint64_t)w[9] < (uint64_t)w[7] + w[11]) return J250_RENDER_OVERLAP;
        return J250_RENDER_OK;
    case J250_RENDER_CLEAR_TEXTURE2D:
        result = get_resource(m, job, w[2], J250_RENDER_BIND_COPY_DESTINATION, J250_RENDER_TEXTURE2D, &dst);
        if (result != J250_RENDER_OK) return result;
        if (pixel_bytes(dst->desc.format) != 4u) return J250_RENDER_UNSUPPORTED;
        if (!rectangle(dst, w[3], w[4], w[5], w[6], w[7])) return J250_RENDER_INVALID;
        return J250_RENDER_OK;
    case J250_RENDER_CUSTOM_STATE: {
        const struct j250_render_resource *vs_buf, *fs_buf, *vb_buf, *depth_tex = NULL, *tex = NULL;
        uint32_t vs_grp = w[10] & 1023u, vs_reg = (w[10] >> 10) & 63u;
        uint32_t vs_cst = (w[10] >> 16) & 1023u, var_cnt = (w[10] >> 26) & 31u;
        uint32_t fs_grp = w[11] & 1023u, fs_reg = (w[11] >> 10) & 63u;
        uint32_t fs_cst = (w[11] >> 16) & 1023u;
        uint32_t blend = w[15] & 3u, cull = (w[15] >> 2) & 7u, clip = (w[15] >> 5) & 1u;
        if ((w[10] >> 31) || (w[15] & ~0x00ffffffu) || blend > 3u || cull > 6u || (cull & 3u) == 3u)
            return J250_RENDER_INVALID;
        if (!vs_grp || vs_grp > 512u || vs_reg > 48u || vs_cst > 512u || var_cnt > 16u ||
            !fs_grp || fs_grp > 512u || fs_reg > 48u || fs_cst > 512u)
            return J250_RENDER_INVALID;
        if (w[4] == w[5] || (w[6] && (w[4] == w[6] || w[5] == w[6]))) return J250_RENDER_INVALID;
        result = get_resource(m, job, w[2], J250_RENDER_BIND_RENDER_TARGET, J250_RENDER_TEXTURE2D, &dst);
        if (result != J250_RENDER_OK) return result;
        if (!j250_render_color32(dst->desc.format) || dst->desc.width > 4096u ||
            !dst->desc.levels || dst->desc.array_size != 1u || (dst->sub[0].row_pitch & 127u))
            return J250_RENDER_UNSUPPORTED;
        if (w[3]) {
            if (w[3] == w[2]) return J250_RENDER_INVALID;
            result = get_resource(m, job, w[3], J250_RENDER_BIND_DEPTH_STENCIL, J250_RENDER_TEXTURE2D, &depth_tex);
            if (result != J250_RENDER_OK) return result;
            if (!j250_render_is_depth_format(depth_tex->desc.format) ||
                depth_tex->desc.width != dst->desc.width || depth_tex->desc.height != dst->desc.height)
                return J250_RENDER_INVALID;
        }
        result = get_resource(m, job, w[4], J250_RENDER_BIND_SHADER_BINARY, J250_RENDER_BUFFER, &vs_buf);
        if (result != J250_RENDER_OK) return result;
        result = get_resource(m, job, w[5], J250_RENDER_BIND_SHADER_BINARY, J250_RENDER_BUFFER, &fs_buf);
        if (result != J250_RENDER_OK) return result;
        if (!w[8] || (w[8] & 7u) || w[8] > vs_buf->desc.byte_length ||
            !w[9] || (w[9] & 7u) || w[9] > fs_buf->desc.byte_length)
            return J250_RENDER_INVALID;
        if (w[6]) {
            result = get_resource(m, job, w[6], J250_RENDER_BIND_VERTEX_BUFFER, J250_RENDER_BUFFER, &vb_buf);
            if (result != J250_RENDER_OK) return result;
            job->custom_vb_bytes = vb_buf->desc.byte_length;
        } else {
            job->custom_vb_bytes = 0u;
        }
        if (w[7]) {
            if (w[7] == w[2] || w[7] == w[3]) return J250_RENDER_INVALID;
            result = get_resource(m, job, w[7], J250_RENDER_BIND_SHADER_RESOURCE, J250_RENDER_TEXTURE2D, &tex);
            if (result != J250_RENDER_OK) return result;
        }
        job->has_custom_state = 1u;
        job->custom_target_w = dst->desc.width;
        job->custom_target_h = dst->desc.height;
        job->custom_clip = clip;
        job->custom_has_attrs = 0u;
        job->custom_prim_type = 0u;
        job->custom_index_size = 0u;
        job->custom_ib_bytes = 0u;
        job->custom_index_offset = 0u;
        return J250_RENDER_OK;
    }
    case J250_RENDER_CUSTOM_CONSTANTS: {
        const struct j250_render_resource *cb, *ib;
        if (!job->has_custom_state) return J250_RENDER_INVALID;
        if (w[3] > 512u || w[5] > 512u || (w[3] && !w[2]) || (w[5] && !w[4]))
            return J250_RENDER_INVALID;
        if (w[2]) {
            result = get_resource(m, job, w[2], J250_RENDER_BIND_CONSTANT_BUFFER, J250_RENDER_BUFFER, &cb);
            if (result != J250_RENDER_OK) return result;
            if ((uint64_t)w[3] * 16u > cb->desc.byte_length) return J250_RENDER_INVALID;
        }
        if (w[4]) {
            result = get_resource(m, job, w[4], J250_RENDER_BIND_CONSTANT_BUFFER, J250_RENDER_BUFFER, &cb);
            if (result != J250_RENDER_OK) return result;
            if ((uint64_t)w[5] * 16u > cb->desc.byte_length) return J250_RENDER_INVALID;
        }
        if (w[7] && w[7] != 2u && w[7] != 4u) return J250_RENDER_INVALID;
        if (w[6]) {
            if (!w[7] || (w[8] & 3u)) return J250_RENDER_INVALID;
            result = get_resource(m, job, w[6], J250_RENDER_BIND_INDEX_BUFFER, J250_RENDER_BUFFER, &ib);
            if (result != J250_RENDER_OK) return result;
            if (w[8] >= ib->desc.byte_length) return J250_RENDER_INVALID;
            job->custom_index_size = w[7];
            job->custom_ib_bytes = ib->desc.byte_length;
            job->custom_index_offset = w[8];
        } else if (w[7] || w[8]) {
            return J250_RENDER_INVALID;
        }
        job->custom_prim_type = w[10] & 255u;
        if (w[15] > 1u || (w[15] && w[13] > w[14])) return J250_RENDER_INVALID;
        return J250_RENDER_OK;
    }
    case J250_RENDER_CUSTOM_ATTR: {
        const struct j250_render_resource *vb;
        if (!job->has_custom_state || job->custom_has_attrs >= 16u) return J250_RENDER_INVALID;
        if ((w[3] & 3u) || w[4] > 256u || (w[4] & 3u)) return J250_RENDER_INVALID;
        result = get_resource(m, job, w[2], J250_RENDER_BIND_VERTEX_BUFFER, J250_RENDER_BUFFER, &vb);
        if (result != J250_RENDER_OK) return result;
        if (w[3] >= vb->desc.byte_length) return J250_RENDER_INVALID;
        job->custom_has_attrs++;
        return J250_RENDER_OK;
    }
    case J250_RENDER_CUSTOM_VARYINGS: {
        if (!job->has_custom_state || w[2] >= 16u || !w[3] || w[3] > 4u || w[2] + w[3] > 16u)
            return J250_RENDER_INVALID;
        return J250_RENDER_OK;
    }
    case J250_RENDER_CUSTOM_TEXTURE: {
        const struct j250_render_resource *tex;
        if (!job->has_custom_state || w[2] >= 16u) return J250_RENDER_INVALID;
        result = get_resource(m, job, w[3], J250_RENDER_BIND_SHADER_RESOURCE, J250_RENDER_TEXTURE2D, &tex);
        if (result != J250_RENDER_OK) return result;
        if (w[5] >= tex->desc.levels || w[6] > tex->desc.levels - w[5]) return J250_RENDER_INVALID;
        return J250_RENDER_OK;
    }
    case J250_RENDER_CUSTOM_BLEND:
    case J250_RENDER_CUSTOM_RASTER:
        if (!job->has_custom_state) return J250_RENDER_INVALID;
        return J250_RENDER_OK;
    case J250_RENDER_CUSTOM_DRAW: {
        uint32_t vcount = w[2], vstride = w[3];
        if (!job->has_custom_state) return J250_RENDER_INVALID;
        if (!vcount || vcount > 65535u) return J250_RENDER_INVALID;
        if (job->custom_prim_type != 6u && (vcount % 3u)) return J250_RENDER_INVALID;
        if (job->custom_prim_type == 6u && vcount < 3u) return J250_RENDER_INVALID;
        if (job->custom_has_attrs) {
            if (vstride && (vstride > 256u || (vstride & 3u))) return J250_RENDER_INVALID;
        } else {
            if (!job->custom_vb_bytes || vstride < 16u || vstride > 256u || (vstride & 3u) ||
                (!job->custom_index_size && (uint64_t)vcount * vstride > job->custom_vb_bytes))
                return J250_RENDER_INVALID;
        }
        if (job->custom_index_size) {
            if ((uint64_t)job->custom_index_offset + (uint64_t)vcount * job->custom_index_size > job->custom_ib_bytes)
                return J250_RENDER_INVALID;
        }
        if (job->custom_clip) {
            uint32_t l = w[4] & 0xffffu, t = w[4] >> 16;
            uint32_t r = w[5] & 0xffffu, b = w[5] >> 16;
            if (l >= r || t >= b || r > job->custom_target_w || b > job->custom_target_h)
                return J250_RENDER_INVALID;
        } else if (w[4] || w[5]) {
            return J250_RENDER_INVALID;
        }
        return J250_RENDER_OK;
    }
    default: return J250_RENDER_UNSUPPORTED;
    }
}

int j250_sched_init(struct j250_render_scheduler *s, struct j250_resource_manager *m)
{
    if (!s || !m || !m->capacity_bytes) return J250_RENDER_INVALID;
    memset(s, 0, sizeof(*s));
    s->manager = m; s->state = J250_SCHED_RUNNING; s->epoch = 1u;
    return J250_RENDER_OK;
}

int j250_prepare_job(struct j250_resource_manager *manager, uint32_t owner,
                    uint32_t context, const void *wire, size_t bytes,
                    struct j250_render_job *job)
{
    uint32_t h[8], i, acquired = 0u;
    int result;
    if (!manager || !owner || !context || !wire || !job ||
        bytes < J250_RENDER_BATCH_HEADER_BYTES) return J250_RENDER_INVALID;
    read_words(h, wire, 8u);
    if (h[0] != J250_RENDER_BATCH_MAGIC || h[1] != J250_RENDER_ABI_VERSION ||
        h[2] != bytes || !h[3] || h[3] > J250_RENDER_MAX_COMMANDS ||
        h[2] != J250_RENDER_BATCH_HEADER_BYTES + h[3] * J250_RENDER_COMMAND_BYTES ||
        h[4] != context || h[5] || h[6] || h[7]) return J250_RENDER_INVALID;
    memset(job, 0, sizeof(*job));
    job->owner_id = owner; job->context_id = context;
    job->command_count = h[3];
    /* Capture every command into private, uncommitted storage before parsing. */
    for (i = 0; i < job->command_count; ++i)
        read_words(job->command[i].word,
            (const uint8_t *)wire + J250_RENDER_BATCH_HEADER_BYTES + i * J250_RENDER_COMMAND_BYTES, 16u);
    for (i = 0; i < job->command_count; ++i) {
        result = command_valid(manager, job, &job->command[i]);
        if (result != J250_RENDER_OK) goto fail;
    }
    for(i=0;i<job->command_count;i++){
        const uint32_t *v=job->command[i].word;
        if(v[0]!=J250_RENDER_COLOR_VERTEX&&v[0]!=J250_RENDER_TEXTURE_VERTEX)continue;
        for(uint32_t j=1;j<=2;j++){
            if(i+j>=job->command_count||job->command[i+j].word[0]!=v[0]||
               job->command[i+j].word[15]!=v[15]||job->command[i+j].word[11]!=v[11]||job->command[i+j].word[14]!=v[14]||
               job->command[i+j].word[2]!=job->command[i].word[2]){
                result=J250_RENDER_INVALID;goto fail;
            }
        }
        i+=2;
    }
    for (i = 0; i < job->reference_count; ++i) {
        result = j250_rm_acquire(manager, owner, job->references[i]);
        if (result != J250_RENDER_OK) goto fail;
        ++acquired;
    }
    return J250_RENDER_OK;
fail:
    for (i = 0; i < acquired; ++i) (void)j250_rm_release(manager, job->references[i]);
    memset(job, 0, sizeof(*job));
    return result;
}

void j250_release_job(struct j250_resource_manager *manager, struct j250_render_job *job)
{
    uint32_t i;
    if (!manager || !job) return;
    for (i = 0; i < job->reference_count; ++i)
        (void)j250_rm_release(manager, job->references[i]);
    memset(job, 0, sizeof(*job));
}

int j250_sched_submit(struct j250_render_scheduler *s, uint32_t owner, uint32_t context, uint32_t fence,
                      const void *wire, size_t bytes)
{
    struct j250_render_job *job;
    uint32_t slot;
    int result;
    if (!s || !s->manager || !owner || !context || !fence || !wire ||
        bytes < J250_RENDER_BATCH_HEADER_BYTES) return J250_RENDER_INVALID;
    if (s->state == J250_SCHED_FAULTED) return J250_RENDER_FAULTED;
    if (s->state != J250_SCHED_RUNNING) return J250_RENDER_NOT_READY;
    if (s->count == J250_RENDER_QUEUE_DEPTH) return J250_RENDER_QUEUE_FULL;
    if (s->has_submitted && (!((uint32_t)(fence - s->last_submitted)) ||
        (uint32_t)(fence - s->last_submitted) > 0x7fffffffu)) return J250_RENDER_INVALID;
    slot = (s->head + s->count) % J250_RENDER_QUEUE_DEPTH;
    job = &s->queue[slot];
    result = j250_prepare_job(s->manager, owner, context, wire, bytes, job);
    if (result != J250_RENDER_OK) return result;
    job->fence = fence; job->epoch = s->epoch;
    s->last_submitted = fence; s->has_submitted = 1u; ++s->count;
    return J250_RENDER_OK;
}

int j250_sched_begin(struct j250_render_scheduler *s, const struct j250_render_job **job)
{
    if (job) *job = NULL;
    if (!s || !job) return J250_RENDER_INVALID;
    if (s->state == J250_SCHED_FAULTED) return J250_RENDER_FAULTED;
    if (s->state != J250_SCHED_RUNNING || !s->count) return J250_RENDER_NOT_READY;
    if (s->active) return J250_RENDER_BUSY;
    s->active = 1u;
    *job = &s->queue[s->head];
    return J250_RENDER_OK;
}

int j250_sched_complete(struct j250_render_scheduler *s, uint32_t epoch,
                        uint32_t fence, int backend_result)
{
    struct j250_render_job *job;
    uint32_t i;
    if (!s || !s->manager) return J250_RENDER_INVALID;
    if (!s->active || !s->count || epoch != s->epoch ||
        fence != s->queue[s->head].fence) return J250_RENDER_STALE_COMPLETION;
    if (s->state == J250_SCHED_FAULTED) return J250_RENDER_FAULTED;
    if (s->state != J250_SCHED_RUNNING) return J250_RENDER_NOT_READY;
    if (backend_result != J250_RENDER_OK) {
        s->state = J250_SCHED_FAULTED;
        s->fault_reason = (uint32_t)backend_result;
        return J250_RENDER_FAULTED;
    }
    job = &s->queue[s->head];
    for (i = 0; i < job->reference_count; ++i) {
        const struct j250_render_resource *r;
        if (j250_rm_lookup_retained(s->manager, job->references[i], &r) != J250_RENDER_OK) {
            s->state = J250_SCHED_FAULTED; s->fault_reason = (uint32_t)J250_RENDER_STALE_HANDLE;
            return J250_RENDER_FAULTED;
        }
    }
    for (i = 0; i < job->reference_count; ++i) (void)j250_rm_release(s->manager, job->references[i]);
    s->last_completed = fence;
    memset(job, 0, sizeof(*job));
    s->head = (s->head + 1u) % J250_RENDER_QUEUE_DEPTH;
    --s->count; s->active = 0u;
    if (s->preempt_requested) {
        s->preempt_requested = 0u;
        s->preempt_completed = s->preempt_tag;
        s->state = J250_SCHED_PAUSED;
    }
    return J250_RENDER_OK;
}

int j250_sched_request_preempt(struct j250_render_scheduler *s, uint32_t tag)
{
    if (!s || !tag) return J250_RENDER_INVALID;
    if (s->state != J250_SCHED_RUNNING) return J250_RENDER_NOT_READY;
    if (s->preempt_requested) return J250_RENDER_BUSY;
    s->preempt_tag = tag;
    if (s->active) s->preempt_requested = 1u;
    else { s->preempt_completed = tag; s->state = J250_SCHED_PAUSED; }
    return J250_RENDER_OK;
}

int j250_sched_resume(struct j250_render_scheduler *s, uint32_t tag)
{
    if (!s || !tag) return J250_RENDER_INVALID;
    if (s->state != J250_SCHED_PAUSED || s->preempt_completed != tag)
        return J250_RENDER_NOT_READY;
    s->preempt_completed = 0u; s->preempt_tag = 0u; s->state = J250_SCHED_RUNNING;
    return J250_RENDER_OK;
}

int j250_sched_fault(struct j250_render_scheduler *s, uint32_t reason)
{
    if (!s || !reason) return J250_RENDER_INVALID;
    if (s->state == J250_SCHED_STOPPED || s->state == J250_SCHED_RESETTING)
        return J250_RENDER_NOT_READY;
    s->state = J250_SCHED_FAULTED; s->fault_reason = reason;
    return J250_RENDER_OK;
}

int j250_sched_reset_begin(struct j250_render_scheduler *s)
{
    if (!s || !s->manager) return J250_RENDER_INVALID;
    if (s->state == J250_SCHED_STOPPED) return J250_RENDER_NOT_READY;
    s->state = J250_SCHED_RESETTING;
    return J250_RENDER_OK;
}

int j250_sched_reset_after_halt(struct j250_render_scheduler *s, int quiesced,
                               struct j250_render_abort_report *report)
{
    _Static_assert(J250_RENDER_QUEUE_DEPTH*J250_RENDER_MAX_JOB_REFS<=UINT16_MAX,"reset counts fit");
    uint16_t *counts;
    uint32_t i, j, slot;
    int exhausted;
    if (!s || !s->manager || !report) return J250_RENDER_INVALID;
    if (s->state != J250_SCHED_RESETTING) return J250_RENDER_NOT_READY;
    if (!quiesced) return J250_RENDER_NEEDS_QUIESCE;
    counts = s->manager->reset_counts;
    memset(counts, 0, sizeof(s->manager->reset_counts));
    /* Validate all release obligations before mutating even the first one. */
    for (i = 0; i < s->count; ++i) {
        const struct j250_render_job *job = &s->queue[(s->head + i) % J250_RENDER_QUEUE_DEPTH];
        for (j = 0; j < job->reference_count; ++j) {
            if (resource_index(s->manager, job->references[j], &slot) != J250_RENDER_OK)
                return J250_RENDER_STALE_HANDLE;
            ++counts[slot];
        }
    }
    for (i = 0; i < J250_RENDER_MAX_RESOURCES; ++i)
        if (counts[i] > s->manager->resource[i].references) return J250_RENDER_STALE_HANDLE;
    memset(report, 0, sizeof(*report));
    report->count = s->count; report->previous_epoch = s->epoch;
    report->last_completed = s->last_completed;
    for (i = 0; i < s->count; ++i) {
        struct j250_render_job *job = &s->queue[(s->head + i) % J250_RENDER_QUEUE_DEPTH];
        report->fences[i] = job->fence; report->contexts[i] = job->context_id;
        for (j = 0; j < job->reference_count; ++j)
            (void)j250_rm_release(s->manager, job->references[j]);
        memset(job, 0, sizeof(*job));
    }
    exhausted = s->epoch == UINT32_MAX;
    if (!exhausted) ++s->epoch;
    report->new_epoch = s->epoch;
    s->head = 0u; s->count = 0u; s->active = 0u;
    s->preempt_requested = 0u; s->preempt_tag = 0u; s->preempt_completed = 0u;
    s->state = exhausted ? J250_SCHED_STOPPED : J250_SCHED_PAUSED;
    return exhausted ? J250_RENDER_EXHAUSTED : J250_RENDER_OK;
}

int j250_sched_restart(struct j250_render_scheduler *s)
{
    if (!s || !s->manager) return J250_RENDER_INVALID;
    if (s->state != J250_SCHED_PAUSED || s->preempt_requested || s->preempt_completed ||
        s->count || s->active) return J250_RENDER_NOT_READY;
    s->fault_reason = 0u; s->state = J250_SCHED_RUNNING;
    return J250_RENDER_OK;
}
