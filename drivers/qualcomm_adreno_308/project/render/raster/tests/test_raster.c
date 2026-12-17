/* SPDX-License-Identifier: MIT */
#include "j250_a3xx_raster.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct draw_snapshot {
    uint32_t mode,count,rb_mode,rb_control,mrt_info,mrt_base,mrt_control,mrt_blend;
    uint32_t window_offset,screen_tl,screen_br,window_tl,window_br;
    uint32_t copy_control,copy_base,copy_pitch,copy_info;
    uint32_t vport[6],texture[4],texture_address,shader[2],vbo;
    uint32_t index_min,index_max;
};
struct decoded {
    uint32_t regs[0x8000];
    unsigned draws, loads, events, waits, protected_mode, packets;
    uint32_t draw_mode, draw_count, load_address[8], load_block[8], load_units[8];
    unsigned constant_loads, sampler_loads, texture_loads, mip_loads;
    uint32_t sampler[2], texture[4], mips[16];
    struct draw_snapshot draw[4];
    uint32_t bin_tl,bin_br;
};

/* Decode PM4 packet lengths independently of builder field macros. */
static void decode(const uint32_t *words,size_t n,struct decoded *d)
{
    size_t p=0;memset(d,0,sizeof(*d));
    while(p<n) {
        uint32_t h=words[p++],type=h>>30,count=((h>>16)&0x3fff)+1;
        assert(count<=n-p);++d->packets;
        if(type==0) {
            uint32_t r=h&0x7fff;
            assert(r+count<=0x8000);
            for(uint32_t i=0;i<count;i++)d->regs[r+i]=words[p+i];
        } else {
            uint32_t op=(h>>8)&0xff;
            assert(type==3);
            switch(op) {
            case 0x22: /* DRAW_INDX */
                assert(count==3);assert(words[p]==0);assert(d->draws<4);
                struct draw_snapshot *snap=&d->draw[d->draws++];
                d->draw_mode=words[p+1];d->draw_count=words[p+2];
                snap->mode=d->draw_mode;snap->count=d->draw_count;
                snap->rb_mode=d->regs[0x20c0];snap->rb_control=d->regs[0x20c1];
                snap->mrt_control=d->regs[0x20c4];snap->mrt_info=d->regs[0x20c5];
                snap->mrt_base=d->regs[0x20c6];snap->mrt_blend=d->regs[0x20c7];
                snap->window_offset=d->regs[0x210e];
                snap->screen_tl=d->regs[0x2074];snap->screen_br=d->regs[0x2075];
                snap->window_tl=d->regs[0x2079];snap->window_br=d->regs[0x207a];
                snap->copy_control=d->regs[0x20ec];snap->copy_base=d->regs[0x20ed];
                snap->copy_pitch=d->regs[0x20ee];snap->copy_info=d->regs[0x20ef];
                snap->shader[0]=d->regs[0x22d5];snap->shader[1]=d->regs[0x22e3];
                snap->vbo=d->regs[0x2247];
                snap->index_min=d->regs[0x2242];snap->index_max=d->regs[0x2243];
                memcpy(snap->vport,d->regs+0x2048,sizeof(snap->vport));
                memcpy(snap->texture,d->texture,sizeof(snap->texture));
                snap->texture_address=d->mips[0];break;
            case 0x30: /* LOAD_STATE */
                if(count==2) {
                    assert(d->loads<8);
                    d->load_address[d->loads]=words[p+1]&0xfffffffcu;
                    d->load_block[d->loads]=(words[p]>>19)&7;
                    d->load_units[d->loads]=(words[p]>>22)&0x3ff;
                    ++d->loads;
                } else {
                    uint32_t block=(words[p]>>19)&7,units=(words[p]>>22)&0x3ff;
                    uint32_t destination=words[p]&0xffff,type=words[p+1]&3;
                    assert((words[p+1]&0xfffffffcu)==0);
                    if(block==6) {
                        assert(count==6 && units==2 && destination==0 && type==1);
                        for(unsigned k=2;k<6;k++)assert(words[p+k]==0);
                        ++d->constant_loads;
                    } else if(block==2 && type==0) {
                        assert(count==4 && units==1 && destination==16);
                        memcpy(d->sampler,words+p+2,sizeof(d->sampler));++d->sampler_loads;
                    } else if(block==2 && type==1) {
                        assert(count==6 && units==1 && destination==16);
                        memcpy(d->texture,words+p+2,sizeof(d->texture));++d->texture_loads;
                    } else {
                        assert(block==3 && type==1 && count==18 && units==16 && destination==256);
                        memcpy(d->mips,words+p+2,sizeof(d->mips));++d->mip_loads;
                    }
                }
                break;
            case 0x46: assert(count==1);++d->events;break;
            case 0x26: assert(count==1);++d->waits;break;
            case 0x5f: assert(count==1);d->protected_mode=words[p];break;
            case 0x2d: assert(count==2);assert(words[p]==0x40200);break;
            case 0x3b: assert(count==1);break; /* INVALIDATE_STATE */
            case 0x4c: assert(count==3 && words[p]==0);
                d->bin_tl=words[p+1];d->bin_br=words[p+2];break; /* SET_BIN */
            default: assert(!"Unexpected unreviewed opcode");
            }
        }
        p+=count;
    }
    assert(p==n);
}

static struct j250_a3xx_draw valid(void)
{
    struct j250_a3xx_draw d={0};
    d.chip_id=0x03000620;
    d.target_address=0x10000000;d.target_bytes=64*256;
    d.width=64;d.height=64;d.pitch=256;
    d.vertex_address=0x10010000;d.vertex_bytes=96;d.vertex_count=3;
    d.vs_address=0x10020000;d.vs_bytes=64;
    d.fs_address=0x10021000;d.fs_bytes=96;
    d.vs_private_address=0x10030000;d.fs_private_address=0x10032000;
    d.private_bytes=8192;
    d.regions[0]=(struct j250_a3xx_raster_region){0x10000000,0x40000,3};
    d.region_count=1;
    return d;
}

static void rejects(struct j250_a3xx_draw d,int expected)
{
    uint32_t words[J250_A3XX_RASTER_WORDS];size_t count=123;
    memset(words,0xa5,sizeof(words));
    assert(j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,&count)==expected);
    assert(count==0);
    for(size_t i=0;i<J250_A3XX_RASTER_WORDS;i++)assert(words[i]==0xa5a5a5a5);
}
static void rejects_texture(struct j250_a3xx_textured_draw d,int expected)
{
    uint32_t words[J250_A3XX_TEXTURED_WORDS];size_t count=123;
    memset(words,0xa5,sizeof(words));
    assert(j250_a3xx_build_textured_draw(&d,words,J250_A3XX_TEXTURED_WORDS,&count)==expected);
    assert(count==0);
    for(size_t i=0;i<J250_A3XX_TEXTURED_WORDS;i++)assert(words[i]==0xa5a5a5a5);
}
static void textured(void)
{
    struct j250_a3xx_textured_draw t={0},bad;
    struct decoded parsed;uint32_t words[J250_A3XX_TEXTURED_WORDS];size_t n=0,bytes=0;
    t.draw=valid();t.draw.vertex_bytes=144;t.draw.fs_bytes=224;
    t.texture_address=0x10040000;t.texture_bytes=1024;
    t.texture_width=16;t.texture_height=8;t.texture_pitch=128;
    t.draw.regions[1]=(struct j250_a3xx_raster_region){0x10040000,1024,1};t.draw.region_count=2;
    assert(j250_a3xx_textured_vertex_program(&bytes) && bytes==64);
    assert(j250_a3xx_textured_fragment_program(&bytes) && bytes==128);
    for(unsigned min=0;min<2;min++)for(unsigned mag=0;mag<2;mag++)
        for(unsigned u=0;u<3;u++)for(unsigned v=0;v<3;v++) {
            static const unsigned wrap[3]={1,0,2};
            t.min_filter=min;t.mag_filter=mag;t.address_u=u;t.address_v=v;
            assert(j250_a3xx_build_textured_draw(&t,words,J250_A3XX_TEXTURED_WORDS,&n)==0);
            assert(n==384);decode(words,n,&parsed);
            assert(parsed.draws==1 && parsed.loads==2 && parsed.protected_mode==1);
            assert(parsed.load_units[0]==1 && parsed.load_units[1]==3);
            assert(parsed.constant_loads==0 && parsed.sampler_loads==1 && parsed.texture_loads==1 && parsed.mip_loads==1);
            assert(parsed.sampler[0]==((mag<<2)|(min<<4)|(wrap[u]<<6)|(wrap[v]<<9)|(1u<<12)));
            assert(parsed.sampler[1]==0x8000); /* MAX_LOD=0.125 */
            assert(parsed.texture[0]==((1u<<30)|(51u<<22)|(2u<<4)|(1u<<7)|(3u<<13)));
            assert(parsed.texture[1]==((3u<<28)|(16u<<14)|8u));
            assert(parsed.texture[2]==128u<<12 && parsed.texture[3]==0);
            assert(parsed.mips[0]==t.texture_address);
            for(unsigned k=1;k<16;k++)assert(parsed.mips[k]==0);
            assert(parsed.regs[0x2340]==0); /* VS texture offset */
            assert((parsed.regs[0x2205]&0x3ff)==0); /* no FS constants */
            assert((parsed.regs[0x22e1]&0x3ff)==0);
            assert(parsed.regs[0x22c7]==(4u|(15u<<9)|(8u<<16)|(3u<<25)));
            assert((parsed.regs[0x22d0]&0xffffu)==0x0c08u);
            assert((parsed.regs[0x22f0]&255u)==12u);
            assert((parsed.regs[0x2280]&0xff)==6); /* two UV plus four color lanes */
            assert(parsed.regs[0x224b]==t.draw.vertex_address+32); /* third fetch */
        }
    /* Verify alternate target and source layouts independently of the builder
     * register helpers. BGRX supplies logical alpha one. */
    for(unsigned target=0;target<3;target++)for(unsigned source=0;source<3;source++){
        t.draw.color_layout=target;t.texture_layout=source;
        assert(!j250_a3xx_build_textured_draw(&t,words,J250_A3XX_TEXTURED_WORDS,&n));
        decode(words,n,&parsed);
        assert(parsed.texture[0]==((1u<<30)|(51u<<22)|((source==1?0u:2u)<<4)|(1u<<7)|((source==1?2u:0u)<<10)|((source==2?5u:3u)<<13)));
        /* RB_MRT_BUF_INFO and RB_MRT_CONTROL addresses and masks are checked
         * against the generated hardware register definitions below. */
        assert((parsed.regs[0x20c5]&0xc00u)==(target==1?0u:0x400u));
        assert((parsed.regs[0x20c4]&0x0f000000u)==((target==2?7u:15u)<<24));
    }
    t.draw.color_layout=0;t.texture_layout=J250_A3XX_A8;
    assert(!j250_a3xx_build_textured_draw(&t,words,J250_A3XX_TEXTURED_WORDS,&n));
    decode(words,n,&parsed);
    /* A8: R8_UNORM fetch with (0,0,0,X) swizzle. */
    assert(parsed.texture[0]==((1u<<30)|(48u<<22)|(4u<<4)|(4u<<7)|(4u<<10)));
    t.texture_layout=J250_A3XX_R8;
    assert(!j250_a3xx_build_textured_draw(&t,words,J250_A3XX_TEXTURED_WORDS,&n));
    decode(words,n,&parsed);
    assert(parsed.texture[0]==((1u<<30)|(48u<<22)|(4u<<7)|(4u<<10)|(5u<<13)));
    t.draw.color_layout=t.texture_layout=0;
    bad=t;bad.texture_layout=15;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.draw.color_layout=J250_A3XX_BC1;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    memset(words,0xa5,sizeof(words));
    assert(j250_a3xx_build_textured_draw(&t,words,n-1,&n)==J250_A3XX_RASTER_CAPACITY && n==0);
    for(size_t k=0;k<J250_A3XX_TEXTURED_WORDS;k++)assert(words[k]==0xa5a5a5a5);
    bad=t;bad.draw.vertex_bytes=96;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.draw.fs_bytes=96;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.texture_width=0;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.texture_height=4097;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.texture_pitch=124;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.texture_bytes--;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.texture_address++;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.min_filter=2;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.mag_filter=2;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.address_u=3;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.address_v=3;rejects_texture(bad,J250_A3XX_RASTER_INVALID);
    bad=t;bad.draw.regions[1].access=2;rejects_texture(bad,J250_A3XX_RASTER_ADDRESS);
    bad=t;bad.texture_address=bad.draw.target_address;rejects_texture(bad,J250_A3XX_RASTER_ADDRESS);
    bad=t;bad.texture_address=bad.draw.vs_private_address;rejects_texture(bad,J250_A3XX_RASTER_ADDRESS);
    bad=t;bad.texture_bytes=0xffff0000;rejects_texture(bad,J250_A3XX_RASTER_ADDRESS);
    assert(j250_a3xx_build_textured_draw(0,words,J250_A3XX_TEXTURED_WORDS,&n)==J250_A3XX_RASTER_INVALID);
    assert(j250_a3xx_build_textured_draw(&t,0,J250_A3XX_TEXTURED_WORDS,&n)==J250_A3XX_RASTER_INVALID);
    assert(j250_a3xx_build_textured_draw(&t,words,J250_A3XX_TEXTURED_WORDS,0)==J250_A3XX_RASTER_INVALID);
}

/* Native sysmem BIN_WIDTH is an eight-bit multiple of 32 pixels, not
 * a five-bit field. Wider targets keep the same command stream length. */
static void dimensions(void)
{
    static const uint32_t widths[]={1,31,32,33,992,993,1023,1024,1920,4095,4096};
    uint32_t words[J250_A3XX_RASTER_WORDS];size_t n;
    struct decoded p;
    for(unsigned i=0;i<sizeof(widths)/sizeof(widths[0]);i++){
        struct j250_a3xx_draw d=valid();
        d.width=widths[i];d.height=1;d.pitch=(d.width*4u+127u)&~127u;
        d.target_bytes=d.pitch;
        assert(!j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,&n));
        decode(words,n,&p);
        assert(n==347);
        assert(((p.regs[0x20c1]>>4)&255u)==d.pitch/128u);
        assert(((p.regs[0x20c5]>>17)&32767u)*32u==d.pitch);
        assert(p.regs[0x2075]==d.width-1u);
    }
    struct j250_a3xx_draw d=valid();
    d.width=d.height=4096;d.pitch=16384;d.target_bytes=67108864;
    d.target_address=0x20000000;
    d.regions[1]=(struct j250_a3xx_raster_region){d.target_address,d.target_bytes,3};
    d.region_count=2;
    assert(!j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,&n));
    decode(words,n,&p);
    assert(p.regs[0x2075]==0x0fff0fffu);
    d.pitch+=128;rejects(d,J250_A3XX_RASTER_INVALID);
}

static struct j250_a3xx_gmem_draw gmem_valid(void)
{
    struct j250_a3xx_gmem_draw g={0};
    struct j250_a3xx_draw *d=&g.scene.draw;
    *d=valid();d->blend=1;d->width=513;d->height=259;d->pitch=2176;
    d->target_address=0x20000000;d->target_bytes=d->pitch*d->height;
    d->regions[1]=(struct j250_a3xx_raster_region){d->target_address,d->target_bytes,3};
    d->region_count=2;
    g.restore_vs_address=0x10022000;g.restore_fs_address=0x10022100;
    g.resolve_vs_address=0x10022200;g.resolve_fs_address=0x10022300;
    g.auxiliary_vertex_address=0x10022400;
    return g;
}
static void reject_gmem(struct j250_a3xx_gmem_draw g,int expected)
{
    uint32_t words[J250_A3XX_GMEM_WORDS],v[J250_A3XX_GMEM_VERTEX_WORDS];size_t n=7;
    memset(words,0xa5,sizeof(words));memset(v,0xa5,sizeof(v));
    assert(j250_a3xx_build_gmem_draw(&g,words,J250_A3XX_GMEM_WORDS,&n)==expected);
    assert(n==0);
    for(unsigned i=0;i<J250_A3XX_GMEM_WORDS;i++)assert(words[i]==0xa5a5a5a5);
    assert(j250_a3xx_build_gmem_vertices(&g,v,J250_A3XX_GMEM_VERTEX_WORDS,&n)==expected);
    assert(n==0);
    for(unsigned i=0;i<J250_A3XX_GMEM_VERTEX_WORDS;i++)assert(v[i]==0xa5a5a5a5);
}
static uint32_t floatbits(float value)
{uint32_t bits;memcpy(&bits,&value,4);return bits;}
static void gmem(void)
{
    struct j250_a3xx_gmem_draw g,bad;
    struct decoded p;size_t n,vn,max_words=0;
    uint32_t words[J250_A3XX_GMEM_WORDS],v[J250_A3XX_GMEM_VERTEX_WORDS];
    for(unsigned textured=0;textured<2;textured++)for(unsigned layout=0;layout<3;layout++)
    for(unsigned blend=1;blend<=2;blend++)for(unsigned y=0;y<259;y+=128)
    for(unsigned x=0;x<513;x+=256){
        g=gmem_valid();g.textured=textured;g.tile_x=x;g.tile_y=y;
        struct j250_a3xx_draw *d=&g.scene.draw;
        d->color_layout=layout;d->blend=blend;d->cull=6;
        d->index_bounds_valid=1;d->index_min=0;d->index_max=2;
        d->clip=1;d->left=5;d->top=7;d->right=511;d->bottom=257;
        if(textured){
            d->vertex_bytes=144;d->fs_bytes=224;
            g.scene.texture_address=0x10040000;g.scene.texture_bytes=1024;
            g.scene.texture_width=16;g.scene.texture_height=8;g.scene.texture_pitch=128;
            g.scene.texture_layout=(layout+1u)%3u;
            d->regions[2]=(struct j250_a3xx_raster_region){0x10040000,1024,1};d->region_count=3;
        }
        assert(!j250_a3xx_build_gmem_draw(&g,words,J250_A3XX_GMEM_WORDS,&n));
        assert(n<=J250_A3XX_GMEM_WORDS);if(n>max_words)max_words=n;
        decode(words,n,&p);
        assert(p.draws==3 && p.loads==6 && p.protected_mode==1);
        assert(p.sampler_loads==1u+textured && p.texture_loads==1u+textured);
        uint32_t w=x==512?1:256,h=y==256?3:128;
        assert(p.bin_tl==((y<<16)|x));
        assert(p.bin_br==(((y+h-1)<<16)|(x+w-1)));
        for(unsigned stage=0;stage<3;stage++)assert(!(p.draw[stage].rb_mode&0x80u));
        const struct draw_snapshot *restore=&p.draw[0],*render=&p.draw[1],*resolve=&p.draw[2];
        assert((restore->mode&63u)==6u && restore->count==4);
        assert(!restore->mrt_base && (restore->mrt_info&0xc0u)==0x80u);
        assert((restore->mrt_info&0xc00u)==(layout==1?0u:0x400u));
        assert(((restore->mrt_info>>17)&32767u)*32u==1024);
        assert((restore->mrt_control&0x0f000038u)==0x0f000000u);
        assert((restore->rb_control&0x2000u) && (restore->rb_control&0xff0u)==0x80u);
        assert(restore->window_offset==0 && restore->screen_tl==0);
        assert(restore->screen_br==(((h-1)<<16)|(w-1)));
        assert(restore->vport[0]==floatbits((float)w*.5f-.5f));
        assert(restore->vport[1]==floatbits((float)w*.5f));
        assert(restore->texture_address==d->target_address);
        assert(((restore->texture[0]>>13)&7u)==(layout==2?5u:3u));
        assert(restore->shader[0]==g.restore_vs_address && restore->shader[1]==g.restore_fs_address);
        assert(restore->vbo==g.auxiliary_vertex_address);
        assert(restore->index_min==0 && restore->index_max==3);
        assert(render->index_min==0 && render->index_max==2);
        assert(resolve->index_min==0 && resolve->index_max==1);
        assert((render->mode&63u)==4 && render->count==3);
        assert(render->rb_control&0x2000u);
        assert((render->mrt_control&0x38)==0x38);
        assert((render->mrt_control>>24&15)==(layout==2?7u:15u));
        assert((render->mrt_blend&0x1f1f1f1fu)==(blend==1?0x07010701u:0x07010706u));
        assert(render->window_offset==p.bin_tl && render->screen_tl==p.bin_tl && render->screen_br==p.bin_br);
        assert(render->window_tl==0x00070005 && render->window_br==0x010101ff);
        assert(render->vport[0]==floatbits(256.f) && render->vport[1]==floatbits(256.5f));
        assert(render->shader[0]==d->vs_address && render->shader[1]==d->fs_address);
        assert(render->vbo==d->vertex_address);
        assert((resolve->mode&63u)==8 && resolve->count==2);
        assert((resolve->rb_mode>>8&7u)==2u && (resolve->rb_control&0x3000u)==0x3000u);
        assert(resolve->mrt_base==0 && (resolve->mrt_info&0xc0u)==0x80u);
        assert(((resolve->mrt_info>>17)&32767u)*32u==1024u);
        assert(resolve->window_offset==p.bin_tl && resolve->screen_tl==p.bin_tl && resolve->screen_br==p.bin_br);
        assert(resolve->copy_control==0x10 && resolve->copy_base==d->target_address/2);
        assert(resolve->copy_pitch==d->pitch/32u);
        assert((resolve->copy_info&0x300u)==(layout==1?0u:0x100u));
        assert((resolve->copy_info>>14&15u)==15u);
        assert(resolve->shader[0]==g.resolve_vs_address && resolve->shader[1]==g.resolve_fs_address);
        assert(resolve->vbo==g.auxiliary_vertex_address+192u);
        assert(!j250_a3xx_build_gmem_vertices(&g,v,J250_A3XX_GMEM_VERTEX_WORDS,&vn));
        assert(vn==64);
        assert(v[8]==floatbits((float)x/513.f) && v[9]==floatbits((float)y/259.f));
        assert(v[20]==floatbits((float)(x+w)/513.f));
        assert(v[21]==v[9] && v[32]==v[8]);
        assert(v[33]==floatbits((float)(y+h)/259.f));
        assert(v[44]==v[20] && v[45]==v[33]);
        for(unsigned i=0;i<4;i++)for(unsigned j=4;j<8;j++)assert(v[i*12+j]==0x3f800000u);
        assert(v[48]==0xbf800000u && v[49]==0x3f800000u);
        assert(v[56]==0x3f800000u && v[57]==0xbf800000u);
    }
    {
        uint32_t pair[2*J250_A3XX_GMEM_WORDS];
        g=gmem_valid();
        g.scene.draw.blend=1;
        struct j250_a3xx_gmem_draw next=g;
        next.scene.draw.blend=2;
        g.window_left=17;g.window_top=31;g.window_right=109;g.window_bottom=93;
        next.window_left=65;next.window_top=45;next.window_right=180;next.window_bottom=126;
        g.second=&next;
        assert(!j250_a3xx_build_gmem_draw(&g,pair,2*J250_A3XX_GMEM_WORDS,&n));
        decode(pair,n,&p);
        assert(p.draws==4&&p.loads==8&&p.sampler_loads==1);
        assert(p.draw[0].count==4&&p.draw[3].count==2);
        assert(p.draw[1].mrt_blend!=p.draw[2].mrt_blend);
        assert(p.draw[1].window_tl==(17u|(31u<<16))&&p.draw[1].window_br==(109u|(93u<<16)));
        assert(p.draw[2].window_tl==(65u|(45u<<16))&&p.draw[2].window_br==(180u|(126u<<16)));
        assert(p.draw[3].copy_base==g.scene.draw.target_address>>1);
        next.scene.draw.target_address+=128;
        reject_gmem(g,J250_A3XX_RASTER_INVALID);
        next.scene.draw=g.scene.draw;
        next.scene.draw.fs_address=0;
        reject_gmem(g,J250_A3XX_RASTER_ADDRESS);
        puts("PASS: ordered pair, one restore/resolve, independent blend state and invalid second draw rejection.");
    }
    /* Check every native portrait bin, including the cropped right edge. */
    g=gmem_valid();
    g.scene.draw.width=540;g.scene.draw.height=960;
    g.scene.draw.regions[1].bytes=g.scene.draw.target_bytes=2176u*960u;
    for(unsigned y=0;y<960;y+=160)for(unsigned x=0;x<540;x+=192){
        g.tile_x=x;g.tile_y=y;
        assert(!j250_a3xx_build_gmem_draw(&g,words,J250_A3XX_GMEM_WORDS,&n));
        decode(words,n,&p);
        assert(p.bin_tl==((y<<16)|x));
        assert(p.bin_br==(((y+159)<<16)|(x==384?539:x+191)));
        for(unsigned i=0;i<3;i++)assert(((p.draw[i].mrt_info>>17)&32767u)*32u==768);
    }
    bad=g;bad.tile_y=768;reject_gmem(bad,J250_A3XX_RASTER_INVALID);
    g.tile_x=192;g.tile_y=160;g.scene.draw.clip=1;
    g.scene.draw.left=237;g.scene.draw.top=230;
    g.scene.draw.right=287;g.scene.draw.bottom=242;
    assert(!j250_a3xx_build_gmem_draw(&g,words,J250_A3XX_GMEM_WORDS,&n));
    decode(words,n,&p);
    assert(p.bin_tl==((224u<<16)|224u)&&p.bin_br==((255u<<16)|287u));
    assert(p.draw[2].window_offset==p.bin_tl&&p.draw[2].screen_br==p.bin_br);
    assert(!j250_a3xx_build_gmem_vertices(&g,v,J250_A3XX_GMEM_VERTEX_WORDS,&vn));
    assert(v[8]==floatbits(224.f/540.f)&&v[9]==floatbits(224.f/960.f));
    assert(v[44]==floatbits(288.f/540.f)&&v[45]==floatbits(256.f/960.f));
    /* Integer float conversion must reproduce actual normalized tile edges. */
    for(unsigned width=257;width<=4096;width++){
        g=gmem_valid();g.scene.draw.width=width;g.scene.draw.pitch=(width*4+127)&~127u;
        g.scene.draw.target_bytes=g.scene.draw.height*g.scene.draw.pitch;
        g.scene.draw.regions[1].bytes=g.scene.draw.target_bytes;g.tile_x=256;
        assert(!j250_a3xx_build_gmem_vertices(&g,v,J250_A3XX_GMEM_VERTEX_WORDS,&vn));
        assert(v[8]==floatbits(256.f/(float)width));
    }
    g=gmem_valid();
    bad=g;bad.tile_x=1;reject_gmem(bad,J250_A3XX_RASTER_INVALID);
    bad=g;bad.tile_y=259;reject_gmem(bad,J250_A3XX_RASTER_INVALID);
    bad=g;bad.scene.draw.regions[1].access=2;reject_gmem(bad,J250_A3XX_RASTER_ADDRESS);
    bad=g;bad.restore_fs_address++;reject_gmem(bad,J250_A3XX_RASTER_INVALID);
    bad=g;bad.auxiliary_vertex_address=g.scene.draw.vertex_address;reject_gmem(bad,J250_A3XX_RASTER_ADDRESS);
    bad=g;bad.restore_vs_address=g.scene.draw.vs_address;reject_gmem(bad,J250_A3XX_RASTER_ADDRESS);
    bad=g;bad.auxiliary_vertex_address=0xffffffe0u;reject_gmem(bad,J250_A3XX_RASTER_ADDRESS);
    bad=g;bad.scene.draw.width=4097;reject_gmem(bad,J250_A3XX_RASTER_INVALID);
    bad=g;bad.textured=2;reject_gmem(bad,J250_A3XX_RASTER_INVALID);
    assert(!j250_a3xx_build_gmem_draw(&g,words,J250_A3XX_GMEM_WORDS,&n));
    memset(words,0xa5,sizeof(words));
    assert(j250_a3xx_build_gmem_draw(&g,words,n-1,&n)==J250_A3XX_RASTER_CAPACITY && n==0);
    for(unsigned i=0;i<J250_A3XX_GMEM_WORDS;i++)assert(words[i]==0xa5a5a5a5);
    memset(v,0xa5,sizeof(v));
    assert(j250_a3xx_build_gmem_vertices(&g,v,39,&vn)==J250_A3XX_RASTER_CAPACITY && vn==0);
    for(unsigned i=0;i<40;i++)assert(v[i]==0xa5a5a5a5);
    printf("GMEM: 108 restore/draw/resolve sequences, partial tile boundaries, three formats, two blends, max %zu dwords.\n",max_words);
}

static void fl93_features(void)
{
    uint32_t words[J250_A3XX_TEXTURED_WORDS];
    size_t n=0;
    struct j250_a3xx_draw d=valid();
    /* 1. Depth/stencil (D24S8 + D16) */
    d.depth.format=1u;d.depth.address=0x10050000u;d.depth.bytes=0x10000u;
    d.depth.pitch=256u;d.depth.test_enable=1u;d.depth.write_enable=1u;d.depth.func=1u;
    d.depth.stencil_enable=1u;d.depth.stencil_ref=0x5au;d.depth.stencil_read_mask=0xffu;
    d.depth.stencil_write_mask=0xffu;d.depth.stencil_func=7u;
    d.regions[1]=(struct j250_a3xx_raster_region){0x10050000u,0x40000u,3u};
    d.region_count=2u;
    assert(j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,&n)==J250_A3XX_RASTER_OK);
    /* Match the WDDM backend: distinct color, shader/vertex and depth ranges.
     * An opaque depth-tested draw must preserve pixels that fail Z. */
    d.regions[2]=(struct j250_a3xx_raster_region){d.vertex_address,0x30000u,3u};
    d.region_count=3u;
    d.regions[0].bytes=d.target_bytes;
    d.regions[0].access=j250_a3xx_target_access(&d);
    assert(j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,&n)==J250_A3XX_RASTER_OK);
    d.regions[0].access=J250_A3XX_RASTER_WRITE;
    rejects(d,J250_A3XX_RASTER_ADDRESS);
    d.depth.test_enable=0;
    assert(j250_a3xx_target_access(&d)==J250_A3XX_RASTER_WRITE);
    d.depth.test_enable=1;
    d.regions[0].access=j250_a3xx_target_access(&d);
    d.depth.address+=32u;rejects(d,J250_A3XX_RASTER_INVALID); /* must be 4096-aligned */
    d.depth.format=0u;

    /* 2. Multiple Render Targets (4 MRTs) */
    d=valid();
    d.regions[1]=(struct j250_a3xx_raster_region){0x10050000u,0x40000u,3u};
    d.region_count=2u;
    d.mrt_count=4u;
    for(uint32_t i=0;i<4u;i++){
        d.mrt[i]=(struct j250_a3xx_mrt_desc){0x10050000u+i*0x10000u,0x10000u,256u,J250_A3XX_BGRA8,15u};
    }
    assert(j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,&n)==J250_A3XX_RASTER_OK);

    /* 3. Custom IR3 shader metadata */
    d=valid();
    d.custom_shaders=1u;
    d.vs_meta=(struct j250_a3xx_shader_meta){4u,4u,0u,2u,0u,8u,0u,{252u,252u,252u,252u},252u,252u,252u,1u,{4u,252u,252u,252u},{15u,0u,0u,0u},{8u,8u,8u,8u},{0u},0u};
    d.fs_meta=(struct j250_a3xx_shader_meta){3u,2u,0u,1u,0u,4u,252u,{0u,252u,252u,252u},252u,4u,252u,0u,{0u},{0u},{0u},{0u},0u};
    assert(j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,&n)==J250_A3XX_RASTER_OK);
    d.vs_meta.full_registers=49u;rejects(d,J250_A3XX_RASTER_INVALID);

    /* 4. Extended FL9_3 texture formats (A8, B5G6R5, SRGB, BC1/2/3) */
    uint32_t tex_fmts[]={
        J250_A3XX_A8,J250_A3XX_B5G6R5,J250_A3XX_B5G5R5A1,
        J250_A3XX_BGRA8_SRGB,J250_A3XX_RGBA8_SRGB,
        J250_A3XX_R16G16F,J250_A3XX_R16G16B16A16F,
        J250_A3XX_BC1,J250_A3XX_BC2,J250_A3XX_BC3
    };
    for(size_t i=0;i<sizeof(tex_fmts)/sizeof(tex_fmts[0]);i++){
        struct j250_a3xx_textured_draw t={0};
        t.draw=valid();t.draw.vertex_bytes=144u;t.draw.fs_bytes=224u;
        t.texture_address=0x10040000u;t.texture_bytes=16384u;
        t.texture_width=16u;t.texture_height=16u;t.texture_pitch=256u;
        t.texture_layout=tex_fmts[i];
        t.draw.regions[1]=(struct j250_a3xx_raster_region){0x10040000u,16384u,1u};
        t.draw.region_count=2u;
        assert(j250_a3xx_build_textured_draw(&t,words,J250_A3XX_TEXTURED_WORDS,&n)==J250_A3XX_RASTER_OK);
    }
    puts("PASS: FL9_3 depth/stencil, 4-MRT, custom IR3 shader metadata, and 10 extended texture formats.");
}

int main(int argc,char **argv)
{
    struct j250_a3xx_draw d=valid(),bad;
    struct decoded parsed;
    uint32_t words[J250_A3XX_RASTER_WORDS];size_t count=0,vs_size,fs_size;
    assert(j250_a3xx_vertex_program(&vs_size));assert(vs_size==64);
    assert(j250_a3xx_fragment_program(&fs_size));assert(fs_size==96);
    assert(j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,&count)==0);
    assert(count && count<J250_A3XX_RASTER_WORDS);
    decode(words,count,&parsed);
    assert(parsed.draws==1 && parsed.loads==2 && parsed.protected_mode==1);
    assert(parsed.draw_count==3);
    assert((parsed.draw_mode&0x3f)==4); /* triangle list */
    assert(((parsed.draw_mode>>6)&3)==2); /* auto-index */
    assert(((parsed.draw_mode>>9)&3)==0); /* ignore visibility */
    assert(parsed.draw_mode&(1u<<14)); /* not indexed */
    assert(parsed.load_address[0]==d.vs_address && parsed.load_address[1]==d.fs_address);
    assert(parsed.regs[0x22c7]==(4u|(15u<<9)));
    assert(parsed.load_block[0]==4 && parsed.load_block[1]==6);
    assert(parsed.load_units[0]==1 && parsed.load_units[1]==2);
    /* Register numbers and encodings from upstream A3xx XML, not builder macros. */
    assert(parsed.regs[0x20c6]==d.target_address>>1); /* MRT0 base */
    assert(parsed.regs[0x2048]==0x41fc0000); /* viewport X offset=31.5 */
    assert(parsed.regs[0x2049]==0x42000000); /* viewport X scale=32 */
    assert(parsed.regs[0x204a]==0x41fc0000);
    assert(parsed.regs[0x204b]==0xc2000000); /* viewport Y scale=-32 */
    assert(parsed.events>=3 && parsed.waits>=3);
    for(uint32_t mode=1;mode<=2;mode++){
        struct j250_a3xx_draw blend=d;blend.blend=mode;
        /* Destination blending must use the GMEM entry point, never bypass. */
        rejects(blend,J250_A3XX_RASTER_INVALID);
    }
    bad=d;bad.clip=1;bad.right=64;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.blend=4;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.blend=3;bad.general_blend.enable=1;rejects(bad,J250_A3XX_RASTER_INVALID);
    if(argc>1) {
        FILE *f=fopen(argv[1],"wb");assert(f);
        for(size_t i=0;i<count;i++) {
            uint32_t w=words[i];unsigned char b[4]={(unsigned char)w,(unsigned char)(w>>8),
                (unsigned char)(w>>16),(unsigned char)(w>>24)};
            assert(fwrite(b,1,4,f)==4);
        }
        assert(fclose(f)==0);
    }
    memset(words,0xa5,sizeof(words));
    assert(j250_a3xx_build_draw(&d,words,count-1,&count)==J250_A3XX_RASTER_CAPACITY);
    assert(count==0);
    for(size_t i=0;i<J250_A3XX_RASTER_WORDS;i++)assert(words[i]==0xa5a5a5a5);
    bad=d;bad.chip_id=0x03000800;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.width=0;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.width=4097;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.height=4097;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.pitch=260;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.target_bytes--;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.vertex_bytes--;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.vertex_count=4;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.vs_bytes=63;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.vs_address++;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.fs_private_address++;rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.regions[0].access=1;rejects(bad,J250_A3XX_RASTER_ADDRESS);
    bad=d;bad.vs_address=d.target_address;rejects(bad,J250_A3XX_RASTER_ADDRESS);
    bad=d;bad.fs_private_address=0x10040000;rejects(bad,J250_A3XX_RASTER_ADDRESS);
    bad=d;bad.regions[0].address=0xffff0000;bad.regions[0].bytes=0x20000;
    rejects(bad,J250_A3XX_RASTER_INVALID);
    bad=d;bad.region_count=2;bad.regions[1]=bad.regions[0];rejects(bad,J250_A3XX_RASTER_INVALID);
    assert(j250_a3xx_build_draw(0,words,J250_A3XX_RASTER_WORDS,&count)==J250_A3XX_RASTER_INVALID);
    assert(j250_a3xx_build_draw(&d,0,J250_A3XX_RASTER_WORDS,&count)==J250_A3XX_RASTER_INVALID);
    assert(j250_a3xx_build_draw(&d,words,J250_A3XX_RASTER_WORDS,0)==J250_A3XX_RASTER_INVALID);
    textured();
    dimensions();
    gmem();
    fl93_features();
    puts("PASS: color347 and textured384-dword PM4 streams, immutable native metadata, 36 sampler combinations, 9 format combinations, viewport and address rejection; no GPU execution performed.");
    return 0;
}
