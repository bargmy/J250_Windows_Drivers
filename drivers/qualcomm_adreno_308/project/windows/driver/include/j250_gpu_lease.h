/* SPDX-License-Identifier: MIT */
#ifndef J250_GPU_LEASE_H
#define J250_GPU_LEASE_H
#include "j250_gpu.h"
#include "j250_smmu.h"
struct J250_DEVICE;
struct J250_WDDM_BACKEND;
typedef struct J250_GPU_LEASE {
    struct J250_WDDM_BACKEND *Backend;
    struct j250_gpu *Core;
    struct j250_smmu *Smmu;
    struct j250_gpu_config SavedConfig;
} J250_GPU_LEASE;
/* Restore only the original fixed display mappings after the backend has
 * detached all pageable render memory. Failed restart keeps the lease until
 * a retry can prove DMA halt. */
static __inline NTSTATUS J250RestoreDisplayEngine(J250_GPU_LEASE *lease,ULONG timeout)
{
    struct j250_gpu *core=lease->Core;
    if(!core || !lease->Smmu || core->submitted || !core->dma_quiesced ||
       core->state!=J250_GPU_QUIESCED || lease->Smmu->state!=J250_SMMU_BLOCKED)
        return STATUS_DEVICE_NOT_READY;
    core->config=lease->SavedConfig;
    if(j250_smmu_attach(lease->Smmu,timeout)!=J250_SMMU_OK)
        return STATUS_DEVICE_HARDWARE_ERROR;
    if(j250_gpu_restart(core,timeout)!=J250_GPU_OK){
        if(j250_gpu_quiesce(core,timeout)==J250_GPU_OK)
            (void)j250_smmu_detach(lease->Smmu,timeout);
        return STATUS_DEVICE_HARDWARE_ERROR;
    }
    return STATUS_SUCCESS;
}
/* Start/stop serialization must exclude all display presents. While leased,
 * the display must take the backend mutex before sharing its fixed mappings.
 * Close requires proof of halt and restoration to the original empty root. */
NTSTATUS J250GpuLease(struct J250_DEVICE *, J250_GPU_LEASE *);
NTSTATUS J250GpuReleaseLease(struct J250_DEVICE *, J250_GPU_LEASE *);
#endif
