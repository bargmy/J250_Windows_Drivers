/* SPDX-License-Identifier: MIT
 * Portable resource and scheduler core. No Windows or MMIO dependencies.
 * Caller MUST serialize every operation on a manager/scheduler pair.
 */
#ifndef J250_RENDER_CORE_H
#define J250_RENDER_CORE_H
#include <stddef.h>
#include <stdint.h>
#include "j250_render_wire.h"

#ifdef J250_WP81_RENDER
/* The phone UMD exposes single-slice textures. Store one mip chain instead
 * of reserving six faces even for every vertex and index buffer. */
#define J250_RENDER_SLOT_BITS 13u
#define J250_RESOURCE_LAYOUT_COUNT J250_RENDER_MAX_LEVELS
#else
#define J250_RENDER_SLOT_BITS 11u
#define J250_RESOURCE_LAYOUT_COUNT J250_RENDER_MAX_SUBRESOURCES
#endif
#define J250_RENDER_MAX_RESOURCES ((1u << J250_RENDER_SLOT_BITS) - 1u)
#define J250_RENDER_MAX_ALLOCATION_BATCH 512u
#define J250_RENDER_QUEUE_DEPTH 16u
#define J250_RENDER_MAX_JOB_REFS 128u
#define J250_RENDER_PAGE_BYTES 4096u

enum j250_render_result {
    J250_RENDER_OK = 0, J250_RENDER_INVALID = -1,
    J250_RENDER_NO_MEMORY = -2, J250_RENDER_STALE_HANDLE = -3,
    J250_RENDER_ACCESS_DENIED = -4, J250_RENDER_BUSY = -5,
    J250_RENDER_QUEUE_FULL = -6, J250_RENDER_NOT_READY = -7,
    J250_RENDER_FAULTED = -8, J250_RENDER_OVERLAP = -9,
    J250_RENDER_UNSUPPORTED = -10, J250_RENDER_STALE_COMPLETION = -11,
    J250_RENDER_NEEDS_QUIESCE = -12, J250_RENDER_EXHAUSTED = -13
};
enum j250_resource_state {
    J250_RESOURCE_FREE = 0, J250_RESOURCE_LIVE = 1,
    J250_RESOURCE_ZOMBIE = 2, J250_RESOURCE_RETIRED = 3
};
struct j250_render_subresource {
    uint32_t offset, bytes, row_pitch, width, height;
};
struct j250_render_resource {
    uint32_t state, generation, owner, references;
    uint32_t segment_offset, allocation_bytes, subresource_count, reserved;
    struct j250_render_resource_desc desc;
    struct j250_render_subresource sub[J250_RESOURCE_LAYOUT_COUNT];
};
struct j250_resource_manager {
    uint32_t capacity_bytes, max_dimension, live_count, external_placement;
    uint32_t live_pages, next_slot;
    /* Reset runs under the manager lock. Keep the per-slot reference tally
     * off the small ARM kernel stack as the table grows. */
    uint16_t reset_counts[J250_RENDER_MAX_RESOURCES];
    struct j250_render_resource resource[J250_RENDER_MAX_RESOURCES];
};
enum j250_scheduler_state {
    J250_SCHED_RUNNING = 1, J250_SCHED_PAUSED = 2,
    J250_SCHED_FAULTED = 3, J250_SCHED_RESETTING = 4,
    J250_SCHED_STOPPED = 5
};
struct j250_render_job {
#ifdef J250_WP81_TIMING
    uint32_t drain_tag, upload_bytes;
#endif
    uint32_t owner_id, context_id, fence, epoch, command_count;
    uint32_t reference_count, references[J250_RENDER_MAX_JOB_REFS];
    struct j250_render_command command[J250_RENDER_MAX_COMMANDS];
    uint32_t has_custom_state, custom_target_w, custom_target_h, custom_vb_bytes, custom_clip;
    uint32_t custom_has_attrs, custom_prim_type, custom_index_size, custom_ib_bytes, custom_index_offset;
};
struct j250_render_scheduler {
    struct j250_resource_manager *manager;
    uint32_t state, epoch, head, count;
    uint32_t active, last_submitted, last_completed, has_submitted;
    uint32_t preempt_requested, preempt_tag, preempt_completed, fault_reason;
    struct j250_render_job queue[J250_RENDER_QUEUE_DEPTH];
};
struct j250_render_abort_report {
    uint32_t count, previous_epoch, new_epoch, last_completed;
    uint32_t fences[J250_RENDER_QUEUE_DEPTH], contexts[J250_RENDER_QUEUE_DEPTH];
};

int j250_rm_init(struct j250_resource_manager *, uint32_t capacity_bytes,
                 uint32_t max_dimension);
int j250_rm_create(struct j250_resource_manager *, uint32_t owner,
                   const void *wire_desc, size_t wire_bytes, uint32_t *handle);
int j250_rm_destroy(struct j250_resource_manager *, uint32_t owner, uint32_t handle);
int j250_rm_lookup(const struct j250_resource_manager *, uint32_t owner,
                   uint32_t handle, const struct j250_render_resource **);
/* Immutable retained-job lookup accepts a destroy-pending resource. */
int j250_rm_lookup_retained(const struct j250_resource_manager *, uint32_t handle,
                            const struct j250_render_resource **);
int j250_rm_acquire(struct j250_resource_manager *, uint32_t owner, uint32_t handle);
int j250_rm_release(struct j250_resource_manager *, uint32_t handle);

/* PASSIVE preparation can reserve a validated immutable job before an OS
 * scheduler's irrevocable DISPATCH_LEVEL submission. On success, each distinct
 * reference is retained until release_job. Caller supplies unused storage and
 * serializes the manager. No queue/fence is published by this operation. */
int j250_prepare_job(struct j250_resource_manager *, uint32_t owner_id,
                     uint32_t context_id, const void *wire_batch, size_t wire_bytes,
                     struct j250_render_job *);
void j250_release_job(struct j250_resource_manager *, struct j250_render_job *);

int j250_sched_init(struct j250_render_scheduler *, struct j250_resource_manager *);
/* Copies and validates every wire byte before retaining refs or enqueuing.
 * fence is a trusted scheduler argument, never taken from the UMD buffer.
 */
int j250_sched_submit(struct j250_render_scheduler *, uint32_t owner_id, uint32_t context_id,
                      uint32_t fence, const void *wire_batch, size_t wire_bytes);
int j250_sched_begin(struct j250_render_scheduler *, const struct j250_render_job **);
/* Call only after actual backend completion. An unsuccessful backend result
 * faults the queue and retains all references until reset after proven halt.
 */
int j250_sched_complete(struct j250_render_scheduler *, uint32_t epoch,
                        uint32_t fence, int backend_result);
int j250_sched_request_preempt(struct j250_render_scheduler *, uint32_t tag);
int j250_sched_resume(struct j250_render_scheduler *, uint32_t completed_preempt_tag);
int j250_sched_fault(struct j250_render_scheduler *, uint32_t reason);
int j250_sched_reset_begin(struct j250_render_scheduler *);
/* dma_quiesced must represent a genuine backend halt, not timeout/idle guess.
 * No reference is released and no fence is fabricated if it is zero.
 * Stop/join any CPU worker consuming a returned job before this call as well.
 * A successful reset aborts queued work, advances the epoch, and stays PAUSED.
 */
int j250_sched_reset_after_halt(struct j250_render_scheduler *, int dma_quiesced,
                               struct j250_render_abort_report *);
/* Start again only after hardware reinitialization has actually succeeded. */
int j250_sched_restart(struct j250_render_scheduler *);

#endif
