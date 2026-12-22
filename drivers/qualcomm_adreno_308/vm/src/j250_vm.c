/* SPDX-License-Identifier: BSD-2-Clause */
#include "j250_vm.h"

#define MASK 0xfffff000u
#define LEAF_RW 0xc43u
#define LEAF_RO 0xcc3u

static int range(uint32_t base,uint32_t bytes)
{ return bytes && !((base|bytes)&4095u) && (uint64_t)base+bytes<=0x100000000ull; }
static int overlap(uint32_t a,uint32_t an,uint32_t b,uint32_t bn)
{ return (uint64_t)a+an>b && (uint64_t)b+bn>a; }
static int access_valid(uint32_t a)
{ return a==J250_VM_READ || a==(J250_VM_READ|J250_VM_WRITE); }
static int host_overlap(const void *a,size_t an,const void *b,size_t bn)
{
    uintptr_t ap=(uintptr_t)a,bp=(uintptr_t)b;
    if(ap>UINTPTR_MAX-an||bp>UINTPTR_MAX-bn) return 1;
    return ap+an>bp && bp+bn>ap;
}
static uint64_t *table(const struct j250_vm *v,uint32_t physical)
{
    uint32_t off;
    if ((physical&4095u)||physical<v->config.tables_physical) return NULL;
    off=physical-v->config.tables_physical;
    if(off/J250_VM_PAGE>=v->table_pages) return NULL;
    return (uint64_t *)((uint8_t *)v->config.tables_cpu+off);
}
static uint32_t allocate_table(struct j250_vm *v)
{
    uint32_t p;
    if(v->table_pages>=J250_VM_TABLE_PAGES) return 0;
    p=v->config.tables_physical+v->table_pages*J250_VM_PAGE;
    ++v->table_pages;
    return p;
}
static uint64_t *leaf(struct j250_vm *v,uint32_t address,int create)
{
    uint64_t *t=table(v,v->root_physical);
    uint32_t shifts[2]={30u,21u},i;
    if(!t) return NULL;
    for(i=0;i<2u;++i) {
        uint32_t n=(address>>shifts[i])&(i?511u:3u),p;
        if(!t[n]&&create) {
            p=allocate_table(v);
            if(!p) return NULL;
            t[n]=(uint64_t)p|3u;
        }
        if((t[n]>>32)||(t[n]&4095u)!=3u) return NULL;
        t=table(v,(uint32_t)t[n]&MASK);
        if(!t) return NULL;
    }
    return &t[(address>>12)&511u];
}
static int publish(struct j250_vm *v,uint32_t root)
{
    if(!v->io.quiesced(v->io.context)) return J250_VM_NOT_HALTED;
    if(v->io.publish_root(v->io.context,v->config.tables_cpu,
                           v->config.tables_bytes,root)!=0 ||
       !v->io.quiesced(v->io.context)) {
        v->state=J250_VM_POISONED;
        return J250_VM_SYNC_FAILED;
    }
    return J250_VM_OK;
}
int j250_vm_build(struct j250_vm *v,const struct j250_vm_ops *ops,
                  const struct j250_vm_config *c)
{
    uint32_t i,j,offset;
    struct j250_vm_ops saved_ops;
    struct j250_vm_config saved_config;
    uint64_t *words;
    if(!v||!ops||!c||!ops->quiesced||!ops->authorize_page||!ops->publish_root||
       !c->tables_cpu||((uintptr_t)c->tables_cpu&4095u)||
       !c->owners_cpu||((uintptr_t)c->owners_cpu&3u)||
       c->owner_entries!=J250_VM_PAGES||c->tables_bytes!=J250_VM_TABLE_BYTES||
       !c->tables_physical||!range(c->tables_physical,J250_VM_TABLE_BYTES)||
       c->fixed_count>J250_VM_MAX_FIXED) return J250_VM_INVALID;
    if(v->state!=J250_VM_EMPTY) return J250_VM_STATE;
    /* Protect the two caller-provided backing stores against self-aliasing. */
    {
        uintptr_t t=(uintptr_t)c->tables_cpu,o=(uintptr_t)c->owners_cpu;
        size_t on=J250_VM_PAGES*sizeof(uint32_t);
        if(t>UINTPTR_MAX-c->tables_bytes||o>UINTPTR_MAX-on||
           (t+c->tables_bytes>o && o+on>t)||
           host_overlap(v,sizeof(*v),c->tables_cpu,c->tables_bytes)||
           host_overlap(v,sizeof(*v),c->owners_cpu,on)) return J250_VM_INVALID;
    }
    for(i=0;i<c->fixed_count;++i) {
        const struct j250_vm_fixed *f=&c->fixed[i];
        if(!range(f->virtual_base,f->bytes)||!range(f->physical_base,f->bytes)||
           !access_valid(f->access)||f->bytes>0x01000000u||
           overlap(f->virtual_base,f->bytes,J250_VM_BASE,J250_VM_BYTES)||
           overlap(f->physical_base,f->bytes,c->tables_physical,J250_VM_TABLE_BYTES))
            return J250_VM_INVALID;
        for(j=0;j<i;++j) if(overlap(f->virtual_base,f->bytes,
                         c->fixed[j].virtual_base,c->fixed[j].bytes)) return J250_VM_COLLISION;
    }
    saved_ops=*ops;saved_config=*c;
    *v=(struct j250_vm){0};v->io=saved_ops;v->config=saved_config;
    words=(uint64_t *)v->config.tables_cpu;
    for(i=0;i<J250_VM_TABLE_BYTES/8u;++i) words[i]=0;
    for(i=0;i<J250_VM_PAGES;++i) v->config.owners_cpu[i]=0;
    v->table_pages=2u;v->blocked_root_physical=v->config.tables_physical;
    v->root_physical=v->config.tables_physical+J250_VM_PAGE;
    /* Reserve all aperture leaves, so subsequent maps cannot partially fail
     * due to table-allocation exhaustion. Fixed regions are bounded too. */
    for(offset=0;offset<J250_VM_BYTES;offset+=0x200000u)
        if(!leaf(v,J250_VM_BASE+offset,1)) goto bad;
    for(i=0;i<v->config.fixed_count;++i) {
        const struct j250_vm_fixed *f=&v->config.fixed[i];
        for(offset=0;offset<f->bytes;offset+=J250_VM_PAGE) {
            uint64_t *p=leaf(v,f->virtual_base+offset,1);
            if(!p||*p) goto bad;
            *p=(uint64_t)(f->physical_base+offset)|
                ((f->access&J250_VM_WRITE)?LEAF_RW:LEAF_RO);
        }
    }
    v->state=J250_VM_BUILT;return J250_VM_OK;
bad:
    /* Never published: failure is safely reclaimable, not a hardware poison. */
    for(i=0;i<J250_VM_TABLE_BYTES/8u;++i) words[i]=0;
    *v=(struct j250_vm){0};return J250_VM_INVALID;
}
int j250_vm_activate(struct j250_vm *v)
{
    int r;
    if(!v||(v->state!=J250_VM_BUILT&&v->state!=J250_VM_BLOCKED)) return J250_VM_STATE;
    r=publish(v,v->root_physical);
    if(r==J250_VM_OK) v->state=J250_VM_ACTIVE;
    return r;
}
int j250_vm_block(struct j250_vm *v)
{
    int r;
    if(!v||v->state==J250_VM_EMPTY) return J250_VM_STATE;
    r=publish(v,v->blocked_root_physical);
    if(r==J250_VM_OK) v->state=J250_VM_BLOCKED;
    return r;
}
static int span(struct j250_vm *v,uint32_t address,uint32_t count,uint32_t token,uint32_t *first)
{
    if(!v||v->state==J250_VM_EMPTY||v->state==J250_VM_POISONED) return J250_VM_STATE;
    if(!count||count>J250_VM_PAGES||!token||token==J250_VM_DUMMY_OWNER||
       (address&4095u)||address<J250_VM_BASE||
       (uint64_t)address+(uint64_t)count*J250_VM_PAGE>(uint64_t)J250_VM_BASE+J250_VM_BYTES)
        return J250_VM_INVALID;
    *first=(address-J250_VM_BASE)/J250_VM_PAGE;
    if(!v->io.quiesced(v->io.context)) return J250_VM_NOT_HALTED;
    return J250_VM_OK;
}
int j250_vm_map(struct j250_vm *v,uint32_t address,const uint32_t *pages,
                uint32_t count,uint32_t token,uint32_t access)
{
    uint32_t first,i,j;int r=span(v,address,count,token,&first);
    if(r!=J250_VM_OK) return r;
    if(!pages||((uintptr_t)pages&3u)||!access_valid(access)||
       host_overlap(pages,(size_t)count*sizeof(*pages),v,sizeof(*v))||
       host_overlap(pages,(size_t)count*sizeof(*pages),v->config.tables_cpu,v->config.tables_bytes)||
       host_overlap(pages,(size_t)count*sizeof(*pages),v->config.owners_cpu,J250_VM_PAGES*sizeof(uint32_t)))
        return J250_VM_INVALID;
    for(i=0;i<count;++i) {
        uint64_t *p=leaf(v,address+i*J250_VM_PAGE,0);
        if(!p) return J250_VM_CORRUPT;
        if(v->config.owners_cpu[first+i]==J250_VM_DUMMY_OWNER) {
            if((*p>>32)||(*p&4095u)!=LEAF_RW||!v->io.authorize_dummy||
               !v->io.authorize_dummy(v->io.context,(uint32_t)*p&MASK))
                return J250_VM_CORRUPT;
        } else if(*p||v->config.owners_cpu[first+i]) return J250_VM_COLLISION;
        if((pages[i]&4095u)||!pages[i]||
           overlap(pages[i],J250_VM_PAGE,v->config.tables_physical,J250_VM_TABLE_BYTES))
            return J250_VM_OWNERSHIP;
        for(j=0;j<v->config.fixed_count;++j)
            if(overlap(pages[i],J250_VM_PAGE,v->config.fixed[j].physical_base,
                       v->config.fixed[j].bytes)) return J250_VM_OWNERSHIP;
        if(!v->io.authorize_page(v->io.context,token,pages[i],access)) return J250_VM_OWNERSHIP;
    }
    if(!v->io.quiesced(v->io.context)) return J250_VM_NOT_HALTED;
    for(i=0;i<count;++i) {
        uint64_t *p=leaf(v,address+i*J250_VM_PAGE,0);
        *p=(uint64_t)pages[i]|((access&J250_VM_WRITE)?LEAF_RW:LEAF_RO);
        v->config.owners_cpu[first+i]=token;
    }
    v->mapped_pages+=count;
    if(v->state==J250_VM_ACTIVE) {
        r=publish(v,v->root_physical);
        if(r!=J250_VM_OK) v->state=J250_VM_POISONED;
        return r;
    }
    return J250_VM_OK;
}
static int unmap(struct j250_vm *v,uint32_t address,uint32_t count,uint32_t token,uint32_t dummy)
{
    uint32_t first,i;int r=span(v,address,count,token,&first);
    if(r!=J250_VM_OK) return r;
    if(dummy) {
        if((dummy&4095u)||!v->io.authorize_dummy||
           overlap(dummy,J250_VM_PAGE,v->config.tables_physical,J250_VM_TABLE_BYTES))
            return J250_VM_OWNERSHIP;
        for(i=0;i<v->config.fixed_count;++i)
            if(overlap(dummy,J250_VM_PAGE,v->config.fixed[i].physical_base,
                       v->config.fixed[i].bytes))return J250_VM_OWNERSHIP;
        if(!v->io.authorize_dummy(v->io.context,dummy))return J250_VM_OWNERSHIP;
    }
    for(i=0;i<count;++i) {
        uint64_t *p=leaf(v,address+i*J250_VM_PAGE,0);
        if(!p) return J250_VM_CORRUPT;
        if(!*p||v->config.owners_cpu[first+i]!=token) return J250_VM_OWNERSHIP;
        if((*p>>32)||((*p&4095u)!=LEAF_RW&&(*p&4095u)!=LEAF_RO)) return J250_VM_CORRUPT;
    }
    if(v->mapped_pages<count) return J250_VM_CORRUPT;
    if(!v->io.quiesced(v->io.context)) return J250_VM_NOT_HALTED;
    for(i=0;i<count;++i) {
        *leaf(v,address+i*J250_VM_PAGE,0)=dummy?((uint64_t)dummy|LEAF_RW):0;
        v->config.owners_cpu[first+i]=dummy?J250_VM_DUMMY_OWNER:0;
    }
    v->mapped_pages-=count;
    if(v->state==J250_VM_ACTIVE) {
        r=publish(v,v->root_physical);
        if(r!=J250_VM_OK) v->state=J250_VM_POISONED;
        return r;
    }
    return J250_VM_OK;
}
int j250_vm_unmap(struct j250_vm *v,uint32_t address,uint32_t count,uint32_t token)
{ return unmap(v,address,count,token,0); }
int j250_vm_unmap_to_dummy(struct j250_vm *v,uint32_t address,uint32_t count,
                           uint32_t token,uint32_t dummy)
{
    if(!dummy)return J250_VM_INVALID;
    return unmap(v,address,count,token,dummy);
}
int j250_vm_clear_dummies(struct j250_vm *v)
{
    uint32_t i;
    if(!v||(v->state!=J250_VM_BUILT&&v->state!=J250_VM_BLOCKED)) return J250_VM_STATE;
    if(!v->io.quiesced(v->io.context)) return J250_VM_NOT_HALTED;
    for(i=0;i<J250_VM_PAGES;++i)if(v->config.owners_cpu[i]==J250_VM_DUMMY_OWNER) {
        uint64_t *p=leaf(v,J250_VM_BASE+i*4096u,0);
        if(!p||(*p>>32)||(*p&4095u)!=LEAF_RW||!v->io.authorize_dummy||
           !v->io.authorize_dummy(v->io.context,(uint32_t)*p&MASK))return J250_VM_CORRUPT;
    }
    if(!v->io.quiesced(v->io.context))return J250_VM_NOT_HALTED;
    for(i=0;i<J250_VM_PAGES;++i)if(v->config.owners_cpu[i]==J250_VM_DUMMY_OWNER) {
        *leaf(v,J250_VM_BASE+i*4096u,0)=0;v->config.owners_cpu[i]=0;
    }
    return J250_VM_OK;
}
/* The backend holds the paging mutex. Walk the two parent levels once
 * per 2 MiB span, still checking every leaf, permission and physical page. */
int j250_vm_check_rw(struct j250_vm *v,uint32_t address,const uint32_t *pages,uint32_t count)
{
    if(!v||!pages||!count||v->state!=J250_VM_ACTIVE||v->table_pages>J250_VM_TABLE_PAGES||
       (address&4095u)||address<J250_VM_BASE||address>=J250_VM_BASE+J250_VM_BYTES||
       count>(J250_VM_BASE+J250_VM_BYTES-address)/4096u)return J250_VM_INVALID;
    while(count){
        const uint64_t *p=leaf(v,address,0);
        uint32_t n=512u-((address>>12)&511u);
        if(!p)return J250_VM_CORRUPT;
        if(n>count)n=count;
        for(uint32_t i=0;i<n;++i)
            if((pages[i]&4095u)||p[i]!=((uint64_t)pages[i]|LEAF_RW))return J250_VM_CORRUPT;
        address+=n*4096u;pages+=n;count-=n;
    }
    return J250_VM_OK;
}

int j250_vm_lookup(const struct j250_vm *v,uint32_t address,uint32_t *physical,uint32_t *access)
{
    uint64_t *t,entry;uint32_t i,shifts[3]={30u,21u,12u};
    if(!v||!physical||!access||v->state==J250_VM_EMPTY||v->table_pages>J250_VM_TABLE_PAGES)
        return J250_VM_INVALID;
    t=table(v,v->root_physical);if(!t) return J250_VM_CORRUPT;
    for(i=0;i<3u;++i) {
        entry=t[(address>>shifts[i])&(i?511u:3u)];
        if(!entry) return J250_VM_NO_MAPPING;
        if(entry>>32) return J250_VM_CORRUPT;
        if(i!=2u) {
            if((entry&4095u)!=3u) return J250_VM_CORRUPT;
            t=table(v,(uint32_t)entry&MASK);if(!t) return J250_VM_CORRUPT;
        } else {
            if((entry&4095u)!=LEAF_RW&&(entry&4095u)!=LEAF_RO) return J250_VM_CORRUPT;
            *physical=((uint32_t)entry&MASK)|(address&4095u);
            *access=J250_VM_READ|((entry&128u)?0u:J250_VM_WRITE);
        }
    }
    return J250_VM_OK;
}
