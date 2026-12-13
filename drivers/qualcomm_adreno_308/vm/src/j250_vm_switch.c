/* SPDX-License-Identifier: BSD-2-Clause
 * Root switching for the already prepared MSM8917 SMMUv2 CB0. Register/format
 * constants match the uploaded .38.17 SMMU code, including TCR2 readback0x60.
 */
#include "j250_vm_switch.h"
#define CB 0x8000u
#define SCTLR (CB+0x000u)
#define TCR2 (CB+0x010u)
#define TTBR0_LO (CB+0x020u)
#define TTBR0_HI (CB+0x024u)
#define TTBR1_LO (CB+0x028u)
#define TTBR1_HI (CB+0x02cu)
#define TCR (CB+0x030u)
#define MAIR0 (CB+0x038u)
#define MAIR1 (CB+0x03cu)
#define TLBIALL (CB+0x618u)
#define TLBSYNC (CB+0x7f0u)
#define TLBSTATUS (CB+0x7f4u)

static uint32_t rd(struct j250_vm_switch *s,uint32_t off)
{
    s->last_register=off;s->last_value=s->io.read32(s->io.context,off);
    return s->last_value;
}
static int context_valid(struct j250_vm_switch *s)
{
    uint32_t tcr2;
    if((rd(s,SCTLR)&0x1f9u)!=(0x1027u&0x1f9u)||rd(s,TCR)!=0x80800000u)
        return 0;
    tcr2=rd(s,TCR2);
    return (tcr2==0||tcr2==0x60u)&&rd(s,TTBR1_LO)==0&&rd(s,TTBR1_HI)==0&&
        rd(s,MAIR0)==0x44u&&rd(s,MAIR1)==0;
}
static int install(struct j250_vm_switch *s,uint32_t root,uint64_t start,uint32_t *remaining)
{
    s->io.write32(s->io.context,TTBR0_HI,1u<<16);
    s->io.write32(s->io.context,TTBR0_LO,root);
    s->io.barrier(s->io.context);
    s->io.write32(s->io.context,TLBIALL,0);
    s->io.barrier(s->io.context);
    s->io.write32(s->io.context,TLBSYNC,0);
    s->io.barrier(s->io.context);
    for(;;) {
        uint32_t status=rd(s,TLBSTATUS);
        if(status==0) break;
        if(status>1u||!*remaining||
           s->io.now_us(s->io.context)-start>=s->timeout_us) return J250_VM_SYNC_FAILED;
        --*remaining;s->io.delay_us(s->io.context,1);
    }
    s->io.barrier(s->io.context);
    if(rd(s,TTBR0_LO)!=root||rd(s,TTBR0_HI)!=(1u<<16)||!context_valid(s)||
       !s->io.quiesced(s->io.context)) return J250_VM_SYNC_FAILED;
    s->root_physical=root;return 0;
}
int j250_vm_switch_init(struct j250_vm_switch *s,const struct j250_vm_switch_ops *ops,
                        const void *tables,uint32_t physical,uint32_t bytes,uint32_t timeout)
{
    struct j250_vm_switch_ops saved;
    if(!s||!ops||!ops->read32||!ops->write32||!ops->barrier||!ops->clean_tables||
       !ops->now_us||!ops->delay_us||!ops->quiesced||!ops->route_valid||
       !tables||((uintptr_t)tables&4095u)||!physical||(physical&4095u)||
       bytes!=J250_VM_TABLE_BYTES||(uint64_t)physical+bytes>0x100000000ull||
       !timeout||timeout>500000u) return J250_VM_INVALID;
    if((uintptr_t)tables>UINTPTR_MAX-bytes||(uintptr_t)s>UINTPTR_MAX-sizeof(*s)||
       ((uintptr_t)s+sizeof(*s)>(uintptr_t)tables && (uintptr_t)tables+bytes>(uintptr_t)s))
        return J250_VM_INVALID;
    if(s->tables_cpu||s->table_bytes||s->tables_physical||s->root_physical||s->poisoned)
        return J250_VM_STATE;
    saved=*ops;*s=(struct j250_vm_switch){0};s->io=saved;
    s->tables_cpu=tables;s->tables_physical=physical;s->table_bytes=bytes;
    s->timeout_us=timeout;return 0;
}
int j250_vm_switch_publish(void *binding,const void *tables,size_t bytes,uint32_t root)
{
    struct j250_vm_switch *s=binding;const uint64_t *empty=tables;
    uint32_t i,remaining;uint64_t start;int r;
    if(!s||!tables||bytes!=J250_VM_TABLE_BYTES||!s->tables_physical||
       !s->io.quiesced||!s->io.route_valid||!s->io.read32||!s->io.write32||
       !s->io.barrier||!s->io.clean_tables||!s->io.now_us||!s->io.delay_us||
       tables!=s->tables_cpu||bytes!=s->table_bytes||
       (root!=s->tables_physical&&root!=s->tables_physical+4096u)) return J250_VM_INVALID;
    if(s->poisoned&&root!=s->tables_physical) return J250_VM_STATE;
    if(!s->io.quiesced(s->io.context)) return J250_VM_NOT_HALTED;
    if(!s->io.route_valid(s->io.context)||!context_valid(s)) return J250_VM_STATE;
    for(i=0;i<512u;++i)if(empty[i])return J250_VM_CORRUPT;
    s->io.clean_tables(s->io.context,tables,bytes);s->io.barrier(s->io.context);
    if(!s->io.quiesced(s->io.context))return J250_VM_NOT_HALTED;
    remaining=s->timeout_us;start=s->io.now_us(s->io.context);s->poisoned=1;
    /* Break-before-make under a retained DMA halt. Never enable bypass. */
    r=install(s,s->tables_physical,start,&remaining);
    if(!r&&root!=s->tables_physical)r=install(s,root,start,&remaining);
    if(!r)s->poisoned=0;
    return r;
}
