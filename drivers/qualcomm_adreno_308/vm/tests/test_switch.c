/* SPDX-License-Identifier: BSD-2-Clause */
#include "j250_vm_switch.h"
#include <stdio.h>
#include <stdlib.h>
#include "table_memory.h"
#include <string.h>
static unsigned checks;
#define CHECK(x) do { ++checks;if(!(x)){fprintf(stderr,"switch check line%d: %s\n",__LINE__,#x);abort();}}while(0)
struct hardware {
    uint32_t regs[0x10000u/4u],writes,barriers,cleans,delays,busy;
    uint32_t route,halted,frozen,all_ones,ignore_ttbr,roots[8],root_count;
    uint64_t tick;
};
static uint32_t read32(void *p,uint32_t off)
{
    struct hardware *h=p;CHECK(!(off&3u)&&off<0x10000u);
    if(h->all_ones)return 0xffffffffu;
    if(off==0x87f4u)return h->busy?1u:0u;
    return h->regs[off/4];
}
static void write32(void *p,uint32_t off,uint32_t value)
{
    struct hardware *h=p;CHECK(h->halted);CHECK(h->cleans);++h->writes;
    /* Assert absence of global bypass/routing, format, fault-clear writes. */
    CHECK(off==0x8024u||off==0x8020u||off==0x8618u||off==0x87f0u);
    if(off==0x8020u) {
        CHECK(h->root_count<8);h->roots[h->root_count++]=value;
        if(h->ignore_ttbr)return;
    }
    h->regs[off/4]=value;
}
static void barrier(void *p){++((struct hardware *)p)->barriers;}
static void clean(void *p,const void *table,size_t bytes)
{CHECK(table!=NULL);CHECK(bytes==J250_VM_TABLE_BYTES);++((struct hardware *)p)->cleans;}
static uint64_t now(void *p){return ((struct hardware *)p)->tick;}
static void delay(void *p,uint32_t us)
{struct hardware *h=p;++h->delays;if(!h->frozen)h->tick+=us;}
static int quiesced(void *p){return ((struct hardware *)p)->halted!=0;}
static int route(void *p){return ((struct hardware *)p)->route!=0;}
static void setup(struct hardware *h,struct j250_vm_switch *s,void *tables)
{
    struct j250_vm_switch_ops ops={h,read32,write32,barrier,clean,now,delay,quiesced,route};
    /* Each setup models a fresh/reset device, not a live driver rebind. */
    memset(h,0,sizeof(*h));memset(s,0,sizeof(*s));
    memset(tables,0,J250_VM_TABLE_BYTES);h->route=h->halted=1;
    h->regs[0x8000u/4]=0x1027u;h->regs[0x8030u/4]=0x80800000u;
    h->regs[0x8010u/4]=0x60u;h->regs[0x8038u/4]=0x44u;
    CHECK(j250_vm_switch_init(s,&ops,tables,0x81000000u,J250_VM_TABLE_BYTES,7)==0);
}
int main(void)
{
    struct hardware *h=calloc(1,sizeof(*h));struct j250_vm_switch s;
    void *tables=table_alloc(J250_VM_TABLE_BYTES);
    CHECK(h&&tables);setup(h,&s,tables);
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==0);
    CHECK(s.root_physical==0x81001000u&&!s.poisoned);
    CHECK(h->root_count==2&&h->roots[0]==0x81000000u&&h->roots[1]==0x81001000u);
    CHECK(h->regs[0x8000u/4]==0x1027u&&h->regs[0x8024u/4]==0x10000u);
    CHECK(h->cleans==1&&h->writes==8);
    CHECK(j250_vm_switch_init(&s,&s.io,tables,0x81000000u,J250_VM_TABLE_BYTES,7)==J250_VM_STATE);
    CHECK(j250_vm_switch_init((struct j250_vm_switch *)((char *)tables+4096),&s.io,
                             tables,0x81000000u,J250_VM_TABLE_BYTES,7)==J250_VM_INVALID);
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81000000u)==0);
    CHECK(s.root_physical==0x81000000u&&h->root_count==3);
    setup(h,&s,tables);h->halted=0;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_NOT_HALTED);
    CHECK(h->writes==0&&h->cleans==0);
    setup(h,&s,tables);h->route=0;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_STATE);
    CHECK(h->writes==0);
    setup(h,&s,tables);((uint64_t *)tables)[0]=3;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_CORRUPT);
    CHECK(h->writes==0);
    setup(h,&s,tables);
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81002000u)==J250_VM_INVALID);
    CHECK(j250_vm_switch_publish(&s,(char *)tables+4096,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_INVALID);
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES-4096,0x81001000u)==J250_VM_INVALID);
    CHECK(h->writes==0);
    setup(h,&s,tables);h->regs[0x8000u/4]=0;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_STATE);
    CHECK(h->writes==0);
    setup(h,&s,tables);h->regs[0x8010u/4]=0x61;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_STATE);
    CHECK(h->writes==0);
    setup(h,&s,tables);h->regs[0x8010u/4]=0;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==0);
    setup(h,&s,tables);h->all_ones=1;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_STATE);
    CHECK(h->writes==0);
    setup(h,&s,tables);h->ignore_ttbr=1;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_SYNC_FAILED);
    CHECK(s.poisoned&&h->root_count==1);
    CHECK(j250_vm_switch_init(&s,&s.io,tables,0x81000000u,J250_VM_TABLE_BYTES,7)==J250_VM_STATE);
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_STATE);
    h->ignore_ttbr=0;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81000000u)==0);
    CHECK(!s.poisoned&&s.root_physical==0x81000000u);
    setup(h,&s,tables);h->busy=1;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_SYNC_FAILED);
    CHECK(s.poisoned&&h->delays==7&&h->root_count==1);
    setup(h,&s,tables);h->busy=1;h->frozen=1;
    CHECK(j250_vm_switch_publish(&s,tables,J250_VM_TABLE_BYTES,0x81001000u)==J250_VM_SYNC_FAILED);
    CHECK(s.poisoned&&h->delays==7&&h->tick==0);
    memset(&s,0,sizeof(s));
    CHECK(j250_vm_switch_publish(&s,NULL,0,0)==J250_VM_INVALID);
    table_free(tables);free(h);
    printf("SMMU root-switch tests passed: %u checks; MMIO and halt modeled\n",checks);
    return 0;
}
