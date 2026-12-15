/* SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 Adreno Windows port contributors.
 * Bounded ARMv7 LPAE address-space construction for a future VidMm bridge.
 * This module does not register a WDDM driver or access device registers.
 */
#ifndef J250_VM_H
#define J250_VM_H
#include <stddef.h>
#include <stdint.h>

#define J250_VM_PAGE 4096u
#define J250_VM_BASE 0x40000000u
#ifdef J250_WP81_RENDER
/* WP 9651 DirectFlipMemoryRequirement defaults to 200 MiB. Each 2 MiB
 * of GPU virtual aperture needs one L3 table; retain 32 spare tables. */
#define J250_VM_BYTES 0x0d000000u
#define J250_VM_TABLE_PAGES 136u
#else
#define J250_VM_BYTES 0x08000000u
#define J250_VM_TABLE_PAGES 96u
#endif
#define J250_VM_PAGES (J250_VM_BYTES/J250_VM_PAGE)
#define J250_VM_TABLE_BYTES (J250_VM_TABLE_PAGES*J250_VM_PAGE)
#define J250_VM_MAX_FIXED 8u
#define J250_VM_READ 1u
#define J250_VM_WRITE 2u
#define J250_VM_DUMMY_OWNER UINT32_MAX

enum j250_vm_result {
    J250_VM_OK=0, J250_VM_INVALID=-1, J250_VM_STATE=-2,
    J250_VM_OWNERSHIP=-3, J250_VM_COLLISION=-4, J250_VM_NOT_HALTED=-5,
    J250_VM_SYNC_FAILED=-6, J250_VM_NO_MAPPING=-7, J250_VM_CORRUPT=-8
};
enum j250_vm_state {
    J250_VM_EMPTY=0, J250_VM_BUILT=1, J250_VM_ACTIVE=2,
    J250_VM_BLOCKED=3, J250_VM_POISONED=4
};
struct j250_vm_fixed {
    uint32_t virtual_base, physical_base, bytes, access;
};
struct j250_vm_ops {
    void *context;
    /* True only with the command processor AND every DMA client halted.
     * The adapter lock must keep that condition stable throughout the call. */
    int (*quiesced)(void *);
    /* Validate a pinned OS-owned page against the allocation token and access.
     * This callback must never trust a UMD-supplied physical address. */
    int (*authorize_page)(void *, uint32_t allocation_token,
                          uint32_t physical_page, uint32_t access);
    /* Clean table stores to PoC, DSB, publish the requested TTBR under halt,
     * invalidate/sync TLBs with bounded waits, and verify hardware readback.
     * Return zero only after all steps succeed. Failure poisons the VM: all
     * table/allocation backing and the hardware halt must then be retained.
     * The permanently empty root is used for block(). Never disable SMMU.M.
     * This is an integration boundary, NOT an implemented MMIO routine. */
    int (*publish_root)(void *, const void *tables_cpu, size_t table_bytes,
                        uint32_t root_physical);
    /* Optional: validate the OS-supplied VidMm DummyPage. It is independently
     * owned/pinned; it is not an allocation page supplied by an application. */
    int (*authorize_dummy)(void *, uint32_t physical_page);
};
struct j250_vm_config {
    void *tables_cpu; /* page-aligned nonpaged kernel-only table mapping */
    uint32_t tables_physical; /* physically contiguous, below 4 GiB */
    size_t tables_bytes; /* exactly J250_VM_TABLE_BYTES */
    uint32_t *owners_cpu; /* J250_VM_PAGES entries, kernel-only, not GPU-mapped */
    size_t owner_entries;
    struct j250_vm_fixed fixed[J250_VM_MAX_FIXED];
    uint32_t fixed_count;
};
struct j250_vm {
    struct j250_vm_ops io;
    struct j250_vm_config config;
    enum j250_vm_state state;
    uint32_t table_pages, mapped_pages, root_physical, blocked_root_physical;
};

/* Callers serialize every operation and own all supplied storage. Page vectors
 * must be immutable, captured kernel memory; never pass a live user pointer.
 * Build creates an INACTIVE address space and does not publish it to hardware.
 * Fixed mappings are trusted driver controls; user mappings may not alias them
 * or the page tables. MMU walks use MAIR index0 = Normal noncacheable, as in the
 * existing A306A context. Only page descriptors are emitted, not block maps. */
int j250_vm_build(struct j250_vm *, const struct j250_vm_ops *,
                  const struct j250_vm_config *);
int j250_vm_activate(struct j250_vm *);
int j250_vm_block(struct j250_vm *);
int j250_vm_map(struct j250_vm *, uint32_t virtual_base,
                const uint32_t *physical_pages, uint32_t count,
                uint32_t allocation_token, uint32_t access);
int j250_vm_unmap(struct j250_vm *, uint32_t virtual_base,
                  uint32_t count, uint32_t allocation_token);
/* VidMm UnmapApertureSegment must replace released pages with its trusted
 * DummyPage. The dummy stays pinned outside the released resource lifetime.
 * Future maps may replace those leaves. UINT32_MAX is reserved as metadata
 * sentinel and is never accepted as an allocation_token. */
int j250_vm_unmap_to_dummy(struct j250_vm *,uint32_t virtual_base,uint32_t count,
                           uint32_t allocation_token,uint32_t dummy_physical);
/* Clear all dummy leaves only in an unpublished/blocked address space, under
 * halt. This allows independently held DummyPage pins to be released without
 * leaving stale leaves that a later activate could republish. */
int j250_vm_clear_dummies(struct j250_vm *);
/* Intended software table state only; does not prove live DMA translations. */
int j250_vm_check_rw(struct j250_vm *,uint32_t,const uint32_t *,uint32_t);
int j250_vm_lookup(const struct j250_vm *, uint32_t virtual_address,
                   uint32_t *physical_address, uint32_t *access);
#endif
