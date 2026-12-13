/* SPDX-License-Identifier: MIT
 * Standalone ARM32 DLL test. Runtime and kernel services are test doubles.
 * No display registration, kernel access or physical graphics submission.
 */
#define PHONE_TEST
#include "test.c"
static UINT executed,active;
uint32_t ITKmdInitialize(void){return 0;}
uint32_t ITKmdShutdown(void){return active;}
uint32_t ITKmdCreateDevice(void){return 0;}
uint32_t ITKmdDestroyDevice(void){return 0;}
uint32_t ITKmdCreateContext(void){return 0;}
uint32_t ITKmdDestroyContext(void){return 0;}
uint32_t ITKmdAssertions(void){return 0;}
uint32_t ITKmdError(void){return 0;}
uint32_t ITKmdExecuted(void){return executed;}
uint32_t ITKmdQuery(void *out,uint32_t size){
    struct j250_render_adapter_info i={32,J250_RENDER_USER_ABI_VERSION,J250_RENDER_ADAPTER_MAGIC,
        J250_RENDER_USER_COMMAND_MASK,64,128,0,0};
    if(size!=sizeof(i))return E_FAIL;
    memcpy(out,&i,size);return 0;
}
uint32_t ITKmdAllocate(uint32_t id,const void *data,uint32_t bytes,void *backing,uint32_t len){
    const struct j250_render_resource_desc *d=data;
    if(bytes!=64 || d->width!=16 || d->height!=16 || d->kind!=J250_RENDER_TEXTURE2D ||
       id<10 || id>11 || backing!=pixels[id-10] || len!=4096 || active&(1u<<id))return E_FAIL;
    active|=1u<<id;return 0;
}
uint32_t ITKmdDestroyAllocation(uint32_t id){
    if(id<10 || id>11 || !(active&(1u<<id)))return E_FAIL;
    active&=~(1u<<id);return 0;
}
uint32_t ITKmdRender(const void *wire,uint32_t len,const void *list,uint32_t n){
    const Batch *b=wire;const UINT *w=b->command.word;
    const D3DDDI_ALLOCATIONLIST *l=list;
    if(len==224){
        const struct j250_render_command *cmd=(const void*)(&b->header+1);
        if(n!=2||active!=0xc00||l[0].hAllocation!=10||!l[0].WriteOperation||
           l[1].hAllocation!=11||l[1].WriteOperation||b->header.command_count!=3||
           b->header.magic!=J250_RENDER_USER_BATCH_MAGIC||b->header.total_bytes!=len||
           b->header.version!=J250_RENDER_USER_ABI_VERSION)return E_FAIL;
        for(unsigned i=0;i<3;i++)if(cmd[i].word[0]!=J250_RENDER_TEXTURE_VERTEX||
           cmd[i].word[1]!=64||cmd[i].word[11]!=1||
           cmd[i].word[12]!=(i==0?0:i==1?0x3f000000u:0x3f800000u)||
           cmd[i].word[13]!=(i==1?0:0x3f800000u))return E_FAIL;
        executed+=3;return 0;
    }
    if(len!=sizeof(Batch)||b->header.magic!=J250_RENDER_USER_BATCH_MAGIC||
       b->header.version!=J250_RENDER_USER_ABI_VERSION||b->header.command_count!=1||
       b->header.total_bytes!=len||w[1]!=64||l[0].hAllocation!=10||active!=0xc00)return E_FAIL;
    if(w[0]==J250_RENDER_CLEAR_TEXTURE2D && n==1 && l[0].WriteOperation && !w[2] && w[6]==16 && w[7]==16){
        for(UINT y=0;y<16;y++)for(UINT x=0;x<16;x++)pixels[0][TEST_PIXEL(x,y)]=w[8];
    }else if(w[0]==J250_RENDER_COPY_TEXTURE2D && n==2 && !l[0].WriteOperation &&
       l[1].hAllocation==11 && l[1].WriteOperation && !w[2] && w[3]==1 && w[10]==16 && w[11]==16){
        for(UINT y=0;y<16;y++)memcpy(pixels[1]+TEST_PIXEL(0,y),pixels[0]+TEST_PIXEL(0,y),16*sizeof(UINT));
    }else return E_FAIL;
    executed++;return 0;
}
void mainCRTStartup(void){
    UINT code=J250IntegrationResources(0);
    if(code)ExitProcess(code);
    calls=slot=broken=executed=0;
    memset(pixels,0,sizeof(pixels));
    ExitProcess(J250IntegrationResources(1));
}
