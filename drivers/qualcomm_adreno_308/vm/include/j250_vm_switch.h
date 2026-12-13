/* SPDX-License-Identifier: BSD-2-Clause */
#ifndef J250_VM_SWITCH_H
#define J250_VM_SWITCH_H
#include "j250_vm.h"

struct j250_vm_switch_ops {
    void *context;
    uint32_t (*read32)(void *,uint32_t offset);
    void (*write32)(void *,uint32_t offset,uint32_t value);
    void (*barrier)(void *);
    void (*clean_tables)(void *,const void *,size_t);
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *,uint32_t);
    int (*quiesced)(void *);
    /* Revalidate secure restore and SID0/1->CB0 routing under the same lock.
     * Reuse the existing j250_smmu_probe; never reprogram secure routing. */
    int (*route_valid)(void *);
};
struct j250_vm_switch {
    struct j250_vm_switch_ops io;
    const void *tables_cpu;
    uint32_t tables_physical,table_bytes;
    uint32_t timeout_us,root_physical,last_register,last_value,poisoned;
};
/* Initialize the binding object to all-zero before FIRST use. It cannot be
 * reinitialized while bound (including a poisoned binding). Forgetting/zeroing
 * a live binding is not a teardown; table ownership remains with hardware.
 * Bind to ONE kernel-owned contiguous table allocation, never user data.
 * Context format must already have been prepared by the existing SMMU code.
 * This routine performs no MMIO, and does not activate any mapping. */
int j250_vm_switch_init(struct j250_vm_switch *,const struct j250_vm_switch_ops *,
                        const void *tables,uint32_t physical,uint32_t bytes,
                        uint32_t timeout_us);
/* Compatible with j250_vm_ops.publish_root. Checks existing context format,
 * publishes the permanent empty root, invalidates, then switches to the new
 * root and verifies readback. Keeps SCTLR.M set; no route/global writes.
 * Only the bound empty root and active root are accepted. Hardware remains
 * halted. The caller is responsible for subsequent GPU reinitialization/start.
 * A poisoned binding can recover only by verified publication of empty root.
 */
int j250_vm_switch_publish(void *,const void *,size_t,uint32_t root);
#endif
