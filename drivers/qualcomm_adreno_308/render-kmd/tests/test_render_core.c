/* SPDX-License-Identifier: MIT */
#include "j250_render_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { ++checks; if (!(x)) { \
    fprintf(stderr, "check failed %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)
#define OK(x) CHECK((x) == J250_RENDER_OK)

static struct j250_resource_manager manager, before_manager;
static struct j250_render_scheduler scheduler, before_scheduler;
static uint8_t wire[32u + 64u * J250_RENDER_MAX_COMMANDS + 8u];
static uint32_t random_state = 0x835a9127u;

static uint32_t next_random(void)
{
    uint32_t n = random_state;
    n ^= n << 13; n ^= n >> 17; n ^= n << 5;
    random_state = n;
    return n;
}
static void put32(uint8_t *p, uint32_t n)
{
    p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8);
    p[2] = (uint8_t)(n >> 16); p[3] = (uint8_t)(n >> 24);
}
static void encode(uint8_t *p, const uint32_t *v, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; ++i) put32(p + 4u * i, v[i]);
}
static void fixture(uint32_t bytes)
{
    OK(j250_rm_init(&manager, bytes, 4096u));
    OK(j250_sched_init(&scheduler, &manager));
}
static uint32_t buffer(uint32_t owner, uint32_t bytes, uint32_t bind)
{
    uint32_t desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER,
                        J250_RENDER_FORMAT_RAW, 0u, 0u, 0u, 0u, 0u, 0u};
    uint8_t data[65];
    uint32_t handle = 0u;
    desc[8] = bind; desc[9] = bytes;
    encode(data + 1u, desc, 16u);
    OK(j250_rm_create(&manager, owner, data + 1u, 64u, &handle));
    CHECK(handle != 0u);
    return handle;
}
static uint32_t texture(uint32_t owner, uint32_t width, uint32_t height,
                        uint32_t levels, uint32_t array_size, uint32_t format)
{
    uint32_t desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_TEXTURE2D,
                        0u, 0u, 0u, 0u, 0u, 3u};
    uint8_t data[64];
    uint32_t handle;
    desc[3] = format; desc[4] = width; desc[5] = height;
    desc[6] = levels; desc[7] = array_size;
    encode(data, desc, 16u);
    OK(j250_rm_create(&manager, owner, data, 64u, &handle));
    return handle;
}
static void batch(uint32_t context, uint32_t count)
{
    uint32_t h[8] = {J250_RENDER_BATCH_MAGIC, J250_RENDER_ABI_VERSION,
                    32u + count * 64u, count, context, 0u, 0u, 0u};
    memset(wire, 0, sizeof(wire));
    encode(wire + 1u, h, 8u);
}
static void command(uint32_t index, const uint32_t *words)
{
    encode(wire + 1u + 32u + index * 64u, words, 16u);
}
static int submit(uint32_t owner, uint32_t context, uint32_t fence, uint32_t count)
{
    return j250_sched_submit(&scheduler, owner, context, fence,
                             wire + 1u, 32u + count * 64u);
}
static void finish(void)
{
    const struct j250_render_job *job;
    OK(j250_sched_begin(&scheduler, &job));
    OK(j250_sched_complete(&scheduler, job->epoch, job->fence, J250_RENDER_OK));
}

static void test_resources(void)
{
    const struct j250_render_resource *r;
    uint32_t a, b, c, stale, desc[16] = {64u,J250_RENDER_ABI_VERSION,1u,0u,0u,0u,0u,0u,3u,1u};
    uint8_t bytes[64];
    CHECK(j250_rm_init(NULL, 4096u, 4096u) == J250_RENDER_INVALID);
    CHECK(j250_rm_init(&manager, 4097u, 4096u) == J250_RENDER_INVALID);
    CHECK(j250_rm_init(&manager, 4096u, 2047u) == J250_RENDER_INVALID);
    fixture(0x08000000u);
    a = buffer(7u, 1u, 3u); b = buffer(7u, 4097u, 3u);
    OK(j250_rm_lookup(&manager, 7u, a, &r));
    CHECK(r->segment_offset == 0u && r->allocation_bytes == 4096u && r->sub[0].bytes == 1u);
    OK(j250_rm_lookup(&manager, 7u, b, &r));
    CHECK(r->segment_offset == 4096u && r->allocation_bytes == 8192u);
    CHECK(j250_rm_lookup(&manager, 8u, a, &r) == J250_RENDER_ACCESS_DENIED);
    CHECK(j250_rm_destroy(&manager, 8u, a) == J250_RENDER_ACCESS_DENIED);
    CHECK(j250_rm_release(&manager, a) == J250_RENDER_INVALID);
    OK(j250_rm_destroy(&manager, 7u, a));
    stale = a; a = buffer(7u, 1u, 3u);
    CHECK(a != stale);
    CHECK(j250_rm_lookup(&manager, 7u, stale, &r) == J250_RENDER_STALE_HANDLE);
    OK(j250_rm_lookup(&manager, 7u, a, &r)); CHECK(r->segment_offset == 0u);
    OK(j250_rm_acquire(&manager, 7u, a));
    OK(j250_rm_destroy(&manager, 7u, a));
    CHECK(j250_rm_lookup(&manager, 7u, a, &r) == J250_RENDER_STALE_HANDLE);
    OK(j250_rm_lookup_retained(&manager, a, &r)); CHECK(r->state == J250_RESOURCE_ZOMBIE);
    c = buffer(7u, 4096u, 3u);
    OK(j250_rm_lookup(&manager, 7u, c, &r)); CHECK(r->segment_offset == 12288u);
    OK(j250_rm_release(&manager, a));
    CHECK(j250_rm_lookup_retained(&manager, a, &r) == J250_RENDER_STALE_HANDLE);
    a = buffer(7u, 1u, 3u);
    OK(j250_rm_lookup(&manager, 7u, a, &r)); CHECK(r->segment_offset == 0u);
    before_manager = manager;
    desc[10] = 1u; encode(bytes, desc, 16u);
    CHECK(j250_rm_create(&manager, 7u, bytes, sizeof(bytes), &a) == J250_RENDER_INVALID);
    CHECK(a == 0u && !memcmp(&manager, &before_manager, sizeof(manager)));
    desc[10] = 0u; desc[1] = 0x00020000u; encode(bytes, desc, 16u);
    CHECK(j250_rm_create(&manager, 7u, bytes, sizeof(bytes), &a) == J250_RENDER_INVALID);
    desc[1] = J250_RENDER_ABI_VERSION; desc[9] = UINT32_MAX; encode(bytes, desc, 16u);
    CHECK(j250_rm_create(&manager, 7u, bytes, sizeof(bytes), &a) == J250_RENDER_NO_MEMORY);
    OK(j250_rm_init(&manager, 0xfffff000u, 4096u));
    CHECK(j250_rm_create(&manager, 7u, bytes, sizeof(bytes), &a) == J250_RENDER_NO_MEMORY);
}

static void test_textures(void)
{
    const struct j250_render_resource *r;
    uint32_t a, i, desc[16] = {64u,J250_RENDER_ABI_VERSION,2u,1u,8u,8u,5u,1u,3u};
    uint8_t bytes[64];
    fixture(0x08000000u);
    a = texture(1u, 2048u, 2048u, 1u, 1u, J250_RENDER_FORMAT_BGRA8);
    OK(j250_rm_lookup(&manager, 1u, a, &r));
    CHECK(r->allocation_bytes == 16777216u && r->sub[0].row_pitch == 8192u);
    a = texture(1u, 17u, 9u, 5u, 6u, J250_RENDER_FORMAT_BGRA8);
    OK(j250_rm_lookup(&manager, 1u, a, &r));
    CHECK(r->subresource_count == 30u);
    for (i = 0; i < 30u; ++i) {
        uint32_t mip = i % 5u, width = 17u >> mip, height = 9u >> mip;
        uint32_t pitch;
        if (!width) width = 1u;
        if (!height) height = 1u;
        pitch = ((width * 4u + 127u) / 128u) * 128u;
        CHECK(r->sub[i].width == width && r->sub[i].height == height);
        CHECK(r->sub[i].row_pitch == pitch && r->sub[i].bytes == pitch * height);
        CHECK((r->sub[i].offset & 127u) == 0u);
        if (i) CHECK(r->sub[i].offset >= r->sub[i-1u].offset + r->sub[i-1u].bytes);
    }
    encode(bytes, desc, 16u);
    CHECK(j250_rm_create(&manager, 1u, bytes, sizeof(bytes), &a) == J250_RENDER_INVALID);
    desc[6] = 1u; desc[4] = UINT32_MAX; encode(bytes, desc, 16u);
    CHECK(j250_rm_create(&manager, 1u, bytes, sizeof(bytes), &a) == J250_RENDER_INVALID);
    desc[4] = 8u; desc[8] = J250_RENDER_BIND_DEPTH_STENCIL; encode(bytes, desc, 16u);
    CHECK(j250_rm_create(&manager, 1u, bytes, sizeof(bytes), &a) == J250_RENDER_INVALID);
    desc[3] = J250_RENDER_FORMAT_D24S8; desc[8] = J250_RENDER_BIND_RENDER_TARGET;
    encode(bytes, desc, 16u);
    CHECK(j250_rm_create(&manager, 1u, bytes, sizeof(bytes), &a) == J250_RENDER_INVALID);
}

/* Real submitted vertex groups exercise the same format and pitch checks as
 * the experimental miniport. No GPU execution is implied. */
static void test_desktop_vertices(void)
{
    uint32_t formats[]={J250_RENDER_FORMAT_BGRA8,J250_RENDER_FORMAT_RGBA8,J250_RENDER_FORMAT_BGRX8};
    uint32_t widths[]={17u,993u,4096u};
    for(uint32_t m=0;m<3u;m++)for(uint32_t i=0;i<3u;i++)for(uint32_t j=0;j<3u;j++){
        uint32_t desc[16]={64u,J250_RENDER_ABI_VERSION,J250_RENDER_TEXTURE2D,formats[i],widths[m],9u,1u,1u,
            J250_RENDER_BIND_RENDER_TARGET|J250_RENDER_BIND_SHADER_RESOURCE};
        uint8_t bytes[64];uint32_t dst,src;
        uint32_t w[16]={J250_RENDER_TEXTURE_VERTEX,64u,0u,0u,0u,0u,0x3f800000u,
             0x3f800000u,0x3f800000u,0x3f800000u,0x3f800000u};
        const struct j250_render_resource *r;
        fixture(0x01000000u);encode(bytes,desc,16u);
        OK(j250_rm_create(&manager,1u,bytes,64u,&dst));desc[3]=formats[j];encode(bytes,desc,16u);
        OK(j250_rm_create(&manager,1u,bytes,64u,&src));
        OK(j250_rm_lookup(&manager,1u,dst,&r));CHECK(r->sub[0].row_pitch==((widths[m]*4u+127u)&~127u));
        w[2]=dst;w[11]=src;batch(1u,3u);
        for(uint32_t k=0;k<3u;k++)command(k,w);
        OK(submit(1u,1u,1u,3u));finish();
        put32(wire+1u+4u,0x00010000u);CHECK(submit(1u,1u,2u,3u)==J250_RENDER_INVALID);
        put32(wire+1u+4u,0x00010001u);CHECK(submit(1u,1u,2u,3u)==J250_RENDER_INVALID);
        batch(1u,3u);w[11]=dst;for(uint32_t k=0;k<3u;k++)command(k,w);
        CHECK(submit(1u,1u,2u,3u)==J250_RENDER_INVALID);
        OK(j250_rm_lookup(&manager,1u,dst,&r));CHECK(r->references==0u);
    }
}

static void test_slots_and_generation(void)
{
    const struct j250_render_resource *r;
    uint32_t i, handles[J250_RENDER_MAX_RESOURCES], a;
    uint32_t desc[16] = {64u,J250_RENDER_ABI_VERSION,1u,0u,0u,0u,0u,0u,3u,1u};
    uint8_t data[64];
    fixture(J250_RENDER_MAX_RESOURCES * 4096u);
    for (i = 0; i < J250_RENDER_MAX_RESOURCES; ++i) handles[i] = buffer(1u, 1u, 3u);
    OK(j250_rm_acquire(&manager, 1u, handles[J250_RENDER_MAX_RESOURCES-1u]));
    CHECK(manager.resource[J250_RENDER_MAX_RESOURCES-1u].references == 1u);
    encode(data, desc, 16u);
    CHECK(j250_rm_create(&manager, 1u, data, 64u, &a) == J250_RENDER_NO_MEMORY);
    OK(j250_rm_destroy(&manager, 1u, handles[10]));
    a = buffer(1u, 1u, 3u); CHECK(a != handles[10]);
    OK(j250_rm_lookup(&manager, 1u, a, &r)); CHECK(r->segment_offset == 10u * 4096u);
    fixture(0x00100000u);
    manager.resource[0].generation = (UINT32_MAX >> J250_RENDER_SLOT_BITS) - 1u;
    a = buffer(1u, 1u, 3u); CHECK(a == ((UINT32_MAX ^ J250_RENDER_MAX_RESOURCES) | 1u));
    OK(j250_rm_destroy(&manager, 1u, a)); CHECK(manager.resource[0].state == J250_RESOURCE_RETIRED);
    a = buffer(1u, 1u, 3u); CHECK((a & J250_RENDER_MAX_RESOURCES) == 2u);
    manager.resource[1].references = UINT32_MAX;
    CHECK(j250_rm_acquire(&manager, 1u, a) == J250_RENDER_EXHAUSTED);
    manager.resource[1].references = 0u;
    /* VidMm may page one of these out. Each must still fit individually. */
    fixture(4096u);
    manager.external_placement=1;
    a=buffer(1u,4096u,3u);
    handles[0]=buffer(1u,4096u,3u);
    OK(j250_rm_lookup(&manager,1u,a,&r));
    CHECK(r->segment_offset==UINT32_MAX && manager.live_pages==2);
    desc[9]=4097;
    encode(data,desc,16u);
    CHECK(j250_rm_create(&manager,1u,data,64u,&i)==J250_RENDER_NO_MEMORY);
    OK(j250_rm_acquire(&manager,1u,a));
    OK(j250_rm_destroy(&manager,1u,a));
    CHECK(manager.live_pages==2);
    OK(j250_rm_release(&manager,a));
    OK(j250_rm_destroy(&manager,1u,handles[0]));
    CHECK(!manager.live_pages&&!manager.live_count);
}

static void test_batch_and_lifetimes(void)
{
    const struct j250_render_resource *r;
    const struct j250_render_job *job;
    uint32_t a, b, w[16] = {J250_RENDER_COPY_BUFFER,64u,0u,0u,0u,0u,256u};
    fixture(0x00100000u);
    a = buffer(11u, 4096u, 3u); b = buffer(11u, 4096u, 3u);
    w[2] = a; w[3] = b; batch(71u, 2u); command(0u,w); command(1u,w);
    OK(submit(11u,71u,1u,2u));
    OK(j250_rm_lookup(&manager,11u,a,&r)); CHECK(r->references == 1u);
    memset(wire,0xff,sizeof(wire));
    OK(j250_sched_begin(&scheduler,&job));
    CHECK(job->owner_id == 11u && job->context_id == 71u && job->command_count == 2u);
    CHECK(job->command[0].word[6] == 256u && job->reference_count == 2u);
    CHECK(j250_sched_begin(&scheduler,&job) == J250_RENDER_BUSY);
    CHECK(j250_sched_complete(&scheduler,1u,2u,J250_RENDER_OK) == J250_RENDER_STALE_COMPLETION);
    OK(j250_rm_destroy(&manager,11u,a));
    OK(j250_rm_lookup_retained(&manager,a,&r)); CHECK(r->state == J250_RESOURCE_ZOMBIE);
    batch(72u,1u); command(0u,w);
    CHECK(submit(11u,72u,2u,1u) == J250_RENDER_STALE_HANDLE);
    OK(j250_sched_complete(&scheduler,1u,1u,J250_RENDER_OK));
    CHECK(j250_rm_lookup_retained(&manager,a,&r) == J250_RENDER_STALE_HANDLE);
    OK(j250_rm_lookup(&manager,11u,b,&r)); CHECK(!r->references);
    a = buffer(11u,4096u,3u); w[2] = a;
    batch(72u,1u); command(0u,w); OK(submit(11u,72u,2u,1u)); finish();
    batch(72u,1u); command(0u,w);
    CHECK(submit(12u,72u,3u,1u) == J250_RENDER_ACCESS_DENIED);
    CHECK(submit(11u,73u,3u,1u) == J250_RENDER_INVALID);
}

static void test_invalid_commands(void)
{
    uint32_t a,b,t,u,v,i,w[16]={J250_RENDER_COPY_BUFFER,64u,0u,0u,0u,0u,64u};
    fixture(0x01000000u); a=buffer(1u,4096u,3u); b=buffer(1u,4096u,3u);
    w[2]=a; w[3]=b;
    for(i=7u;i<16u;++i) {
        w[i]=1u; batch(1u,1u); command(0u,w);
        CHECK(submit(1u,1u,1u,1u)==J250_RENDER_INVALID); w[i]=0u;
    }
    batch(1u,2u); command(0u,w); w[0]=0xeeeeu; command(1u,w);
    before_manager=manager; before_scheduler=scheduler;
    CHECK(submit(1u,1u,1u,2u)==J250_RENDER_UNSUPPORTED);
    CHECK(!memcmp(&manager,&before_manager,sizeof(manager)));
    CHECK(!memcmp(&scheduler,&before_scheduler,sizeof(scheduler)));
    w[0]=J250_RENDER_COPY_BUFFER; w[4]=UINT32_MAX; batch(1u,1u); command(0u,w);
    CHECK(submit(1u,1u,1u,1u)==J250_RENDER_INVALID);
    w[4]=0u; w[6]=UINT32_MAX; command(0u,w); CHECK(submit(1u,1u,1u,1u)==J250_RENDER_INVALID);
    w[6]=64u; w[3]=a; command(0u,w); CHECK(submit(1u,1u,1u,1u)==J250_RENDER_OVERLAP);
    w[5]=64u; command(0u,w); OK(submit(1u,1u,1u,1u)); finish();
    memset(w,0,sizeof(w)); w[0]=J250_RENDER_FILL_BUFFER;w[1]=64u;w[2]=a;w[3]=1u;w[4]=4u;
    batch(1u,1u);command(0u,w);CHECK(submit(1u,1u,2u,1u)==J250_RENDER_INVALID);
    w[3]=0u;w[4]=0u;command(0u,w);CHECK(submit(1u,1u,2u,1u)==J250_RENDER_INVALID);
    w[4]=4096u;command(0u,w);OK(submit(1u,1u,2u,1u));finish();
    t=texture(1u,32u,32u,2u,1u,J250_RENDER_FORMAT_BGRA8);
    u=texture(1u,32u,32u,1u,1u,J250_RENDER_FORMAT_BGRA8);
    v=texture(1u,32u,32u,1u,1u,J250_RENDER_FORMAT_RGBA8);
    memset(w,0,sizeof(w));w[0]=J250_RENDER_COPY_TEXTURE2D;w[1]=64u;w[2]=t;w[3]=u;w[10]=32u;w[11]=32u;
    batch(1u,1u);command(0u,w);OK(submit(1u,1u,3u,1u));finish();
    w[3]=v;command(0u,w);CHECK(submit(1u,1u,4u,1u)==J250_RENDER_INVALID);
    w[3]=u;w[4]=2u;command(0u,w);CHECK(submit(1u,1u,4u,1u)==J250_RENDER_INVALID);
    w[4]=0u;w[6]=UINT32_MAX;command(0u,w);CHECK(submit(1u,1u,4u,1u)==J250_RENDER_INVALID);
    w[6]=0u;w[3]=t;command(0u,w);CHECK(submit(1u,1u,4u,1u)==J250_RENDER_OVERLAP);
    w[5]=1u;w[10]=16u;w[11]=16u;command(0u,w);OK(submit(1u,1u,4u,1u));finish();
    w[5]=0u;w[8]=16u;command(0u,w);OK(submit(1u,1u,5u,1u));finish();
    memset(w,0,sizeof(w));w[0]=J250_RENDER_CLEAR_TEXTURE2D;w[1]=64u;w[2]=t;w[3]=1u;w[6]=16u;w[7]=16u;w[8]=0x12345678u;
    command(0u,w);OK(submit(1u,1u,6u,1u));finish();
    w[6]=17u;command(0u,w);CHECK(submit(1u,1u,7u,1u)==J250_RENDER_INVALID);
    v=texture(1u,32u,32u,1u,1u,J250_RENDER_FORMAT_R16);
    w[2]=v;w[3]=0u;w[6]=16u;command(0u,w);CHECK(submit(1u,1u,7u,1u)==J250_RENDER_UNSUPPORTED);
}

static void test_queue_and_fences(void)
{
    const struct j250_render_resource *r;
    uint32_t a,i,w[16]={J250_RENDER_FILL_BUFFER,64u,0u,0u,4u,0xffu};
    fixture(0x00100000u);a=buffer(1u,4096u,3u);w[2]=a;batch(1u,1u);command(0u,w);
    CHECK(submit(1u,1u,0u,1u)==J250_RENDER_INVALID);
    OK(submit(1u,1u,0xfffffffeu,1u));
    OK(submit(1u,1u,0xffffffffu,1u));
    OK(submit(1u,1u,1u,1u));
    CHECK(submit(1u,1u,0xfffffffeu,1u)==J250_RENDER_INVALID);
    CHECK(submit(1u,1u,1u,1u)==J250_RENDER_INVALID);
    CHECK(submit(1u,1u,0x80000001u,1u)==J250_RENDER_INVALID);
    for(i=2u;i<=14u;++i)OK(submit(1u,1u,i,1u));
    CHECK(scheduler.count==16u);
    OK(j250_rm_lookup(&manager,1u,a,&r));CHECK(r->references==16u);
    before_scheduler=scheduler;
    CHECK(submit(1u,1u,15u,1u)==J250_RENDER_QUEUE_FULL);
    CHECK(!memcmp(&scheduler,&before_scheduler,sizeof(scheduler)));
    for(i=0u;i<16u;++i)finish();
    CHECK(scheduler.last_completed==14u && scheduler.count==0u);
    OK(submit(1u,1u,15u,1u));finish();
    OK(j250_rm_lookup(&manager,1u,a,&r));CHECK(r->references==0u);
}

static void test_preempt_and_reset(void)
{
    uint32_t a,old_epoch,w[16]={J250_RENDER_FILL_BUFFER,64u,0u,0u,4u,0xffu};
    const struct j250_render_resource *r;
    const struct j250_render_job *job;
    struct j250_render_abort_report report;
    fixture(0x00100000u);a=buffer(1u,4096u,3u);w[2]=a;batch(1u,1u);command(0u,w);
    OK(j250_sched_request_preempt(&scheduler,31u));
    CHECK(scheduler.preempt_completed==31u && scheduler.state==J250_SCHED_PAUSED);
    CHECK(j250_sched_resume(&scheduler,32u)==J250_RENDER_NOT_READY);
    OK(j250_sched_resume(&scheduler,31u));
    OK(submit(1u,1u,1u,1u));OK(submit(1u,1u,2u,1u));
    OK(j250_sched_begin(&scheduler,&job));
    OK(j250_sched_request_preempt(&scheduler,44u));
    CHECK(scheduler.preempt_completed==0u);
    CHECK(j250_sched_request_preempt(&scheduler,45u)==J250_RENDER_BUSY);
    OK(j250_sched_complete(&scheduler,job->epoch,job->fence,J250_RENDER_OK));
    CHECK(scheduler.preempt_completed==44u && scheduler.count==1u);
    CHECK(j250_sched_begin(&scheduler,&job)==J250_RENDER_NOT_READY);
    OK(j250_sched_resume(&scheduler,44u));
    OK(j250_sched_begin(&scheduler,&job));old_epoch=job->epoch;
    CHECK(j250_sched_complete(&scheduler,old_epoch,job->fence,-123)==J250_RENDER_FAULTED);
    CHECK(scheduler.last_completed==1u && scheduler.count==1u);
    OK(j250_rm_destroy(&manager,1u,a));
    OK(j250_rm_lookup_retained(&manager,a,&r));CHECK(r->references==1u);
    CHECK(j250_sched_complete(&scheduler,old_epoch,2u,J250_RENDER_OK)==J250_RENDER_FAULTED);
    OK(j250_sched_reset_begin(&scheduler));before_scheduler=scheduler;before_manager=manager;
    CHECK(j250_sched_reset_after_halt(&scheduler,0,&report)==J250_RENDER_NEEDS_QUIESCE);
    CHECK(!memcmp(&scheduler,&before_scheduler,sizeof(scheduler)));
    CHECK(!memcmp(&manager,&before_manager,sizeof(manager)));
    OK(j250_sched_reset_after_halt(&scheduler,1,&report));
    CHECK(report.count==1u && report.fences[0]==2u && report.contexts[0]==1u);
    CHECK(report.last_completed==1u && report.previous_epoch==old_epoch && report.new_epoch==old_epoch+1u);
    CHECK(scheduler.last_completed==1u && manager.live_count==0u);
    OK(j250_sched_restart(&scheduler));
    a=buffer(1u,4096u,3u);w[2]=a;batch(1u,1u);command(0u,w);OK(submit(1u,1u,3u,1u));
    OK(j250_sched_begin(&scheduler,&job));
    CHECK(j250_sched_complete(&scheduler,old_epoch,3u,J250_RENDER_OK)==J250_RENDER_STALE_COMPLETION);
    OK(j250_sched_complete(&scheduler,job->epoch,job->fence,J250_RENDER_OK));
    scheduler.epoch=UINT32_MAX;
    OK(j250_sched_reset_begin(&scheduler));
    CHECK(j250_sched_reset_after_halt(&scheduler,1,&report)==J250_RENDER_EXHAUSTED);
    CHECK(scheduler.state==J250_SCHED_STOPPED);
    CHECK(j250_sched_restart(&scheduler)==J250_RENDER_NOT_READY);
}

static void test_wire_mutations(void)
{
    uint32_t a,b,i,fence=1u,w[16]={J250_RENDER_COPY_BUFFER,64u,0u,0u,0u,0u,256u};
    fixture(0x00100000u);a=buffer(5u,4096u,3u);b=buffer(5u,4096u,3u);w[2]=a;w[3]=b;
    for(i=0u;i<20000u;++i) {
        uint32_t index,value;
        int result;
        batch(9u,1u);command(0u,w);
        index=next_random()%24u; value=next_random();
        put32(wire+1u+index*4u,value);
        before_manager=manager; before_scheduler=scheduler;
        result=submit(5u,9u,fence,1u);
        if(result==J250_RENDER_OK) {++fence;finish();}
        else {
            CHECK(!memcmp(&manager,&before_manager,sizeof(manager)));
            CHECK(!memcmp(&scheduler,&before_scheduler,sizeof(scheduler)));
        }
    }
    batch(9u,1u);command(0u,w);
    for(i=0u;i<96u;++i)
        CHECK(j250_sched_submit(&scheduler,5u,9u,fence,wire+1u,i)==J250_RENDER_INVALID);
    CHECK(j250_sched_submit(&scheduler,5u,9u,fence,wire+1u,97u)==J250_RENDER_INVALID);
}

struct allocation_model { uint32_t handle,pages,offset,refs,dead; };
static void test_allocator_oracle(void)
{
    struct allocation_model model[J250_RENDER_MAX_RESOURCES]={0};
    uint8_t used[512]={0};
    uint32_t iteration;
    fixture(512u*4096u);
    for(iteration=0u;iteration<12000u;++iteration) {
        uint32_t chosen=next_random()%J250_RENDER_MAX_RESOURCES;
        struct allocation_model *q=&model[chosen];
        if(!q->handle) {
            uint32_t pages=next_random()%16u+1u,base,j,expected=UINT32_MAX,handle;
            uint32_t desc[16]={64u,J250_RENDER_ABI_VERSION,1u,0u,0u,0u,0u,0u,3u,0u};
            uint8_t encoded[64];
            const struct j250_render_resource *r;
            int result;
            desc[9]=pages*4096u-(next_random()%4096u);encode(encoded,desc,16u);
            for(base=0u;base+pages<=512u;++base) {
                for(j=0u;j<pages;++j)if(used[base+j])break;
                if(j==pages){expected=base;break;}
            }
            result=j250_rm_create(&manager,51u,encoded,64u,&handle);
            if(expected==UINT32_MAX)CHECK(result==J250_RENDER_NO_MEMORY);
            else {
                CHECK(result==J250_RENDER_OK);
                OK(j250_rm_lookup(&manager,51u,handle,&r));
                CHECK(r->segment_offset==expected*4096u && r->allocation_bytes==pages*4096u);
                q->handle=handle;q->pages=pages;q->offset=expected;
                for(j=0u;j<pages;++j)used[expected+j]=1u;
            }
        } else if(!q->dead && (next_random()%3u)==0u) {
            OK(j250_rm_acquire(&manager,51u,q->handle));++q->refs;
        } else if(!q->dead) {
            OK(j250_rm_destroy(&manager,51u,q->handle));q->dead=1u;
        } else if(q->refs) {
            OK(j250_rm_release(&manager,q->handle));--q->refs;
        }
        if(q->handle && q->dead && !q->refs) {
            uint32_t j;
            for(j=0u;j<q->pages;++j){CHECK(used[q->offset+j]);used[q->offset+j]=0u;}
            memset(q,0,sizeof(*q));
        }
        {
            uint32_t j,count=0u;
            for(j=0u;j<J250_RENDER_MAX_RESOURCES;++j)if(model[j].handle)++count;
            CHECK(manager.live_count==count);
        }
    }
}

static void test_fl93_formats(void)
{
    uint32_t formats[] = {
        J250_RENDER_FORMAT_A8, J250_RENDER_FORMAT_R8, J250_RENDER_FORMAT_B5G6R5, J250_RENDER_FORMAT_B5G5R5A1,
        J250_RENDER_FORMAT_BGRA8_SRGB, J250_RENDER_FORMAT_RGBA8_SRGB,
        J250_RENDER_FORMAT_R16G16F, J250_RENDER_FORMAT_R16G16B16A16F,
        J250_RENDER_FORMAT_BC1, J250_RENDER_FORMAT_BC2, J250_RENDER_FORMAT_BC3
    };
    uint32_t i, h;
    uint8_t bytes[64];
    const struct j250_render_resource *r;
    fixture(0x00400000u);
    for (i = 0; i < (uint32_t)(sizeof(formats)/sizeof(formats[0])); ++i) {
        uint32_t desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_TEXTURE2D, formats[i],
                             16u, 16u, 3u, 1u, J250_RENDER_BIND_SHADER_RESOURCE, 0u};
        encode(bytes, desc, 16u);
        OK(j250_rm_create(&manager, 1u, bytes, 64u, &h));
        OK(j250_rm_lookup(&manager, 1u, h, &r));
        CHECK(r->subresource_count == 3u);
        OK(j250_rm_destroy(&manager, 1u, h));
    }
    /* BC formats reject RENDER_TARGET and DEPTH_STENCIL; D16 accepts DEPTH_STENCIL */
    {
        uint32_t desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_TEXTURE2D, J250_RENDER_FORMAT_BC1,
                             16u, 16u, 1u, 1u, J250_RENDER_BIND_RENDER_TARGET, 0u};
        encode(bytes, desc, 16u);
        CHECK(j250_rm_create(&manager, 1u, bytes, 64u, &h) == J250_RENDER_INVALID);
        desc[3] = J250_RENDER_FORMAT_D16;
        desc[8] = J250_RENDER_BIND_DEPTH_STENCIL;
        encode(bytes, desc, 16u);
        OK(j250_rm_create(&manager, 1u, bytes, 64u, &h));
        OK(j250_rm_destroy(&manager, 1u, h));
    }
}

int main(void)
{
    test_resources();test_textures();test_desktop_vertices();test_slots_and_generation();
    test_batch_and_lifetimes();test_invalid_commands();test_queue_and_fences();
    test_preempt_and_reset();test_wire_mutations();test_allocator_oracle();
    test_fl93_formats();
    printf("{\"status\":\"PASS\",\"assertions\":%u,\"test_groups\":11,"
           "\"wire_mutations\":20000,\"allocator_oracle_steps\":12000,"
           "\"gpu_or_windows_execution\":false}\n",checks);
    return 0;
}
