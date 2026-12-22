/* SPDX-License-Identifier: BSD-2-Clause */
#include "j250_vm.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "table_memory.h"
#include <string.h>

struct model {
    unsigned halted,publishes,fail_publish,deny_page,halt_calls,lose_halt_at;
    uint32_t root;
};
static unsigned checks;
#define CHECK(x) do { ++checks; if(!(x)) { fprintf(stderr,"failed line %d: %s\n",__LINE__,#x); abort(); } } while(0)
static int halted(void *p)
{
    struct model *m=p;++m->halt_calls;
    return m->halted && (!m->lose_halt_at||m->halt_calls<m->lose_halt_at);
}
static int authorize(void *p,uint32_t token,uint32_t physical,uint32_t access)
{
    struct model *m=p;
    return token==7u && physical>=0x80000000u && physical<0x90000000u &&
        physical!=m->deny_page && (access==1u||access==3u);
}
static int publish_root(void *p,const void *cpu,size_t bytes,uint32_t root)
{
    struct model *m=p;CHECK(cpu!=NULL);CHECK(bytes==J250_VM_TABLE_BYTES);
    ++m->publishes;if(m->fail_publish) return -1;m->root=root;return 0;
}
static int authorize_dummy(void *p,uint32_t physical)
{ (void)p;return physical==0x8ff00000u; }
static void setup(struct j250_vm *v,struct model *m,void *tables,uint32_t *owners)
{
    struct j250_vm_ops ops={m,halted,authorize,publish_root,authorize_dummy};
    struct j250_vm_config c={0};
    memset(v,0,sizeof(*v));memset(m,0,sizeof(*m));m->halted=1;
    c.tables_cpu=tables;c.tables_physical=0x81000000u;c.tables_bytes=J250_VM_TABLE_BYTES;
    c.owners_cpu=owners;c.owner_entries=J250_VM_PAGES;
    c.fixed_count=2;
    c.fixed[0]=(struct j250_vm_fixed){0xd8810000u,0xd8810000u,0x007f0000u,1u};
    c.fixed[1]=(struct j250_vm_fixed){0xa8500000u,0xa8500000u,0x001fb000u,3u};
    CHECK(j250_vm_build(v,&ops,&c)==0);CHECK(v->state==J250_VM_BUILT);
    CHECK(m->publishes==0);
}
/* Independent raw little-endian descriptor walker: it does not call the VM's
 * table helper/lookup implementation and checks every attribute independently. */
static int oracle(const void *storage,uint32_t physical,uint32_t root,uint32_t va,
                  uint32_t *pa,uint32_t *perm)
{
    const uint8_t *bytes=storage;
    uint32_t base=root;
    const unsigned index[3]={va>>30,(va>>21)&511u,(va>>12)&511u};
    for(unsigned level=0;level!=3;++level) {
        uint64_t value=0;
        CHECK(base>=physical);CHECK((base-physical)+4096u<=J250_VM_TABLE_BYTES);
        for(unsigned b=0;b!=8;++b) value|=(uint64_t)bytes[base-physical+index[level]*8u+b]<<(8u*b);
        if(value==0)return 0;
        CHECK((value>>32)==0);
        CHECK((value&3u)==3u);
        if(level<2) {CHECK((value&0xfffu)==3u);base=(uint32_t)value&0xfffff000u;}
        else {
            CHECK((value&0xfffu)==0xc43u||(value&0xfffu)==0xcc3u);
            *pa=((uint32_t)value&0xfffff000u)|(va&4095u);
            *perm=(value&128u)?1u:3u;return 1;
        }
    }
    return 0;
}
int main(void)
{
    struct j250_vm v;struct model m;
    void *tables=table_alloc(J250_VM_TABLE_BYTES);
    uint32_t *owners=calloc(J250_VM_PAGES,sizeof(*owners));
    uint32_t *pages=malloc(J250_VM_PAGES*sizeof(*pages));
    void *saved=malloc(J250_VM_TABLE_BYTES);
    uint32_t pa,permission;
    CHECK(tables&&owners&&pages&&saved);
    setup(&v,&m,tables,owners);
    /* Initial address space: only exact fixed pages, no permissive aperture. */
    for(uint32_t page=0;page<0x100000u;++page) {
        uint32_t va=page<<12;int expected=(va>=0xd8810000u&&va<0xd9000000u)||
            (va>=0xa8500000u&&va<0xa86fb000u);
        int found=oracle(tables,v.config.tables_physical,v.root_physical,va,&pa,&permission);
        CHECK(found==expected);
        if(found) {CHECK(pa==va);CHECK(permission==(va>=0xd8810000u?1u:3u));}
    }
    /* A 2048x2048 RGBA texture needs 16MiB (4096 pages), larger than old arena. */
    for(uint32_t i=0;i<4096u;++i) pages[i]=0x84000000u+i*4096u;
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,4096u,7u,3u)==0);
    CHECK(v.mapped_pages==4096u);CHECK(m.publishes==0);
    for(uint32_t i=0;i<J250_VM_PAGES;++i) {
        uint32_t va=J250_VM_BASE+i*4096u;
        int found=oracle(tables,v.config.tables_physical,v.root_physical,va,&pa,&permission);
        CHECK(found==(i<4096u));if(found){CHECK(pa==pages[i]);CHECK(permission==3u);}
    }
    CHECK(j250_vm_activate(&v)==0);CHECK(v.state==J250_VM_ACTIVE);CHECK(m.root==v.root_physical);
    CHECK(j250_vm_lookup(&v,J250_VM_BASE+0xabc,&pa,&permission)==0);
    CHECK(pa==pages[0]+0xabc);CHECK(permission==3);
    memcpy(saved,tables,J250_VM_TABLE_BYTES);
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,1u,7u,1u)==J250_VM_COLLISION);
    CHECK(memcmp(saved,tables,J250_VM_TABLE_BYTES)==0);
    CHECK(j250_vm_unmap(&v,J250_VM_BASE,4096u,8u)==J250_VM_OWNERSHIP);
    CHECK(memcmp(saved,tables,J250_VM_TABLE_BYTES)==0);
    CHECK(j250_vm_unmap(&v,J250_VM_BASE,4096u,7u)==0);CHECK(v.mapped_pages==0);
    CHECK(j250_vm_lookup(&v,J250_VM_BASE,&pa,&permission)==J250_VM_NO_MAPPING);
    /* Read-only descriptors, upper aperture edge and noncontiguous pages. */
    pages[0]=0x88000000u;pages[1]=0x82001000u;
    CHECK(j250_vm_map(&v,J250_VM_BASE+J250_VM_BYTES-8192u,pages,2u,7u,1u)==0);
    CHECK(j250_vm_lookup(&v,J250_VM_BASE+J250_VM_BYTES-1u,&pa,&permission)==0);
    CHECK(pa==pages[1]+4095u&&permission==1u);
    CHECK(j250_vm_unmap(&v,J250_VM_BASE+J250_VM_BYTES-8192u,2u,7u)==0);
    /* Every invalid request must leave all table bytes and owners unchanged. */
    memcpy(saved,tables,J250_VM_TABLE_BYTES);
    CHECK(j250_vm_map(&v,J250_VM_BASE+1,pages,1,7,3)==J250_VM_INVALID);
    CHECK(j250_vm_map(&v,0xfffff000u,pages,2,7,3)==J250_VM_INVALID);
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,0,7,3)==J250_VM_INVALID);
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,J250_VM_PAGES+1,7,3)==J250_VM_INVALID);
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,1,0,3)==J250_VM_INVALID);
    CHECK(j250_vm_map(&v,J250_VM_BASE,NULL,1,7,3)==J250_VM_INVALID);
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,1,7,2)==J250_VM_INVALID);
    pages[1]=0x88000001u;
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==J250_VM_OWNERSHIP);
    pages[1]=v.config.tables_physical;
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==J250_VM_OWNERSHIP);
    pages[1]=0xd8810000u;
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==J250_VM_OWNERSHIP);
    pages[1]=0x82001000u;m.deny_page=pages[1];
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==J250_VM_OWNERSHIP);m.deny_page=0;
    CHECK(memcmp(saved,tables,J250_VM_TABLE_BYTES)==0);
    for(uint32_t i=0;i<J250_VM_PAGES;++i)CHECK(owners[i]==0);
    /* Lost halt before mutation rejects safely. Lost halt after mutation poisons. */
    m.halted=0;CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==J250_VM_NOT_HALTED);
    CHECK(memcmp(saved,tables,J250_VM_TABLE_BYTES)==0);m.halted=1;
    m.lose_halt_at=m.halt_calls+2;
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==J250_VM_NOT_HALTED);
    CHECK(memcmp(saved,tables,J250_VM_TABLE_BYTES)==0);m.lose_halt_at=0;
    m.lose_halt_at=m.halt_calls+3;
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==J250_VM_NOT_HALTED);
    CHECK(v.state==J250_VM_POISONED);m.lose_halt_at=0;
    CHECK(j250_vm_unmap(&v,J250_VM_BASE,2,7)==J250_VM_STATE);
    CHECK(j250_vm_block(&v)==0);CHECK(v.state==J250_VM_BLOCKED);
    CHECK(j250_vm_unmap(&v,J250_VM_BASE,2,7)==0);
    /* A failed root publish cannot be hidden by rolling back software tables. */
    CHECK(j250_vm_activate(&v)==0);m.fail_publish=1;
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==J250_VM_SYNC_FAILED);
    CHECK(v.state==J250_VM_POISONED);CHECK(v.mapped_pages==2);
    CHECK(j250_vm_block(&v)==J250_VM_SYNC_FAILED);
    m.fail_publish=0;CHECK(j250_vm_block(&v)==0);CHECK(m.root==v.blocked_root_physical);
    for(uint32_t i=0;i<4096u;++i)CHECK(((uint8_t *)tables)[i]==0);
    CHECK(j250_vm_unmap(&v,J250_VM_BASE,2,7)==0);
    /* Full 128MiB noncontiguous aperture allocation and release. */
    for(uint32_t i=0;i<J250_VM_PAGES;++i) pages[i]=0x82000000u+((i*8191u)%J250_VM_PAGES)*4096u;
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,J250_VM_PAGES,7,3)==0);
    for(uint32_t i=0;i<J250_VM_PAGES;++i) {
        CHECK(j250_vm_lookup(&v,J250_VM_BASE+i*4096u,&pa,&permission)==0);
        CHECK(pa==pages[i]&&permission==3);
    }
    CHECK(j250_vm_unmap(&v,J250_VM_BASE,J250_VM_PAGES,7)==0);
    CHECK(v.mapped_pages==0);
    /* VidMm's DummyPage remains mapped after release, then is replaced by
     * a later allocation without retaining the old resource's physical page. */
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,3)==0);
    CHECK(j250_vm_unmap_to_dummy(&v,J250_VM_BASE,2,7,0)==J250_VM_INVALID);
    CHECK(j250_vm_unmap_to_dummy(&v,J250_VM_BASE,2,7,0x8ff01000u)==J250_VM_OWNERSHIP);
    CHECK(v.mapped_pages==2);
    CHECK(j250_vm_unmap_to_dummy(&v,J250_VM_BASE,2,7,0x8ff00000u)==0);
    CHECK(v.mapped_pages==0);
    CHECK(j250_vm_lookup(&v,J250_VM_BASE+4096+7,&pa,&permission)==0);
    CHECK(pa==0x8ff00007u&&permission==3);
    CHECK(owners[0]==J250_VM_DUMMY_OWNER&&owners[1]==J250_VM_DUMMY_OWNER);
    CHECK(j250_vm_unmap(&v,J250_VM_BASE,2,7)==J250_VM_OWNERSHIP);
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,J250_VM_DUMMY_OWNER,3)==J250_VM_INVALID);
    CHECK(j250_vm_map(&v,J250_VM_BASE,pages,2,7,1)==0);
    CHECK(v.mapped_pages==2&&owners[0]==7&&owners[1]==7);
    CHECK(j250_vm_unmap_to_dummy(&v,J250_VM_BASE,2,7,0x8ff00000u)==0);
    CHECK(j250_vm_activate(&v)==0);
    CHECK(j250_vm_clear_dummies(&v)==J250_VM_STATE);
    CHECK(j250_vm_block(&v)==0);
    m.halted=0;CHECK(j250_vm_clear_dummies(&v)==J250_VM_NOT_HALTED);m.halted=1;
    CHECK(j250_vm_clear_dummies(&v)==0);
    CHECK(owners[0]==0&&owners[1]==0);
    CHECK(j250_vm_lookup(&v,J250_VM_BASE,&pa,&permission)==J250_VM_NO_MAPPING);
    /* A copied configuration is never a substitute for an EMPTY VM state. */
    CHECK(j250_vm_build(&v,&v.io,&v.config)==J250_VM_STATE);
    free(saved);free(pages);free(owners);table_free(tables);
    printf("vm tests passed: %u checks; exhaustive 1048576-page initial-map oracle; no hardware MMIO\n",checks);
    return 0;
}
