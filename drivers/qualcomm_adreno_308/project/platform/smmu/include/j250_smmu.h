/* SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 J250F graphics port contributors.
 * Original, bounded ARM SMMUv2 / ARMv7 long-descriptor implementation.
 */
#ifndef J250_SMMU_H
#define J250_SMMU_H
#include <stdint.h>
#include <stddef.h>
#include "adreno308_gpu_handoff.h"

#define J250_SMMU_PAGE_BYTES 4096u
#define J250_SMMU_MAX_TIMEOUT_US 500000u
#define J250_SMMU_ASID 1u

enum j250_smmu_result {
    J250_SMMU_OK = 0, J250_SMMU_INVALID = -1,
    J250_SMMU_UNSUPPORTED = -2, J250_SMMU_ROUTE = -3,
    J250_SMMU_NOT_QUIESCED = -4, J250_SMMU_TIMEOUT = -5,
    J250_SMMU_READBACK = -6, J250_SMMU_TRANSLATION = -7,
    J250_SMMU_BAD_STATE = -8
};
enum j250_smmu_state {
    J250_SMMU_EMPTY = 0, J250_SMMU_BUILT = 1,
    J250_SMMU_ATTACHED = 2, J250_SMMU_BLOCKED = 3,
    J250_SMMU_POISONED = 4
};
struct j250_smmu_ops {
    void *context;
    /* Byte offsets from the CPU SMMU base 0x01f00000, never GPU +0xa000. */
    uint32_t (*read32)(void *, uint32_t offset);
    void (*write32)(void *, uint32_t offset, uint32_t value);
    void (*barrier)(void *); /* full-system DSB, orders memory and devices */
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *, uint32_t microseconds);
    /* Clean all modified table bytes to PoC, then DSB. For a genuinely
     * uncached table mapping, a DSB is sufficient. Never omit ordering. */
    void (*sync_tables)(void *, const void *tables, size_t bytes);
    /* Nonzero only while ME is halted AND all VBIF DMA clients acknowledge
     * halt (or equivalent platform reset). Caller holds that state and its
     * adapter serialization lock throughout attach/detach. */
    int (*gpu_quiesced)(void *);
};
struct j250_smmu_config {
    void *tables_cpu;             /* page-aligned, nonpaged CPU mapping */
    uint32_t tables_physical;     /* must be J250_GPU_ARENA_BASE */
    size_t tables_bytes;          /* must be J250_GPU_TABLE_BYTES */
    uint32_t framebuffer_physical;
    uint32_t framebuffer_bytes;   /* exact validated active 540x960 surface */
    uint32_t secure_restore_confirmed; /* trusted JGPU restore(18,0) success */
};
struct j250_smmu_fault {
    uint32_t fsr, far_low, far_high, syndrome, global_fsr;
};
struct j250_smmu {
    uint32_t readback_values[10];
    struct j250_smmu_ops io;
    struct j250_smmu_config config;
    enum j250_smmu_state state;
    uint32_t root_physical, blocked_root_physical;
    uint32_t table_pages, mapped_pages;
    uint32_t idr0, idr1, idr2, cbar, cba2r, cr0;
    uint32_t stream_groups[2], stream_smr[2], stream_s2cr[2];
    uint32_t last_register, last_value, translation_probes;
    int last_error;
};

/* Initialize *s to zero before first use. No MMIO or dynamic allocation.
 * Writes only the 64 KiB table reservation.
 * First 4 KiB is a permanently empty root. The reservation itself is never
 * GPU-mapped. The remainder of the arena and the active framebuffer have
 * exactly one 4 KiB-granular identity mapping, normal noncacheable, RW.
 * The final framebuffer page necessarily includes its allocation padding. */
int j250_smmu_build(struct j250_smmu *, const struct j250_smmu_ops *,
                    const struct j250_smmu_config *);
/* Read-only check of hardware layout and secure routing of SIDs 0 and 1.
 * Never programs CR0, SMR, S2CR, CBAR, CBA2R, ACTLR or any other bank. */
int j250_smmu_probe(struct j250_smmu *);
/* Caller MUST quiesce GPU first, including on an error path. Attach verifies
 * routing, configures CB0 while halted, publishes an empty root first, then
 * the restricted mapping. Hardware translation probes run only if IDR0
 * advertises them; MMU-500 normally does not implement ATS operations.
 * Finite timeout
 * AND finite polling count apply even when now_us stops advancing.
 * Any error forbids CP start; POISONED additionally requires retaining the
 * table backing and held DMA halt until platform reset/power-off is proven. */
int j250_smmu_attach(struct j250_smmu *, uint32_t timeout_us);
/* Only after GPU quiescence. Publishes empty root, invalidates and verifies
 * translations. Keeps SCTLR.M=1: detach must never enable DMA bypass. */
int j250_smmu_detach(struct j250_smmu *, uint32_t timeout_us);
/* Read CB0 and global nonsecure fault status without clearing either.
 * Return value is their bitwise OR, for a nonzero fault predicate; use the
 * optional record to distinguish the two. Clocks and MMIO must remain held. */
uint32_t j250_smmu_fault_status(struct j250_smmu *, struct j250_smmu_fault *);
/* Diagnostic software walk of the intended restricted table, not a DMA API.
 * Returns OK for an identity-mapped page, TRANSLATION for an unmapped page. */
int j250_smmu_lookup(const struct j250_smmu *, uint32_t virtual_address,
                     uint32_t *physical_address);

#endif
