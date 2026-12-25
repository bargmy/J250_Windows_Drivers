#ifdef J250_RT_TRIAL
#define J250_WP81 1
#endif
#include "private.h"
#ifdef J250_RT_TRIAL
static void j2log(const char *tag, UINT a, UINT b, UINT c);
#else
#define j2log(tag,a,b,c) ((void)0)
#endif
#include "texture_programs.h"
#include "sm4_texture.h"
#include "j250_triangles.h"
#include "j250_native_clip.h"
#define J250_MAX_BUFFER_BYTES (16u*1024u*1024u)
#ifdef J250_WP81_TRACE
/* Keep the callback paired with its own runtime handle until CloseAdapter. */
typedef struct { volatile LONG used; HANDLE rt; PFND3DDDI_QUERYADAPTERINFOCB query; } TraceAdapter;
static TraceAdapter adapters[64];
static TraceAdapter *traceAdapter(D3D10DDI_HADAPTER h)
{
    for(UINT i=0;i<64;i++)
        if(h.pDrvPrivate==&adapters[i] && adapters[i].used)return &adapters[i];
    return NULL;
}
static void traceBit(D3D10DDI_HADAPTER h,UINT step)
{
    TraceAdapter *t=traceAdapter(h);
    if(t && step<32){
        UINT reply[48]={0};
        D3DDDICB_QUERYADAPTERINFO q={0};
        q.pPrivateDriverData=reply;
        q.PrivateDriverDataSize=(16+step)*sizeof(UINT);
        (void)t->query(t->rt,&q);
    }
}
#if defined(J250_TRACE_ALLOC) || defined(J250_TRACE_FRAME)
#define traceStep(h,s) ((void)0)
#else
#define traceStep traceBit
#endif
#define VALID_ADAPTER(h) (traceAdapter(h)!=NULL)
#else
static const UINT adapterTag=J250_RENDER_ADAPTER_MAGIC;
#define VALID_ADAPTER(h) ((h).pDrvPrivate==&adapterTag)
#define traceStep(h,s) ((void)0)
#endif
#ifdef J250_WP81_TRACE
static __declspec(noinline) void failAt(Device *d,HRESULT status,UINT line)
{
    if(!d->firstErrorLine){
        d->firstErrorLine=line;
#ifdef J250_TRACE_FRAME
        traceBit(d->traceHandle,31);
        traceBit(d->traceHandle,line&4096u?29:28);
        for(UINT i=0;i<12;i++)traceBit(d->traceHandle,i+((line&(1u<<i))?0:12));
        traceBit(d->traceHandle,status==E_INVALIDARG?24:status==E_NOTIMPL?25:status==E_OUTOFMEMORY?26:27);
#endif
        for(UINT i=0;i<12;i++)if(line&(1u<<i))traceStep(d->traceHandle,17+i);
    }
    d->error(d->layer,status);
}
#define fail(d,status) failAt((d),(status),__LINE__|(__INCLUDE_LEVEL__?4096u:0u))
#else
static void reportFailure(Device *d,HRESULT status,UINT line) { (void)line;j2log("fail",line,status,0);d->error(d->layer,status); }
#define fail(d,s) reportFailure(d,s,__LINE__)
#endif
#ifdef J250_TRACE_FRAME
#define frameStep(d,n) ((void)0)
#define presentStep(d,n) ((void)0)
#else
#define frameStep(d,n) ((void)0)
#define presentStep(d,n) ((void)0)
#endif
static int buffers(Device *d,void *cmd,UINT bytes,D3DDDI_ALLOCATIONLIST *list,UINT entries)
{
    if (!cmd || !list || bytes<sizeof(Batch) || entries<2 ||
        (((ULONG_PTR)cmd|(ULONG_PTR)list)&3))return 0;
    d->commands=cmd; d->list=list;d->commandBytes=bytes;d->listEntries=entries;
    return 1;
}
/* Only complete draw records may survive a DDI return. The runtime owns the
 * command and allocation buffers until RenderCb exchanges them. */
static BOOL drainBatch(Device *d,UINT reason)
{
    if(!d->stagedDraws)return TRUE;
    if(FAILED(d->failure))return FALSE;
    D3DDDICB_RENDER r={0};
    r.NumAllocations=d->stagedEntries;r.hContext=d->context;
    struct j250_render_batch_header *header=d->commands;
    r.CommandLength=header->total_bytes;
#ifdef J250_TRACE_FRAME
    if(d->batchTrace){
        header->magic=J250_RENDER_DIAG_MAGIC;
        header->reserved[0]=reason;
        header->reserved[1]=d->uploadBytes;
        d->uploadBytes=0;
    }
#else
    (void)reason;
#endif
    d->stagedDraws=d->stagedEntries=0;
    d->failure=d->cb->pfnRenderCb(d->rt,&r);
    if(SUCCEEDED(d->failure)&&!buffers(d,r.pNewCommandBuffer,r.NewCommandBufferSize,
                                      r.pNewAllocationList,r.NewAllocationListSize))d->failure=E_FAIL;
    if(FAILED(d->failure)){fail(d,d->failure);return FALSE;}
    return TRUE;
}
static BOOL drainDraws(Device *d){return drainBatch(d,JBR_OTHER);}
static void submitRect(Device *d,Texture *dst,Texture *src,UINT pixel,UINT x,UINT y,UINT dx,UINT dy,UINT wdt,UINT hgt)
{
    if(!drainBatch(d,JBR_CLEAR))return;
    Batch batch={0};
    D3DDDICB_RENDER request={0};
    UINT *w=batch.command.word;
    if(FAILED(d->failure)){fail(d,d->failure);return;}
    if(dst->offered||(src&&src->offered)){fail(d,E_INVALIDARG);return;}
    batch.header.magic=J250_RENDER_USER_BATCH_MAGIC;
    batch.header.version=J250_RENDER_USER_ABI_VERSION;
    batch.header.total_bytes=sizeof(batch);
    batch.header.command_count=1;
    w[1]=sizeof(batch.command);
    request.NumAllocations=src?2:1;
    memset(d->list,0,request.NumAllocations*sizeof(*d->list));
    if(src){
        w[0]=J250_RENDER_COPY_TEXTURE2D;w[3]=1;
        w[6]=x;w[7]=y;w[8]=dx;w[9]=dy;w[10]=wdt;w[11]=hgt;
        d->list[0].hAllocation=src->allocation;
    }else{
        w[0]=J250_RENDER_CLEAR_TEXTURE2D;
        w[4]=dx;w[5]=dy;w[6]=wdt;w[7]=hgt;w[8]=pixel;
    }
    d->list[!!src].hAllocation=dst->allocation;
    d->list[!!src].WriteOperation=1;
    memcpy(d->commands,&batch,sizeof(batch));
    request.hContext=d->context;request.CommandLength=sizeof(batch);
    d->failure=d->cb->pfnRenderCb(d->rt,&request);
    /* Once submitted, never reuse a buffer on an ambiguous result. */
    if(SUCCEEDED(d->failure) && !buffers(d,request.pNewCommandBuffer,request.NewCommandBufferSize,
        request.pNewAllocationList,request.NewAllocationListSize))d->failure=E_FAIL;
    if(FAILED(d->failure))fail(d,d->failure);
}

static void send(Device *d,Texture *dst,Texture *src,UINT pixel)
{
    submitRect(d,dst,src,pixel,0,0,0,0,dst->width,dst->height);
}
static BOOL bufferRange(const Texture *t,const D3D10_DDI_BOX *b,UINT *offset,UINT *bytes)
{
    *offset=0;*bytes=t->byteCount;
    if(!b)return TRUE;
    if(b->top||b->front||b->bottom!=1||b->back!=1||b->left<0||b->left>=b->right||
       (UINT)b->right>t->byteCount)return FALSE;
    *offset=(UINT)b->left;*bytes=(UINT)b->right-*offset;return TRUE;
}
static BOOL boxFits(UINT width,UINT height,const D3D10_DDI_BOX *b)
{
    return !b||(!b->front&&b->back==1&&b->left>=0&&b->top>=0&&b->left<b->right&&b->top<b->bottom&&
           (UINT)b->right<=width&&(UINT)b->bottom<=height);
}
static BOOL box2D(const Texture *t,const D3D10_DDI_BOX *b)
{return boxFits(t->width,t->height,b);}
static void APIENTRY copyRegion(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE dest,UINT ds,
    UINT dx,UINT dy,UINT dz,D3D10DDI_HRESOURCE source,UINT ss,const D3D10_DDI_BOX *box)
{
    Device *d=h.pDrvPrivate;
    Texture *dst=dest.pDrvPrivate,*src=source.pDrvPrivate;
    if(dst&&src&&(dst->isDepth||src->isDepth)){
        if(ds||ss||dx||dy||dz||box||dst==src||!dst->isDepth||!src->isDepth||dst->owner!=d||src->owner!=d||
           dst->mapped||src->mapped||dst->format!=src->format||dst->width!=src->width||dst->height!=src->height){fail(d,E_INVALIDARG);return;}
        memcpy(dst->buffer,src->buffer,src->byteCount);dst->gpuCurrent=0;return;
    }
    if(dst&&src&&(dst->isBuffer||src->isBuffer)){
        UINT off,bytes;
        if(ds||ss||dy||dz||dst==src||!dst->isBuffer||!src->isBuffer||dst->owner!=d||src->owner!=d||
           dst->mapped||src->mapped||dst->usage==D3D10_DDI_USAGE_IMMUTABLE||
           !bufferRange(src,box,&off,&bytes)||dx>dst->byteCount||bytes>dst->byteCount-dx||
           ((dst->bind&D3D10_DDI_BIND_CONSTANT_BUFFER)&&(dx||bytes!=dst->byteCount))){fail(d,E_INVALIDARG);return;}
        memcpy(dst->buffer+dx,src->buffer+off,bytes);dst->gpuCurrent=0;return;
    }
    if(ds||ss||dz||!dst||!src||dst==src||dst->owner!=d||src->owner!=d||
       !dst->allocation||!src->allocation||dst->mapped||src->mapped||dst->offered||src->offered||dst->usage==D3D10_DDI_USAGE_IMMUTABLE||src->format!=dst->format||
       src->expandedRG8!=dst->expandedRG8||!box2D(src,box)){fail(d,E_INVALIDARG);return;}
    UINT w=box?(UINT)(box->right-box->left):src->width,hgt=box?(UINT)(box->bottom-box->top):src->height;
    if(dx>dst->width||dy>dst->height||w>dst->width-dx||hgt>dst->height-dy){fail(d,E_INVALIDARG);return;}
    if(dst->volumeDepth||src->volumeDepth){
        if(box||dy||src->volumeDepth!=dst->volumeDepth||dst->height!=src->height){fail(d,E_NOTIMPL);return;}
        hgt*=src->volumeDepth;
    }
    dst->history=dst->cleared=0;
    submitRect(d,dst,src,0,box?box->left:0,box?box->top:0,dx,dy,w,hgt);
}
static HRESULT releaseMap(Device *d,Texture *t)
{
    D3DDDICB_UNLOCK u={0};
    u.NumAllocations=1;u.phAllocations=&t->allocation;
    if(t->width==1024)frameStep(d,4);
    HRESULT hr=d->cb->pfnUnlockCb(d->rt,&u);
    if(t->width==1024)frameStep(d,5);
    if(FAILED(hr))d->failure=hr;
    else t->mapped=0;
    return hr;
}
static BOOL dxgiToWireFormat(DXGI_FORMAT f,UINT *wire,UINT *bpp,UINT *isBc);
static HRESULT lockTexture(Device *d,Texture *t,UINT access,UINT flags,D3D10DDI_MAPPED_SUBRESOURCE *out)
{
    D3DDDICB_LOCK lock={0};
    if(!drainBatch(d,JBR_MAP))return d->failure;
    if(FAILED(d->failure))return d->failure;
    if(!d->cb->pfnLockCb||!d->cb->pfnUnlockCb)return DXGI_ERROR_UNSUPPORTED;
    if(t->mapped||t->offered||!t->allocation)return E_INVALIDARG;
    lock.hAllocation=t->allocation;lock.Flags.LockEntire=1;
    lock.Flags.WriteOnly=access==D3D10_DDI_CPU_ACCESS_WRITE;
    lock.Flags.ReadOnly=access==D3D10_DDI_CPU_ACCESS_READ;
    lock.Flags.DonotWait=!!(flags&D3D10_DDI_MAP_FLAG_DONOTWAIT);
    if(t->width==1024)frameStep(d,1);
    HRESULT hr=d->cb->pfnLockCb(d->rt,&lock);
    if(t->width==1024)frameStep(d,FAILED(hr)?2:3);
    if(FAILED(hr))return hr;
    if(!lock.hAllocation){d->failure=E_FAIL;return E_FAIL;}
    t->allocation=lock.hAllocation;t->mapped=access;
    if(!lock.pData){hr=releaseMap(d,t);return FAILED(hr)?hr:E_FAIL;}
    UINT bpp=4u,isBc=0u;
    dxgiToWireFormat(t->format,NULL,&bpp,&isBc);
    UINT rowElems=isBc?((t->width+3u)>>2):t->width;
    UINT rowCount=isBc?((t->height+3u)>>2):t->height;
    out->pData=lock.pData;out->RowPitch=(rowElems*bpp+J250_RENDER_ROW_ALIGNMENT-1u)&~(J250_RENDER_ROW_ALIGNMENT-1u);
    out->DepthPitch=out->RowPitch*rowCount;
    if(access&D3D10_DDI_CPU_ACCESS_WRITE)t->history=t->cleared=0;
    return S_OK;
}
static void APIENTRY mapTexture(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r,UINT sub,
    D3D10_DDI_MAP mode,UINT flags,D3D10DDI_MAPPED_SUBRESOURCE *out)
{
    Device *d=h.pDrvPrivate;Texture *t=r.pDrvPrivate;
    if(out)memset(out,0,sizeof(*out));
    UINT access=mode==D3D10_DDI_MAP_READ?2:mode==D3D10_DDI_MAP_WRITE?1:mode==D3D10_DDI_MAP_READWRITE?3:0;
    if(t&&t->isBuffer){
        if(!out||t->owner!=d||sub||t->mapped||(flags&~D3D10_DDI_MAP_FLAG_MASK)){fail(d,E_INVALIDARG);return;}
        if(t->usage==D3D10_DDI_USAGE_DYNAMIC){
            if(mode!=D3D10_DDI_MAP_WRITE_DISCARD&&(mode!=D3D10_DDI_MAP_WRITE_NOOVERWRITE||
               ((t->bind&D3D10_DDI_BIND_CONSTANT_BUFFER)&&
                d->ddiInterface==D3D11_0_DDI_INTERFACE_VERSION))){fail(d,E_INVALIDARG);return;}
            access=D3D10_DDI_CPU_ACCESS_WRITE;
        }else if(t->usage!=D3D10_DDI_USAGE_STAGING||!access||(access&~t->access)){fail(d,E_INVALIDARG);return;}
        t->gpuCurrent=0;t->mapped=access;out->pData=t->buffer;out->RowPitch=out->DepthPitch=t->byteCount;return;
    }
    if(!out||!t||t->owner!=d||sub||(flags&~D3D10_DDI_MAP_FLAG_MASK)){
        fail(d,E_INVALIDARG);return;
    }
    /* No renaming is advertised by KMD. A dynamic texture discard takes a
     * synchronized whole-allocation write lock instead; the old contents
     * become undefined, and DONOTWAIT is passed through to VidMm. */
    if(t->usage==D3D10_DDI_USAGE_DYNAMIC){
        if(mode!=D3D10_DDI_MAP_WRITE_DISCARD||t->access!=D3D10_DDI_CPU_ACCESS_WRITE){fail(d,E_INVALIDARG);return;}
        access=D3D10_DDI_CPU_ACCESS_WRITE;
    }else if(t->usage!=D3D10_DDI_USAGE_STAGING||!access||(access&~t->access)){fail(d,E_INVALIDARG);return;}
    HRESULT hr=lockTexture(d,t,access,flags,out);
    if(FAILED(hr))fail(d,hr);
}
static void APIENTRY unmapTexture(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r,UINT sub)
{
    Device *d=h.pDrvPrivate;Texture *t=r.pDrvPrivate;
    if(!t||t->owner!=d||sub||!t->mapped){fail(d,E_INVALIDARG);return;}
    if(t->isBuffer){t->mapped=0;return;}
    HRESULT hr=releaseMap(d,t);
    if(FAILED(hr))fail(d,hr);
}
static BOOL dxgiToWireFormat(DXGI_FORMAT f,UINT *wire,UINT *bpp,UINT *isBc);
static HRESULT uploadPixels(Device *d,Texture *t,UINT sub,const D3D10_DDI_BOX *box,const void *pixels,UINT stride)
{
    D3D10DDI_MAPPED_SUBRESOURCE map={0};
    UINT bpp=4u,isBc=0u;
    if(!t||t->owner!=d||!pixels||sub>=t->levels||!t->allocation||t->mapped)return E_INVALIDARG;
    if(!dxgiToWireFormat(t->format,NULL,&bpp,&isBc))return E_INVALIDARG;
    /* Single-slice texture layout matches make_layout in the render core.
     * LockEntire returns the allocation base, not the selected mip. */
    UINT width=t->width,height=t->height,offset=0,pitch;
    for(UINT level=0;;level++){
        UINT cols=isBc?(width+3u)>>2:width;
        pitch=(cols*bpp+J250_RENDER_ROW_ALIGNMENT-1u)&~(J250_RENDER_ROW_ALIGNMENT-1u);
        if(level==sub)break;
        offset+=pitch*(isBc?(height+3u)>>2:height);
        if(width>1)width>>=1;
        if(height>1)height>>=1;
    }
    if(!boxFits(width,height,box))return E_INVALIDARG;
    UINT x=box?box->left:0,y=box?box->top:0;
    UINT w=box?(UINT)box->right-x:width,h=box?(UINT)box->bottom-y:height;
    if(isBc&&((x&3u)||(y&3u)||((w&3u)&&x+w!=width)||((h&3u)&&y+h!=height)))return E_INVALIDARG;
    UINT rowElems=isBc?((w+3u)>>2):w, rowCount=isBc?((h+3u)>>2):h;
    UINT xOff=isBc?((x>>2)*bpp):(x*bpp), yOff=isBc?(y>>2):y;
    UINT bytes=(t->expandedRG8?2u:bpp)*rowElems;
    if(stride<bytes||(UINT64)(rowCount-1u)*stride+bytes>0xffffffffU)return E_INVALIDARG;
    HRESULT hr=lockTexture(d,t,D3D10_DDI_CPU_ACCESS_WRITE,0,&map);
    if(FAILED(hr))return hr;
    if(t->width==1024)frameStep(d,21);
    for(UINT i=0;i<rowCount;i++){
        BYTE *dst=(BYTE*)map.pData+offset+(yOff+i)*pitch+xOff;
        const BYTE *src=(const BYTE*)pixels+i*stride;
        if(t->expandedRG8){
            /* D3D supplies zero blue and unit alpha for missing channels.
             * Expand on upload so native RGBA8 filtering preserves both lanes. */
            for(UINT j=0;j<w;j++){
                dst[4*j]=src[2*j];dst[4*j+1]=src[2*j+1];
                dst[4*j+2]=0;dst[4*j+3]=255;
            }
        }else memcpy(dst,src,bytes);
    }
    if(t->width==1024)frameStep(d,22);
    return releaseMap(d,t);
}
static HRESULT uploadVolume(Device *d,Texture *t,const D3D10_DDI_BOX *box,
    const void *pixels,UINT row,UINT slice)
{
    D3D10_DDI_BOX b={0};
    b.right=t->width;b.bottom=t->height;b.back=t->volumeDepth;
    if(box)b=*box;
    if(!pixels||b.left<0||b.top<0||b.front<0||b.left>=b.right||b.top>=b.bottom||b.front>=b.back||
       (UINT)b.right>t->width||(UINT)b.bottom>t->height||(UINT)b.back>t->volumeDepth)return E_INVALIDARG;
    UINT bytes=(b.right-b.left)*4u;
    UINT64 span=(UINT64)(b.bottom-b.top-1)*row+bytes;
    if(row<bytes||(b.back-b.front>1&&slice<span)||span+(UINT64)(b.back-b.front-1)*slice>0xffffffffu)return E_INVALIDARG;
    D3D10DDI_MAPPED_SUBRESOURCE map={0};
    HRESULT hr=lockTexture(d,t,D3D10_DDI_CPU_ACCESS_WRITE,0,&map);
    if(FAILED(hr))return hr;
    for(int z=b.front;z<b.back;z++)for(int y=b.top;y<b.bottom;y++)
        memcpy((BYTE*)map.pData+z*map.DepthPitch+y*map.RowPitch+b.left*4u,
               (const BYTE*)pixels+(z-b.front)*slice+(y-b.top)*row,bytes);
    return releaseMap(d,t);
}
static void APIENTRY updatePixels(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r,UINT sub,
    const D3D10_DDI_BOX *box,const void *pixels,UINT stride,UINT depth)
{
    Device *d=h.pDrvPrivate;Texture *t=r.pDrvPrivate;
    (void)depth;
    if(t&&t->isBuffer){
        UINT off,bytes;
        if(t->owner!=d||sub||!pixels||t->mapped||t->usage!=D3D10_DDI_USAGE_DEFAULT||
           !bufferRange(t,box,&off,&bytes)||((t->bind&D3D10_DDI_BIND_CONSTANT_BUFFER)&&box)){
            fail(d,E_INVALIDARG);return;}
        memcpy(t->buffer+off,pixels,bytes);t->gpuCurrent=0;return;
    }
    if(!t||t->usage!=D3D10_DDI_USAGE_DEFAULT){fail(d,E_INVALIDARG);return;}
    if(t->owner!=d||sub>=t->levels){fail(d,E_INVALIDARG);return;}
    HRESULT hr=t->volumeDepth?uploadVolume(d,t,box,pixels,stride,depth):uploadPixels(d,t,sub,box,pixels,stride);
    if(FAILED(hr))fail(d,hr);
}
/* Storage for typeless color resources. The view validators still require
 * the matching UNORM interpretation; never reinterpret channel order. */
static DXGI_FORMAT storageFormat(DXGI_FORMAT f)
{
    switch(f){
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R8_TYPELESS:return DXGI_FORMAT_R8_UNORM;
    default:return f;
    }
}
static BOOL dxgiToWireFormat(DXGI_FORMAT f,UINT *wire,UINT *bpp,UINT *isBc)
{
    UINT w=0,b=4,bc=0;
    switch(f){
    case DXGI_FORMAT_B8G8R8A8_UNORM:w=J250_RENDER_FORMAT_BGRA8;break;
    case DXGI_FORMAT_B8G8R8X8_UNORM:w=J250_RENDER_FORMAT_BGRX8;break;
    case DXGI_FORMAT_R8G8B8A8_UNORM:w=J250_RENDER_FORMAT_RGBA8;break;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:w=J250_RENDER_FORMAT_BGRA8_SRGB;break;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:w=J250_RENDER_FORMAT_RGBA8_SRGB;break;
    case DXGI_FORMAT_A8_UNORM:w=J250_RENDER_FORMAT_A8;b=1;break;
    case DXGI_FORMAT_R8_UNORM:w=J250_RENDER_FORMAT_R8;b=1;break;
    case DXGI_FORMAT_B5G6R5_UNORM:w=J250_RENDER_FORMAT_B5G6R5;b=2;break;
    case DXGI_FORMAT_B5G5R5A1_UNORM:w=J250_RENDER_FORMAT_B5G5R5A1;b=2;break;
    case DXGI_FORMAT_R16G16_FLOAT:w=J250_RENDER_FORMAT_R16G16F;b=4;break;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:w=J250_RENDER_FORMAT_R16G16B16A16F;b=8;break;
    case DXGI_FORMAT_R32_FLOAT:w=J250_RENDER_FORMAT_R32F;b=4;break;
    case DXGI_FORMAT_R32G32B32A32_FLOAT:w=J250_RENDER_FORMAT_R32G32B32A32F;b=16;break;
    case DXGI_FORMAT_R10G10B10A2_UNORM:w=J250_RENDER_FORMAT_R10G10B10A2;b=4;break;
    case DXGI_FORMAT_BC1_UNORM:case DXGI_FORMAT_BC1_UNORM_SRGB:w=J250_RENDER_FORMAT_BC1;b=8;bc=1;break;
    case DXGI_FORMAT_BC2_UNORM:case DXGI_FORMAT_BC2_UNORM_SRGB:w=J250_RENDER_FORMAT_BC2;b=16;bc=1;break;
    case DXGI_FORMAT_BC3_UNORM:case DXGI_FORMAT_BC3_UNORM_SRGB:w=J250_RENDER_FORMAT_BC3;b=16;bc=1;break;
    default:return FALSE;
    }
    if(wire)*wire=w;
    if(bpp)*bpp=b;
    if(isBc)*isBc=bc;
    return TRUE;
}
static DXGI_FORMAT wireToDxgiFormat(UINT w)
{
    switch(w){
    case J250_RENDER_FORMAT_BGRA8:return DXGI_FORMAT_B8G8R8A8_UNORM;
    case J250_RENDER_FORMAT_BGRX8:return DXGI_FORMAT_B8G8R8X8_UNORM;
    case J250_RENDER_FORMAT_RGBA8:return DXGI_FORMAT_R8G8B8A8_UNORM;
    case J250_RENDER_FORMAT_BGRA8_SRGB:return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case J250_RENDER_FORMAT_RGBA8_SRGB:return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case J250_RENDER_FORMAT_A8:return DXGI_FORMAT_A8_UNORM;
    case J250_RENDER_FORMAT_R8:return DXGI_FORMAT_R8_UNORM;
    case J250_RENDER_FORMAT_B5G6R5:return DXGI_FORMAT_B5G6R5_UNORM;
    case J250_RENDER_FORMAT_B5G5R5A1:return DXGI_FORMAT_B5G5R5A1_UNORM;
    case J250_RENDER_FORMAT_R16G16F:return DXGI_FORMAT_R16G16_FLOAT;
    case J250_RENDER_FORMAT_R16G16B16A16F:return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case J250_RENDER_FORMAT_R32F:return DXGI_FORMAT_R32_FLOAT;
    case J250_RENDER_FORMAT_R32G32B32A32F:return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case J250_RENDER_FORMAT_R10G10B10A2:return DXGI_FORMAT_R10G10B10A2_UNORM;
    case J250_RENDER_FORMAT_BC1:return DXGI_FORMAT_BC1_UNORM;
    case J250_RENDER_FORMAT_BC2:return DXGI_FORMAT_BC2_UNORM;
    case J250_RENDER_FORMAT_BC3:return DXGI_FORMAT_BC3_UNORM;
    default:return DXGI_FORMAT_UNKNOWN;
    }
}
static BOOL colorFormat(DXGI_FORMAT f){return dxgiToWireFormat(f,NULL,NULL,NULL);}
static UINT colorLayout(DXGI_FORMAT f){
    if(f==DXGI_FORMAT_A8_UNORM)return J250_SW_A8;
    if(f==DXGI_FORMAT_R8_UNORM)return J250_SW_R8;
    return f==DXGI_FORMAT_B8G8R8X8_UNORM?2u:f==DXGI_FORMAT_B8G8R8A8_UNORM?1u:0u;
}
static BOOL depthFormat(DXGI_FORMAT f){return f==DXGI_FORMAT_D16_UNORM||f==DXGI_FORMAT_D32_FLOAT||f==DXGI_FORMAT_D24_UNORM_S8_UINT;}
static UINT depthBytes(const D3D11DDIARG_CREATERESOURCE *a)
{
    if(!a||!a->pMipInfoList||a->ResourceDimension!=D3D10DDIRESOURCE_TEXTURE2D||!depthFormat(a->Format))return 0;
    UINT w=a->pMipInfoList->TexelWidth,h=a->pMipInfoList->TexelHeight;
    return w&&h&&w<=4096&&h<=4096?w*h*4u:0;
}
static SIZE_T APIENTRY textureSize(D3D10DDI_HDEVICE h,const D3D11DDIARG_CREATERESOURCE *a)
{
    traceStep(((Device*)h.pDrvPrivate)->traceHandle,29);
    if(a&&a->pMipInfoList&&a->pMipInfoList->TexelWidth==1024)frameStep(((Device*)h.pDrvPrivate),19);
    (void)h;
    if(a&&depthFormat(a->Format)){UINT bytes=depthBytes(a);return bytes?sizeof(Texture)+(SIZE_T)bytes:0;}
    if(a&&a->ResourceDimension==D3D10DDIRESOURCE_BUFFER&&a->pMipInfoList){
        UINT n=a->pMipInfoList->TexelWidth;
        if(n>J250_MAX_BUFFER_BYTES)return 0;
        if(n>sizeof(((Texture*)0)->vertices))return sizeof(Texture)+(SIZE_T)n;
    }
    return sizeof(Texture);
}
static void APIENTRY createTexture(D3D10DDI_HDEVICE h,const D3D11DDIARG_CREATERESOURCE *a,
    D3D10DDI_HRESOURCE out,D3D10DDI_HRTRESOURCE rt)
{
    Device *d=h.pDrvPrivate; Texture *t=out.pDrvPrivate;
    if(a&&a->pMipInfoList&&(a->BindFlags&D3D10_DDI_BIND_PRESENT))
        j2log("swap",a->pMipInfoList->TexelWidth,a->pMipInfoList->TexelHeight,
              a->pPrimaryDesc?(a->pPrimaryDesc->ModeDesc.Rotation<<16)|a->pPrimaryDesc->Flags:0);
    struct j250_render_resource_desc desc={0};
    J250_PRIMARY_DESC primary={0};
    D3DDDICB_ALLOCATE alloc={0};
    D3DDDI_ALLOCATIONINFO2 info={0};
    info.VidPnSourceId=D3DDDI_ID_NOTAPPLICABLE;
    HRESULT hr;
    if(!t){fail(d,E_INVALIDARG);return;}
    memset(t,0,sizeof(*t));
    if(a && a->ResourceDimension==D3D10DDIRESOURCE_BUFFER){
        UINT n=a->pMipInfoList?a->pMipInfoList->TexelWidth:0;
        UINT bind=a->BindFlags,usage=a->Usage,access=a->MapFlags;
        const void *initial=a->pInitialDataUP?a->pInitialDataUP->pSysMem:NULL;
        UINT allowed=D3D10_DDI_BIND_VERTEX_BUFFER|D3D10_DDI_BIND_INDEX_BUFFER|D3D10_DDI_BIND_CONSTANT_BUFFER;
        if(!n||n>J250_MAX_BUFFER_BYTES||a->MipLevels!=1||a->ArraySize!=1||
           (a->MiscFlags&~D3D11_DDI_RESOURCE_MISC_DRAWINDIRECT_ARGS)||
           (a->MiscFlags&&(usage!=D3D10_DDI_USAGE_DEFAULT||(bind&D3D10_DDI_BIND_CONSTANT_BUFFER)))||
           a->pPrimaryDesc||a->Format!=DXGI_FORMAT_UNKNOWN||a->ByteStride||
           (bind&~allowed)||((bind&D3D10_DDI_BIND_CONSTANT_BUFFER)&&
           (bind!=D3D10_DDI_BIND_CONSTANT_BUFFER||(n&15u)||
            (n>65536u&&d->ddiInterface==D3D11_0_DDI_INTERFACE_VERSION)))||
           (a->pInitialDataUP&&!initial)||
           (usage==D3D10_DDI_USAGE_IMMUTABLE?(!initial||access||!bind):
            usage==D3D10_DDI_USAGE_DEFAULT?access!=0:
            usage==D3D10_DDI_USAGE_DYNAMIC?(access!=D3D10_DDI_CPU_ACCESS_WRITE||!bind):
            usage==D3D10_DDI_USAGE_STAGING?(!access||(access&~D3D10_DDI_CPU_ACCESS_MASK)||bind):TRUE)){
            fail(d,E_INVALIDARG);return;
        }
        t->byteCount=n;t->isBuffer=1;t->usage=usage;t->access=access;t->misc=a->MiscFlags;
        t->buffer=n<=sizeof(t->vertices)?(BYTE*)t->vertices:(BYTE*)(t+1);
        if(initial)memcpy(t->buffer,initial,n);else memset(t->buffer,0,n);
        t->bind=bind;t->owner=d;return;
    }
    if(a&&depthFormat(a->Format)){
        UINT bytes=depthBytes(a);
        if(!bytes||a->MipLevels!=1||a->ArraySize!=1||a->SampleDesc.Count!=1||a->SampleDesc.Quality||
           a->pMipInfoList->TexelDepth!=1||a->BindFlags!=D3D10_DDI_BIND_DEPTH_STENCIL||
           a->Usage!=D3D10_DDI_USAGE_DEFAULT||a->MapFlags||a->MiscFlags||a->ByteStride||a->pPrimaryDesc||a->pInitialDataUP){
            fail(d,E_NOTIMPL);return;
        }
        t->owner=d;t->isDepth=1;t->format=a->Format;t->bind=a->BindFlags;t->usage=a->Usage;
        t->width=a->pMipInfoList->TexelWidth;t->height=a->pMipInfoList->TexelHeight;
        t->levels=1;t->arraySize=1;
        t->byteCount=bytes;t->buffer=(BYTE*)(t+1);memset(t->buffer,0,bytes);
        if(rt.handle&&d->cb->pfnAllocateCb){
            desc.size=sizeof(desc);desc.version=J250_RENDER_ABI_VERSION;
            desc.kind=J250_RENDER_TEXTURE2D;
            desc.format=a->Format==DXGI_FORMAT_D16_UNORM?J250_RENDER_FORMAT_D16:
                        a->Format==DXGI_FORMAT_D32_FLOAT?J250_RENDER_FORMAT_D32F:J250_RENDER_FORMAT_D24S8;
            desc.width=t->width;desc.height=t->height;desc.levels=1;desc.array_size=1;
            desc.bind_flags=J250_RENDER_BIND_DEPTH_STENCIL|J250_RENDER_BIND_COPY_SOURCE|J250_RENDER_BIND_COPY_DESTINATION;
            info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=sizeof(desc);
            alloc.hResource=rt.handle;alloc.pAllocationInfo2=&info;alloc.NumAllocations=1;
            if(SUCCEEDED(d->cb->pfnAllocateCb(d->rt,&alloc))&&info.hAllocation){
                t->rt=rt.handle;t->allocation=info.hAllocation;
            }
        }
        return;
    }
    /* Single-level BGRA volumes use vertically stacked slices in one allocation. */
    BOOL volume=a&&a->ResourceDimension==D3D10DDIRESOURCE_TEXTURE3D;
    if(!rt.handle || !a || !a->pMipInfoList || (!volume&&a->ResourceDimension!=D3D10DDIRESOURCE_TEXTURE2D) ||
       !a->MipLevels || a->MipLevels>J250_RENDER_MAX_LEVELS || a->ArraySize!=1 || a->SampleDesc.Count!=1 || a->SampleDesc.Quality ||
       (a->Usage==D3D10_DDI_USAGE_STAGING?
          (!a->MapFlags||(a->MapFlags&~D3D10_DDI_CPU_ACCESS_MASK)||a->BindFlags||a->MiscFlags):
        a->Usage==D3D10_DDI_USAGE_DYNAMIC?
          (a->MapFlags!=D3D10_DDI_CPU_ACCESS_WRITE||a->BindFlags!=D3D10_DDI_BIND_SHADER_RESOURCE||a->MiscFlags):
        a->Usage==D3D10_DDI_USAGE_IMMUTABLE?
          (a->MapFlags||a->BindFlags!=D3D10_DDI_BIND_SHADER_RESOURCE||a->MiscFlags||!a->pInitialDataUP):
          (a->Usage!=D3D10_DDI_USAGE_DEFAULT||a->MapFlags)) ||
        /* Discard permits dropping contents after Present. Keeping them
         * until the next write is valid and preserves queued reads. */
        (a->MiscFlags&~(D3D10_DDI_RESOURCE_MISC_SHARED|D3D10_DDI_RESOURCE_MISC_DISCARD_ON_PRESENT)) ||
        ((a->MiscFlags&D3D10_DDI_RESOURCE_MISC_DISCARD_ON_PRESENT)&&!(a->BindFlags&D3D10_DDI_BIND_PRESENT)) ||
       (a->BindFlags&~(D3D10_DDI_BIND_RENDER_TARGET|D3D10_DDI_BIND_PRESENT|D3D10_DDI_BIND_SHADER_RESOURCE))){
        if(a){
            j2log("invalidTex",a->Usage,a->MapFlags,a->ResourceDimension);
            j2log("layout",a->MipLevels,a->ArraySize,a->SampleDesc.Count);
        }
        fail(d,E_INVALIDARG);return;
    }
    desc.width=a->pMipInfoList->TexelWidth;desc.height=a->pMipInfoList->TexelHeight;
    UINT slices=a->pMipInfoList->TexelDepth;
    if(!desc.width || !desc.height || desc.width>4096 || desc.height>4096 ||
       !slices||(UINT64)slices*desc.height>4096||(!volume&&slices!=1)){fail(d,E_INVALIDARG);return;}
    if(volume){
        j2log("volume",desc.width,desc.height,slices);
        if(a->MipLevels!=1||a->Format!=DXGI_FORMAT_B8G8R8A8_UNORM||a->MiscFlags||
           a->BindFlags!=D3D10_DDI_BIND_SHADER_RESOURCE||a->MapFlags||a->pPrimaryDesc){fail(d,E_NOTIMPL);return;}
    }
    UINT fmtWire=0,fmtBpp=0,fmtBc=0;
    DXGI_FORMAT storage=storageFormat(a->Format);
    BOOL rg8=a->Format==DXGI_FORMAT_R8G8_UNORM;
    if(rg8){
        if(volume||a->MapFlags||a->MiscFlags||a->pPrimaryDesc||
           a->BindFlags!=D3D10_DDI_BIND_SHADER_RESOURCE||
           (a->Usage!=D3D10_DDI_USAGE_DEFAULT&&a->Usage!=D3D10_DDI_USAGE_IMMUTABLE)){
            fail(d,E_INVALIDARG);return;
        }
        storage=DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    if(!dxgiToWireFormat(storage,&fmtWire,&fmtBpp,&fmtBc)){
        j2log("fmtReject",a->Format,(desc.width<<16)|desc.height,(a->BindFlags<<16)|a->Usage);
#ifdef J250_WP81_TRACE
        failAt(d,E_INVALIDARG,2048u|((UINT)a->Format&255u)|((a->BindFlags&D3D10_DDI_BIND_RENDER_TARGET)?256u:0u));
#else
        fail(d,E_INVALIDARG);
#endif
        return;
    }
    if(storage!=a->Format&&a->pPrimaryDesc){fail(d,E_INVALIDARG);return;}
    if((fmtBc||storage==DXGI_FORMAT_R8_UNORM)&&(a->BindFlags&D3D10_DDI_BIND_RENDER_TARGET)){fail(d,E_INVALIDARG);return;}
    if(a->pInitialDataUP){
        UINT rowElems=fmtBc?((desc.width+3u)>>2):desc.width;
        UINT rowCount=fmtBc?((desc.height+3u)>>2):desc.height;
        UINT minPitch=rowElems*(rg8?2u:fmtBpp);
        if(!a->pInitialDataUP->pSysMem||a->pInitialDataUP->SysMemPitch<minPitch||
           (UINT64)(rowCount-1u)*a->pInitialDataUP->SysMemPitch+minPitch>0xffffffffU){fail(d,E_INVALIDARG);return;}
    }
    desc.height*=slices;
    desc.format=fmtWire;
    desc.size=sizeof(desc);desc.version=J250_RENDER_ABI_VERSION;
    desc.kind=J250_RENDER_TEXTURE2D;desc.levels=a->MipLevels;desc.array_size=1;
    desc.bind_flags=J250_RENDER_BIND_COPY_SOURCE|J250_RENDER_BIND_COPY_DESTINATION;
    if(a->BindFlags&(D3D10_DDI_BIND_SHADER_RESOURCE|D3D10_DDI_BIND_PRESENT))desc.bind_flags|=J250_RENDER_BIND_SHADER_RESOURCE;
    if(a->BindFlags&D3D10_DDI_BIND_RENDER_TARGET)desc.bind_flags|=J250_RENDER_BIND_RENDER_TARGET;
    info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=sizeof(desc);
    if(a->pPrimaryDesc){
        DXGI_DDI_PRIMARY_DESC *m=a->pPrimaryDesc;
        if(!(a->BindFlags&D3D10_DDI_BIND_PRESENT)||m->VidPnSourceId||
           m->ModeDesc.Width!=desc.width||m->ModeDesc.Height!=desc.height||
           m->ModeDesc.Format!=a->Format||(desc.format!=J250_RENDER_FORMAT_BGRA8&&desc.format!=J250_RENDER_FORMAT_BGRX8)||
           !j250_primary_size(desc.width,desc.height)||
           (m->ModeDesc.RefreshRate.Numerator&&
            m->ModeDesc.RefreshRate.Numerator!=60ULL*m->ModeDesc.RefreshRate.Denominator)){
            fail(d,E_INVALIDARG);return;
        }
#ifdef J250_WP81
        /* Optional swap-chain surfaces can be presented by blitting to
         * the existing scanout instead of creating another primary. */
        if(m->Flags&DXGI_DDI_PRIMARY_OPTIONAL){
            m->DriverFlags=DXGI_DDI_PRIMARY_DRIVER_FLAG_NO_SCANOUT;
        }else
#endif
        {
            primary.Desc=desc;primary.Tag=PRIMARY_TAG;
            primary.Rotation=m->ModeDesc.Rotation;
            d->modeRotation=primary.Rotation;
            info.pPrivateDriverData=&primary;info.PrivateDriverDataSize=sizeof(primary);
            info.Flags.Primary=1;info.VidPnSourceId=0;m->DriverFlags=0;
        }
    }
    alloc.hResource=rt.handle;alloc.pAllocationInfo2=&info;alloc.NumAllocations=1;
    hr=d->cb->pfnAllocateCb(d->rt,&alloc);
#ifdef J250_TRACE_ALLOC
    if(FAILED(hr)){
        UINT callback=(UINT)(UINT_PTR)d->cb->pfnAllocateCb;
        UINT ddi=callback-(UINT)(UINT_PTR)GetModuleHandleW(L"d3d11.dll");
        UINT dxgi=callback-(UINT)(UINT_PTR)GetModuleHandleW(L"dxgi.dll");
        UINT diagnostic=(ddi<0xc0000u?ddi:dxgi<0x60000u?dxgi|0x100000u:0x200000u|(callback&0xffffu)) |
            ((a->pPrimaryDesc?(a->pPrimaryDesc->Flags&7u):0u)<<22) |
            (info.hAllocation?1u<<25:0) | (alloc.hKMResource?1u<<26:0) |
            (a->Format==DXGI_FORMAT_B8G8R8A8_UNORM?1u<<27:0) | 0x80000000u;
        for(UINT i=0;i<32;i++)if(diagnostic&(1u<<i))traceBit(d->traceHandle,i);
    }
#endif
    if(FAILED(hr)){
#if defined(J250_WP81_TRACE) && defined(J250_TRACE_FRAME)
        /* Identify the resource behind a retry loop, even when dxgi returns
         * only E_FAIL. Zero dimensions denote values above 2047. */
        if(!d->firstErrorLine){
            d->firstErrorLine=__LINE__;
            traceBit(d->traceHandle,30);
            UINT key=(desc.width<2048?desc.width:0u)|((desc.height<2048?desc.height:0u)<<11)|
                     (((UINT)a->Format&127u)<<22)|((a->MiscFlags&D3D10_DDI_RESOURCE_MISC_SHARED)?1u<<29:0);
            for(UINT bit=0;bit<30;bit++)if(key&(1u<<bit))traceBit(d->traceHandle,bit);
        }
        d->error(d->layer,hr);
#else
        fail(d,hr);
#endif
        return;
    }
    if(!info.hAllocation){
        D3DDDICB_DEALLOCATE cleanup={0};cleanup.hResource=rt.handle;
        d->cb->pfnDeallocateCb(d->rt,&cleanup);fail(d,E_FAIL);return;
    }
    t->owner=d;t->rt=rt.handle;t->allocation=info.hAllocation;
    if(desc.width==1024)frameStep(d,8);
    if(a->pPrimaryDesc)frameStep(d,0);
    t->width=desc.width;t->height=a->pMipInfoList->TexelHeight;t->levels=desc.levels;t->arraySize=desc.array_size;
    t->volumeDepth=volume?slices:0;
    t->expandedRG8=rg8;
    t->format=storage;t->bind=a->BindFlags;t->access=a->MapFlags;t->usage=a->Usage;
    t->misc=a->MiscFlags;
    if(a->pInitialDataUP){
        if(t->width==1024)frameStep(d,18);
        for(UINT level=0;level<t->levels;level++){
            hr=volume?uploadVolume(d,t,NULL,a->pInitialDataUP->pSysMem,a->pInitialDataUP->SysMemPitch,a->pInitialDataUP->SysMemSlicePitch):
                uploadPixels(d,t,level,NULL,a->pInitialDataUP[level].pSysMem,a->pInitialDataUP[level].SysMemPitch);
            if(FAILED(hr))break;
        }
        if(FAILED(hr)){
            /* An ambiguous unlock failure is latched; retain the allocation
             * for device teardown rather than pretending a successful create. */
            if(!t->mapped){D3DDDICB_DEALLOCATE cleanup={0};cleanup.hResource=rt.handle;
                HRESULT released=d->cb->pfnDeallocateCb(d->rt,&cleanup);
                if(SUCCEEDED(released))memset(t,0,sizeof(*t));else d->failure=released;
            }
            fail(d,hr);
        }
    }
}
static SIZE_T APIENTRY openedSize(D3D10DDI_HDEVICE h,const D3D10DDIARG_OPENRESOURCE *a)
{(void)h;(void)a;return sizeof(Texture);}
static void APIENTRY openTexture(D3D10DDI_HDEVICE h,const D3D10DDIARG_OPENRESOURCE *a,
    D3D10DDI_HRESOURCE out,D3D10DDI_HRTRESOURCE rt)
{
    Device *d=h.pDrvPrivate;
    Texture *t=out.pDrvPrivate;
    J250_PRIMARY_DESC data={0};
    frameStep(d,9);
    const D3DDDI_OPENALLOCATIONINFO *info=a?a->pOpenAllocationInfo:NULL;
    const struct j250_render_resource_desc *r=&data.Desc;
    if(!t){fail(d,E_INVALIDARG);return;}
    memset(t,0,sizeof(*t));
    if(!info||!rt.handle||a->NumAllocations!=1||a->PrivateDriverDataSize||
       !info->hAllocation||!info->pPrivateDriverData||
       (info->PrivateDriverDataSize!=sizeof(data)&&info->PrivateDriverDataSize!=sizeof(*r))){
        fail(d,E_INVALIDARG);return;
    }
    memcpy(&data,info->pPrivateDriverData,info->PrivateDriverDataSize);
    if(r->size!=sizeof(*r)||r->version!=J250_RENDER_ABI_VERSION||r->kind!=J250_RENDER_TEXTURE2D||
       r->levels!=1||r->array_size!=1||!r->width||!r->height||r->width>4096||r->height>4096||
       r->byte_length||(info->PrivateDriverDataSize==sizeof(data)&&data.Tag!=PRIMARY_TAG)){
        fail(d,E_INVALIDARG);return;
    }
    t->format=wireToDxgiFormat(r->format);
    if(t->format==DXGI_FORMAT_UNKNOWN){fail(d,DXGI_ERROR_UNSUPPORTED);return;}
    t->allocation=info->hAllocation;t->rt=rt.handle;t->owner=d;t->width=r->width;t->height=r->height;
    t->misc=D3D10_DDI_RESOURCE_MISC_SHARED;
    if(r->bind_flags&J250_RENDER_BIND_RENDER_TARGET)t->bind=D3D10_DDI_BIND_RENDER_TARGET;
    if(r->bind_flags&J250_RENDER_BIND_SHADER_RESOURCE)t->bind|=D3D10_DDI_BIND_SHADER_RESOURCE;
    if(data.Tag==PRIMARY_TAG)t->bind|=D3D10_DDI_BIND_PRESENT;
    t->levels=r->levels;t->arraySize=r->array_size;
    frameStep(d,10);
}
static void APIENTRY destroyTexture(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE res)
{
    Device *d=h.pDrvPrivate; Texture *t=res.pDrvPrivate;
    D3DDDICB_DEALLOCATE a={0};HRESULT status;
    drainDraws(d);
    if(!t || t->owner!=d || t->views || t->mapped){fail(d,E_INVALIDARG);return;}
    if(t->isDepth){
        if(t->rt&&d->cb->pfnDeallocateCb){a.hResource=t->rt;d->cb->pfnDeallocateCb(d->rt,&a);}
        memset(t,0,sizeof(*t));return;
    }
    if(t->isBuffer){
        if(t->allocation && d->cb->pfnDeallocateCb){
            D3DDDICB_DEALLOCATE de={0};de.NumAllocations=1;de.HandleList=&t->allocation;
            d->cb->pfnDeallocateCb(d->rt,&de);
        }
        if(d->ib==t)d->ib=NULL;
        for(UINT i=0;i<J250_IA_SLOTS;i++)if(d->vb[i]==t)d->vb[i]=NULL;
        for(UINT stage=0;stage<2;stage++)for(UINT i=0;i<J250_VM_CB;i++)if(d->constant[stage][i]==t)d->constant[stage][i]=NULL;
        memset(t,0,sizeof(*t));return;
    }
    a.hResource=t->rt;status=d->cb->pfnDeallocateCb(d->rt,&a);
    if(FAILED(status)){fail(d,status);return;}
    memset(t,0,sizeof(*t));
}
static SIZE_T APIENTRY viewSize(D3D10DDI_HDEVICE h,const D3D10DDIARG_CREATERENDERTARGETVIEW *a)
{ (void)h;(void)a;return sizeof(View); }
static void APIENTRY createView(D3D10DDI_HDEVICE h,const D3D10DDIARG_CREATERENDERTARGETVIEW *a,
    D3D10DDI_HRENDERTARGETVIEW out,D3D10DDI_HRTRENDERTARGETVIEW rt)
{
    Device *d=h.pDrvPrivate;Texture *t=a?a->hDrvResource.pDrvPrivate:NULL;
    View *v=out.pDrvPrivate;(void)rt;
    frameStep(d,13);
    if(v)v->resource=NULL;
    if(!v || !t || t->owner!=d || !(t->bind&D3D10_DDI_BIND_RENDER_TARGET) || a->Format!=t->format ||
       a->ResourceDimension!=D3D10DDIRESOURCE_TEXTURE2D || a->Tex2D.MipSlice ||
       a->Tex2D.FirstArraySlice || a->Tex2D.ArraySize!=1 || t->views==0xffffffffu){
        fail(d,E_INVALIDARG);return;
    }
    v->flags=0;v->resource=t;t->views++;
}
static void APIENTRY destroyView(D3D10DDI_HDEVICE h,D3D10DDI_HRENDERTARGETVIEW view)
{
    Device *d=h.pDrvPrivate;View *v=view.pDrvPrivate;
    if(!v || !v->resource || v->resource->owner!=d){fail(d,E_INVALIDARG);return;}
    if(d->target==v)d->target=NULL;
    v->resource->views--;v->resource=NULL;
}
static UINT unorm(float x)
{
    float f;UINT n;
    if(!(x>0))return 0;
    if(x>=1)return 255;
    f=x*255.0f;n=(UINT)f;f-=n;
    return n+(f>0.5f || (f==0.5f && (n&1)));
}
static UINT clearPixel(DXGI_FORMAT format,const FLOAT c[4])
{
    if(format==DXGI_FORMAT_A8_UNORM)return unorm(c[3]);
    UINT first=format==DXGI_FORMAT_R8G8B8A8_UNORM?0:2;
    return unorm(c[first])|(unorm(c[1])<<8)|(unorm(c[2-first])<<16)|
        ((format==DXGI_FORMAT_B8G8R8X8_UNORM?255u:unorm(c[3]))<<24);
}
static void APIENTRY clear(D3D10DDI_HDEVICE h,D3D10DDI_HRENDERTARGETVIEW view,FLOAT c[4])
{
    frameStep(((Device*)h.pDrvPrivate),20);
    Device *d=h.pDrvPrivate;View *v=view.pDrvPrivate;
    if(!v || !v->resource || v->resource->owner!=d || v->resource->mapped || v->resource->offered || !c){fail(d,E_INVALIDARG);return;}
    UINT color=clearPixel(v->resource->format,c);
    send(d,v->resource,NULL,color);
    if(SUCCEEDED(d->failure)){v->resource->background=color;v->resource->cleared=1;v->resource->history=0;}
}
static void APIENTRY copy(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE dest,D3D10DDI_HRESOURCE source)
{
    Device *d=h.pDrvPrivate;Texture *dst=dest.pDrvPrivate,*src=source.pDrvPrivate;
    if(src&&dst&&(src->isDepth||dst->isDepth)){
        copyRegion(h,dest,0,0,0,0,source,0,NULL);return;
    }
    if(src&&dst&&(src->isBuffer||dst->isBuffer)){
        if(!src->isBuffer||!dst->isBuffer||src->byteCount!=dst->byteCount){fail(d,E_INVALIDARG);return;}
        copyRegion(h,dest,0,0,0,0,source,0,NULL);return;
    }
    if(!src || !dst || !src->allocation || !dst->allocation || src==dst || src->mapped || dst->mapped || src->offered || dst->offered || dst->usage==D3D10_DDI_USAGE_IMMUTABLE || src->owner!=d || dst->owner!=d ||
       src->width!=dst->width || src->height!=dst->height || src->format!=dst->format||
       src->expandedRG8!=dst->expandedRG8){
        fail(d,E_INVALIDARG);return;
    }
    dst->cleared=0;dst->history=0;send(d,dst,src,0);
    if(SUCCEEDED(d->failure) && src->cleared){
        dst->background=src->background;dst->history=src->history;dst->cleared=1;
        memcpy(dst->vertices,src->vertices,src->history*32U);
    }
}
/* Input buffers use runtime-owned storage. Only validated, expanded position/color
 * vertices cross the kernel boundary. Offsets are in bytes. */
static void APIENTRY bindIndices(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE resource,
    DXGI_FORMAT format,UINT offset)
{
    Device *d=h.pDrvPrivate;
    Texture *t=resource.pDrvPrivate;
    d->ib=NULL;
    if(!t)return;
    UINT size=format==DXGI_FORMAT_R16_UINT?2U:format==DXGI_FORMAT_R32_UINT?4U:0U;
    if(t->owner!=d || !(t->bind&D3D10_DDI_BIND_INDEX_BUFFER) || !size ||
       offset>t->byteCount || (offset&(size-1U))){fail(d,E_INVALIDARG);return;}
    d->ib=t;d->indexOffset=offset;d->indexSize=size;
}
static void APIENTRY bindVertices(D3D10DDI_HDEVICE h,UINT slot,UINT n,
    const D3D10DDI_HRESOURCE *vb,const UINT *strides,const UINT *offsets)
{
    Device *d=h.pDrvPrivate;
    if(slot>J250_IA_SLOTS||n>J250_IA_SLOTS-slot||(n&&(!vb||!strides||!offsets))){fail(d,E_INVALIDARG);return;}
    for(UINT i=0;i<n;i++){
        Texture *t=vb[i].pDrvPrivate;
        if(t&&(strides[i]>2048u||offsets[i]>t->byteCount||t->owner!=d||!t->isBuffer||
           !(t->bind&D3D10_DDI_BIND_VERTEX_BUFFER))){fail(d,E_INVALIDARG);return;}
    }
    for(UINT i=0;i<n;i++){
        d->vb[slot+i]=vb[i].pDrvPrivate;d->stride[slot+i]=strides[i];d->vertexOffset[slot+i]=offsets[i];
    }
}
static void APIENTRY bindTargets(D3D10DDI_HDEVICE h,const D3D10DDI_HRENDERTARGETVIEW *views,
    UINT n,UINT unbind,D3D10DDI_HDEPTHSTENCILVIEW depth,const D3D11DDI_HUNORDEREDACCESSVIEW *uavs,
    const UINT *counts,UINT start,UINT nu,UINT first,UINT updated)
{
    Device *d=h.pDrvPrivate;
    (void)unbind;(void)uavs;(void)counts;(void)start;(void)first;
    if(d->stagedDraws&&d->target&&(!n||!views||views->pDrvPrivate!=d->target))
        if(!drainBatch(d,JBR_TARGET))return;
    d->target=NULL;d->depthView=NULL;
    View *dv=depth.pDrvPrivate;
    if(n>1 || (n && !views) || nu || updated||
       (dv&&(!dv->resource||!dv->resource->isDepth||dv->resource->owner!=d))){fail(d,E_INVALIDARG);return;}
    d->depthView=dv;
    if(!n || !views->pDrvPrivate)return;
    View *v=views->pDrvPrivate;
    if(!v->resource || v->resource->owner!=d){fail(d,E_INVALIDARG);return;}
    d->target=v;
}
static void APIENTRY topology(D3D10DDI_HDEVICE h,D3D10_DDI_PRIMITIVE_TOPOLOGY t)
{
    Device *d=h.pDrvPrivate;d->topology=t;
}

/* Lower SM5 MOV programs to input permutations for the A3xx pipeline.
 * A channel selection commutes with linear interpolation. Reject other
 * instructions and mismatched declarations before submitting any work. */
static BOOL lowerMoves(Shader *s,const UINT *code,UINT stage)
{
    UINT n=code[1],i=2,declared=0,written=0;
    if(n<3 || n>64 || (code[0]!=(stage==1?0x10050U:0x50U) && code[0]!=(stage==1?0x10040U:0x40U)))return FALSE;
    if(code[i]==0x100086aU)i++;
    while(i<n){
        const UINT *a=code+i;
        UINT len=a[0]>>24,bit;
        if(!len || len>n-i)return FALSE;
        if(a[0]==0x100003eU)return i+1==n && written==(stage==1?3U:1U);
        if(a[0]==0x5000036U){
            if(declared!=(stage==1?15U:6U) || a[1]!=0x1020f2U ||
               a[2]>= (stage==1?2U:1U) || (a[3]&~0xff0U)!=0x101006U ||
               a[4]!=(stage==1?a[2]:1U))return FALSE;
            bit=1U<<a[2];
            if(written&bit)return FALSE;
            written|=bit;
            if(stage==1 && !a[2])s->position=(a[3]>>4)&255U;
            else s->color=(a[3]>>4)&255U;
        }else{
            if(written)return FALSE;
            if(stage==1 && a[0]==0x300005fU && a[1]==0x1010f2U && a[2]<2)bit=1U<<a[2];
            else if(stage==1 && a[0]==0x4000067U && a[1]==0x1020f2U && !a[2] && a[3]==1)bit=4U;
            else if(stage==2 && a[0]==0x3001062U && a[1]==0x1010f2U && a[2]==1)bit=2U;
            else if(a[0]==0x3000065U && a[1]==0x1020f2U && a[2]==(stage==1?1U:0U))bit=4U<<a[2];
            else return FALSE;
            if(declared&bit)return FALSE;
            declared|=bit;
        }
        i+=len;
    }
    return FALSE;
}
static SIZE_T APIENTRY shaderSize(D3D10DDI_HDEVICE h,const UINT *code,const D3D10DDIARG_STAGE_IO_SIGNATURES *sig)
{
    (void)h;(void)code;(void)sig;
    return sizeof(Shader);
}
static void compileShader(Device *d,Shader *s);
static void createShader(Device *d,Shader *s,const UINT *code,UINT stage)
{
    if(!s || !code){fail(d,E_INVALIDARG);return;}
    memset(s,0,sizeof(*s));
    const UINT *program=stage==1?texvs:texps;
    if(code[0]==(stage==1?0x10040u:0x40u))program=stage==1?sm4texvs:sm4texps;
    if(code[1]==program[1]){
        UINT j=0;
        while(j<program[1]&&code[j]==program[j])j++;
        if(j==program[1]){s->textured=1;s->position=s->color=0xe4;}
    }
    BOOL simple=s->textured||lowerMoves(s,code,stage);
    /* A passthrough VS can feed an IR3 pixel shader sampling A8/R8.
     * Keep the simple evaluator available if compilation is unavailable. */
#ifndef J250_WP81
    if(!simple)
#endif
    {
        uint32_t opcode;
        if(!j250_program_trace(&s->program,code,code[1],stage,&opcode)){
            if(simple){s->owner=d;s->stage=stage;return;}
#ifdef J250_WP81_TRACE
            failAt(d,E_NOTIMPL,6144u|((stage-1u)<<10)|opcode);return;
#else
            fail(d,E_NOTIMPL);return;
#endif
        }
        s->programmable=!simple;
        if(stage==2&&!simple)s->nativePlan=j250_comp_plan(&s->program,&s->plan);
        s->compilePending=TRUE;
    }
    s->owner=d;s->stage=stage;
#ifndef J250_WP81
    if(s->compilePending)compileShader(d,s);
#endif
}

#if defined(J250_RT_TRIAL) || defined(J250_TEST_PRESENT1)
/* XAML recreates devices on presentation errors. Cache only immutable compiler
 * output, never allocation handles, shader constants or runtime pointers. */
typedef struct {
    volatile LONG busy;
    UINT length;
    char text[8192];
    struct j250_ir3_binary bin;
    struct j250_a3xx_shader_meta meta;
    UINT words[1024];
} Ir3CacheEntry;
static Ir3CacheEntry ir3Cache[32];
static BOOL cacheShader(Device *d,Shader *s,UINT length,BOOL store)
{
    if(!length||length>sizeof(ir3Cache[0].text))return FALSE;
    UINT hash=0;
    for(UINT i=0;i<length;i++)hash=hash*33u+(BYTE)d->tgsiBuf[i];
    Ir3CacheEntry *e=&ir3Cache[hash&31u];
    if(InterlockedCompareExchange(&e->busy,1,0))return FALSE;
    BOOL hit=FALSE;
    if(store){
        memcpy(e->text,d->tgsiBuf,length);
        e->length=length;e->meta=s->ir3Meta;e->bin=s->ir3Bin;
        memcpy(e->words,s->ir3Words,s->ir3Bytes);
    }else if(e->length==length){
        UINT i=0;
        while(i<length&&e->text[i]==d->tgsiBuf[i])i++;
        if(i==length){
            s->ir3Meta=e->meta;s->ir3Bin=e->bin;s->ir3Bytes=e->bin.bytes;
            memcpy(s->ir3Words,e->words,s->ir3Bytes);
            s->ir3Ready=1;hit=TRUE;
        }
    }
    InterlockedExchange(&e->busy,0);
    return hit;
}
#endif

/* The decoded program belongs to the shader. Avoid serializing activation
 * on the IR3 compiler for permutations the application never draws with. */
static void compileShader(Device *d,Shader *s)
{
    typedef int (*CompileTgsiFn)(const char *,size_t,struct j250_ir3_binary *);
    typedef void (*FreeFn)(struct j250_ir3_binary *);
    size_t tgsiLen=0;
    s->compilePending=FALSE;
    s->tgsiReady=(UINT)j250_sm4_to_tgsi(&s->program,d->tgsiBuf,sizeof(d->tgsiBuf),&tgsiLen);
    if(!s->tgsiReady)return;
#ifdef J250_RT_TRIAL
    if(cacheShader(d,s,tgsiLen,FALSE))return;
#endif
    HMODULE comp=GetModuleHandleW(L"adreno308_compiler.dll");
#ifdef J250_WP81
    if(!comp)comp=LoadLibraryExW(L"\\Windows\\System32\\adreno308_compiler.dll",NULL,0);
#else
    if(!comp)comp=LoadLibraryW(L"adreno308_compiler.dll");
#endif
    if(!comp)return;
    CompileTgsiFn compileFn=(CompileTgsiFn)GetProcAddress(comp,"j250_ir3_compile_tgsi");
    FreeFn freeFn=(FreeFn)GetProcAddress(comp,"j250_ir3_binary_free");
    if(!compileFn||!freeFn)return;
    memset(&d->tmpIr3Bin,0,sizeof(d->tmpIr3Bin));
    int rc=compileFn(d->tgsiBuf,tgsiLen,&d->tmpIr3Bin);
    if(rc==0 && d->tmpIr3Bin.words && d->tmpIr3Bin.bytes<=sizeof(s->ir3Words) &&
       j250_ir3_to_raster_meta(&d->tmpIr3Bin,&s->ir3Meta)){
        memcpy(s->ir3Words,d->tmpIr3Bin.words,d->tmpIr3Bin.bytes);
        s->ir3Bytes=d->tmpIr3Bin.bytes;
        s->ir3Bin=d->tmpIr3Bin;
        s->ir3Bin.words=NULL;
        s->ir3Ready=1u;
#ifdef J250_RT_TRIAL
        cacheShader(d,s,tgsiLen,TRUE);
#endif
        frameStep(d,s->stage==1?6:7);
        traceStep(d->traceHandle,s->stage==2?30:31);
    }
    freeFn(&d->tmpIr3Bin);
}
static void APIENTRY createVS(D3D10DDI_HDEVICE h,const UINT *code,D3D10DDI_HSHADER s,
    D3D10DDI_HRTSHADER rt,const D3D10DDIARG_STAGE_IO_SIGNATURES *sig)
{
    (void)rt;(void)sig;
    createShader(h.pDrvPrivate,s.pDrvPrivate,code,1);
}
static void APIENTRY setVS(D3D10DDI_HDEVICE h,D3D10DDI_HSHADER s)
{
    Device *d=h.pDrvPrivate;
    Shader *shader=s.pDrvPrivate;
    if(shader && (shader->owner!=d || shader->stage!=1)){fail(d,E_INVALIDARG);return;}
    d->vs=shader;
}
static void APIENTRY createPS(D3D10DDI_HDEVICE h,const UINT *code,D3D10DDI_HSHADER s,
    D3D10DDI_HRTSHADER rt,const D3D10DDIARG_STAGE_IO_SIGNATURES *sig)
{
    (void)rt;(void)sig;
    createShader(h.pDrvPrivate,s.pDrvPrivate,code,2);
}
static void APIENTRY setPS(D3D10DDI_HDEVICE h,D3D10DDI_HSHADER s)
{
    Device *d=h.pDrvPrivate;
    Shader *shader=s.pDrvPrivate;
    if(shader && (shader->owner!=d || shader->stage!=2)){fail(d,E_INVALIDARG);return;}
    d->ps=shader;
}
static void APIENTRY destroyShader(D3D10DDI_HDEVICE h,D3D10DDI_HSHADER s)
{
    Device *d=h.pDrvPrivate;
    Shader *shader=s.pDrvPrivate;
    if(!shader || shader->owner!=d){fail(d,E_INVALIDARG);return;}
    drainDraws(d);
    if(shader->gpuAlloc && d->cb->pfnDeallocateCb){
        D3DDDICB_DEALLOCATE de={0};
        de.NumAllocations=1;de.HandleList=&shader->gpuAlloc;
        d->cb->pfnDeallocateCb(d->rt,&de);
    }
    if(d->cb->pfnDeallocateCb){
        if(shader->gatheredAlloc){
            D3DDDICB_DEALLOCATE de={0};
            de.NumAllocations=1;de.HandleList=&shader->gatheredAlloc;
            d->cb->pfnDeallocateCb(d->rt,&de);
        }
        for(UINT i=0;i<8u;i++)if(shader->constAlloc[i]){
            D3DDDICB_DEALLOCATE de={0};
            de.NumAllocations=1;de.HandleList=&shader->constAlloc[i];
            d->cb->pfnDeallocateCb(d->rt,&de);
        }
    }
    if(d->vs==shader)d->vs=NULL;
    if(d->ps==shader)d->ps=NULL;
    memset(shader,0,sizeof(*shader));
}
static UINT swapRB(UINT c)
{
    return (c&0xff00ff00U)|((c&255U)<<16)|((c>>16)&255U);
}

/* A3xx clears the scratch tile at each submission. Retain the resolved
 * vertices per target so subsequent draws replay earlier triangles in order.
 * Commit the new history only after successful readback and unlock. */
/* One typed vertex per command. The runtime may shrink the command
 * buffer after any submit. Keep triangle boundaries across replacements. */
static Sampler *drawSampler(Device *d)
{
    return d->samplers[d->ps->programmable?d->ps->program.sampler_slot:0];
}
static BOOL uploadBuffer(Device *d,const void *data,UINT len,UINT capacity,UINT bindFlags,D3DKMT_HANDLE *allocOut,BOOL refresh,
                         const J250InputElement *attr,UINT step)
{
    if(*allocOut && !refresh)return TRUE;
    for(UINT i=0;i<d->stagedEntries;i++)
        if(d->list[i].hAllocation==*allocOut&&!drainBatch(d,attr?JBR_REPACK:
            bindFlags==J250_RENDER_BIND_CONSTANT_BUFFER?JBR_CONSTANT:
            bindFlags==J250_RENDER_BIND_INDEX_BUFFER?JBR_INDEX:JBR_VERTEX))return FALSE;
    if(!d->cb->pfnAllocateCb||!d->cb->pfnLockCb||!d->cb->pfnUnlockCb||!len)return FALSE;
    D3DKMT_HANDLE h=*allocOut;
    BOOL newlyAllocated=FALSE;
    if(!h){
        struct j250_render_resource_desc desc={0};
        desc.size=sizeof(desc);desc.version=J250_RENDER_ABI_VERSION;
        desc.kind=J250_RENDER_BUFFER;desc.format=J250_RENDER_FORMAT_RAW;
        desc.bind_flags=bindFlags|J250_RENDER_BIND_COPY_DESTINATION;
        desc.byte_length=(capacity+31u)&~31u;
        D3DDDICB_ALLOCATE alloc={0};D3DDDI_ALLOCATIONINFO info={0};
        info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=sizeof(desc);
        alloc.pAllocationInfo=&info;alloc.NumAllocations=1;
        if(FAILED(d->cb->pfnAllocateCb(d->rt,&alloc))||!info.hAllocation)return FALSE;
        h=info.hAllocation;newlyAllocated=TRUE;
    }
    D3DDDICB_LOCK lk={0};lk.hAllocation=h;lk.Flags.LockEntire=1;lk.Flags.WriteOnly=1;
    if(FAILED(d->cb->pfnLockCb(d->rt,&lk))||!lk.pData){
        if(newlyAllocated){D3DDDICB_DEALLOCATE de={0};de.NumAllocations=1;de.HandleList=&h;d->cb->pfnDeallocateCb(d->rt,&de);}
        return FALSE;
    }
    if(attr)j250_repack(lk.pData,data,attr,step,len);
    else memcpy(lk.pData,data,len);
    D3DDDICB_UNLOCK ul={0};ul.NumAllocations=1;ul.phAllocations=&lk.hAllocation;
    if(FAILED(d->cb->pfnUnlockCb(d->rt,&ul))){
        if(newlyAllocated){D3DDDICB_DEALLOCATE de={0};de.NumAllocations=1;de.HandleList=&h;d->cb->pfnDeallocateCb(d->rt,&de);}
        return FALSE;
    }
    *allocOut=lk.hAllocation;
#ifdef J250_TRACE_FRAME
    d->uploadBytes+=len;
#endif
    return TRUE;
}
static BOOL ensureBufferGpu(Device *d,const void *data,UINT len,UINT bindFlags,D3DKMT_HANDLE *allocOut,BOOL refresh)
{return uploadBuffer(d,data,len,len,bindFlags,allocOut,refresh,NULL,0);}
static BOOL freePacked(Device *d,D3DKMT_HANDLE *handle)
{
    if(!*handle)return TRUE;
    D3DDDICB_DEALLOCATE de={0};de.NumAllocations=1;de.HandleList=handle;
    if(FAILED(d->cb->pfnDeallocateCb(d->rt,&de)))return FALSE;
    *handle=0;return TRUE;
}
/* Keep the original vertex/index numbering. Copy only the referenced prefix
 * after the IA offset. Reuse still goes through drainBatch and VidMm Lock. */
static BOOL snapshotStream(Device *d,const BYTE *data,UINT bytes,UINT index,D3DKMT_HANDLE *out)
{
    UINT bin=0,capacity=4096u;
    if(!bytes||bytes>262144u||!d->cb->pfnDeallocateCb)return FALSE;
    while(capacity<bytes){capacity*=4u;++bin;}
    UINT slot=d->streamNext[index][bin];
    D3DKMT_HANDLE *handle=&d->streamPool[index][bin][slot];
    if(!uploadBuffer(d,data,bytes,capacity,index?J250_RENDER_BIND_INDEX_BUFFER:
                     J250_RENDER_BIND_VERTEX_BUFFER,handle,TRUE,NULL,0))return FALSE;
    d->streamNext[index][bin]=(slot+1u)&7u;
    *out=*handle;
    return TRUE;
}
static BOOL syncStream(Device *d,Texture *t,UINT bind)
{
    if(t->mapped||t->offered)return FALSE;
    if(!ensureBufferGpu(d,t->buffer,t->byteCount,bind,&t->allocation,!t->gpuCurrent))return FALSE;
    t->gpuCurrent=1;
    return TRUE;
}
static BOOL syncConstants(Device *d,Shader *s,const uint32_t *data,UINT vectors)
{
    if(!vectors)return TRUE;
    if(vectors>128u)return FALSE;
    if(s->constAlloc[s->constSlot]&&s->uploadedVec4s==vectors){
        UINT i=0;
        while(i<vectors*4u&&s->uploadedConstants[i]==data[i])++i;
        if(i==vectors*4u)return TRUE;
    }
    UINT next=(s->constSlot+1u)&7u;
    s->uploadedVec4s=0;
    /* Each slot can later grow to 128 vectors. Allocate and upload once. */
    if(!ensureBufferGpu(d,data,2048u,J250_RENDER_BIND_CONSTANT_BUFFER,&s->constAlloc[next],TRUE))return FALSE;
    s->constSlot=next;
    memcpy(s->uploadedConstants,data,vectors*16u);
    s->uploadedVec4s=vectors;
    return TRUE;
}
static void mapIaToA3xxVfd(UINT fmt,UINT *vfmt,UINT *shift,UINT *swap,UINT *isInt)
{
    const J250IaFormat *f=&j250_ia[fmt];
    *vfmt=f->vfd;*shift=f->bytes;
    *swap=fmt==DXGI_FORMAT_B8G8R8A8_UNORM;
    *isInt=f->kind==IA_UINT||f->kind==IA_SINT;
}
static UINT packBlendFactorA3xx(UINT f)
{
    switch(f){
    case D3D10_DDI_BLEND_ZERO:return 0u;
    case D3D10_DDI_BLEND_ONE:return 1u;
    case D3D10_DDI_BLEND_SRC_COLOR:return 4u;
    case D3D10_DDI_BLEND_INV_SRC_COLOR:return 5u;
    case D3D10_DDI_BLEND_SRC_ALPHA:return 6u;
    case D3D10_DDI_BLEND_INV_SRC_ALPHA:return 7u;
    case D3D10_DDI_BLEND_DEST_ALPHA:return 8u;
    case D3D10_DDI_BLEND_INV_DEST_ALPHA:return 9u;
    case D3D10_DDI_BLEND_DEST_COLOR:return 10u;
    case D3D10_DDI_BLEND_INV_DEST_COLOR:return 11u;
    case D3D10_DDI_BLEND_SRC_ALPHASAT:return 12u;
    case D3D10_DDI_BLEND_BLEND_FACTOR:return 14u;
    case D3D10_DDI_BLEND_INVBLEND_FACTOR:return 15u;
    default:return 1u;
    }
}
static UINT packBlendOpA3xx(UINT op)
{
    switch(op){
    case D3D10_DDI_BLEND_OP_ADD:return 0u;
    case D3D10_DDI_BLEND_OP_SUBTRACT:return 1u;
    case D3D10_DDI_BLEND_OP_REV_SUBTRACT:return 2u;
    case D3D10_DDI_BLEND_OP_MIN:return 3u;
    case D3D10_DDI_BLEND_OP_MAX:return 4u;
    default:return 0u;
    }
}
static UINT packStencilOpA3xx(UINT op)
{
    switch(op){
    case D3D10_DDI_STENCIL_OP_KEEP:return 0u;
    case D3D10_DDI_STENCIL_OP_ZERO:return 1u;
    case D3D10_DDI_STENCIL_OP_REPLACE:return 2u;
    case D3D10_DDI_STENCIL_OP_INCR_SAT:return 3u;
    case D3D10_DDI_STENCIL_OP_DECR_SAT:return 4u;
    case D3D10_DDI_STENCIL_OP_INVERT:return 5u;
    case D3D10_DDI_STENCIL_OP_INCR:return 6u;
    case D3D10_DDI_STENCIL_OP_DECR:return 7u;
    default:return 0u;
    }
}
#ifdef J250_WP81_TRACE
#define IR3_REJECT() do{d->ir3Reject=__LINE__;return FALSE;}while(0)
#else
#define IR3_REJECT() return FALSE
#endif
static BOOL submitCustomIr3Draw(Device *d,Texture *t,Texture *input,UINT count,UINT start,INT base,
                                BOOL indexed,BOOL strip,UINT instances,UINT first,
                                LONG left,LONG top,LONG right,LONG bottom,UINT *pending,BOOL last)
{
    BOOL continuation=pending&&*pending;
    if((!d->vs->program.gather&&(!d->layout||!d->layout->mask))||!count)IR3_REJECT();
    if(!d->vs || !d->ps || !d->vs->ir3Bin.pipeline_ready || !d->ps->ir3Bin.pipeline_ready)IR3_REJECT();
    if(indexed && (!d->ib || !d->ib->isBuffer || !d->ib->buffer || (d->indexSize!=2u && d->indexSize!=4u)))return FALSE;
    if(!ensureBufferGpu(d,d->vs->ir3Words,d->vs->ir3Bytes,J250_RENDER_BIND_SHADER_BINARY,&d->vs->gpuAlloc,FALSE))IR3_REJECT();
    if(!ensureBufferGpu(d,d->ps->ir3Words,d->ps->ir3Bytes,J250_RENDER_BIND_SHADER_BINARY,&d->ps->gpuAlloc,FALSE))IR3_REJECT();
    const uint32_t *vsCbs[J250_VM_CB]={0}, *fsCbs[J250_VM_CB]={0};
    uint32_t vsCbCnt[J250_VM_CB]={0}, fsCbCnt[J250_VM_CB]={0};
    for(UINT c=0;c<J250_VM_CB;c++)for(UINT stage=0;stage<2;stage++){
        Texture *buf=d->constant[stage][c];
        UINT row=d->constantFirst[stage][c];
        if(!buf||!buf->buffer||row>=buf->byteCount/16u)continue;
        UINT leftRows=buf->byteCount/16u-row,rows=d->constantCount[stage][c];
        (stage?fsCbs:vsCbs)[c]=(const uint32_t*)(buf->buffer+16u*row);
        (stage?fsCbCnt:vsCbCnt)[c]=rows<leftRows?rows:leftRows;
    }
    UINT vsConstVec4s=j250_ir3_pack_constants_multi(&d->vs->ir3Bin,vsCbs,vsCbCnt,J250_VM_CB,d->vsConstDwords,128u);
    UINT fsConstVec4s=j250_ir3_pack_constants_multi(&d->ps->ir3Bin,fsCbs,fsCbCnt,J250_VM_CB,d->fsConstDwords,128u);
    j250_ir3_pack_driver_params(&d->vs->ir3Bin,indexed?1u:0u,start,base,first,d->vsConstDwords,vsConstVec4s);
    j250_ir3_pack_driver_params(&d->ps->ir3Bin,indexed?1u:0u,start,base,first,d->fsConstDwords,fsConstVec4s);
    /* A split DrawIndexed changes only the index byte offset. Indexed
     * driver constants use base, not start. Re-locking these buffers would
     * serialize every quad against the preceding GPU read. */
    if(!syncConstants(d,d->vs,d->vsConstDwords,vsConstVec4s)||
       !syncConstants(d,d->ps,d->fsConstDwords,fsConstVec4s))IR3_REJECT();
    UINT ibMin=start,ibMax=start+count-1u,ibOffset=0;
    D3DKMT_HANDLE indexHandle=0;
    if(indexed){
        Texture *ib=d->ib;
        if(ib->mapped||ib->offered||d->indexOffset>ib->byteCount)IR3_REJECT();
        UINT limit=(ib->byteCount-d->indexOffset)>>(d->indexSize==2u?1:2);
        if(start>limit||count>limit-start)IR3_REJECT();
        ibOffset=d->indexOffset+start*d->indexSize;
        const BYTE *ip=ib->buffer+ibOffset;
        ibMin=0xffffffffu;ibMax=0u;
        for(UINT q=0;q<count;q++){
            UINT v=d->indexSize==2u?((UINT)ip[q*2u]|((UINT)ip[q*2u+1u]<<8)):
                ((UINT)ip[q*4u]|((UINT)ip[q*4u+1u]<<8)|((UINT)ip[q*4u+2u]<<16)|((UINT)ip[q*4u+3u]<<24));
            if(v<ibMin)ibMin=v;
            if(v>ibMax)ibMax=v;
        }
        if(d->depthView&&!pending&&ib->usage==D3D10_DDI_USAGE_DYNAMIC&&count*d->indexSize<=262144u){
            if(!snapshotStream(d,ip,count*d->indexSize,1,&indexHandle))IR3_REJECT();
            ibOffset=0;
        }else{
            if(!syncStream(d,ib,J250_RENDER_BIND_INDEX_BUFFER))IR3_REJECT();
            indexHandle=ib->allocation;
        }
    }

    D3DKMT_HANDLE allocs[J250_RENDER_MAX_ALLOCATION_LIST];
    UINT nalloc=0u;
    allocs[nalloc++]=t->allocation; /* 0 */
    allocs[nalloc++]=d->vs->gpuAlloc; /* 1 */
    allocs[nalloc++]=d->ps->gpuAlloc; /* 2 */
    UINT texIdx=0u,vsCbIdx=0u,fsCbIdx=0u,ibIdx=0u,depIdx=0u;
    if(input&&input->allocation){texIdx=nalloc;allocs[nalloc++]=input->allocation;}
    if(d->depthView&&d->depthView->resource&&d->depthView->resource->allocation){depIdx=nalloc;allocs[nalloc++]=d->depthView->resource->allocation;}
    if(vsConstVec4s){vsCbIdx=nalloc;allocs[nalloc++]=d->vs->constAlloc[d->vs->constSlot];}
    if(fsConstVec4s){fsCbIdx=nalloc;allocs[nalloc++]=d->ps->constAlloc[d->ps->constSlot];}
    if(indexed){ibIdx=nalloc;allocs[nalloc++]=indexHandle;}

    struct j250_render_command *attrCmds=d->attrCmds;
    memset(attrCmds,0,sizeof(d->attrCmds));
    UINT attrCount=0u,vbIdx0=0u;
    BOOL gathered=d->vs->program.gather;
    UINT snapshotSlot=J250_IA_SLOTS,snapshotIdx=0;
    /* The common interleaved dynamic stream. Only use the compact path
     * when every element fits a record and the entire last record exists. */
    if(!gathered&&d->depthView&&!pending&&!strip&&instances==1&&d->layout->mask){
        UINT slot=J250_IA_SLOTS;
        for(UINT r=0;r<J250_IA_REGS;r++)if(d->layout->mask&(1u<<r)){
            const J250InputElement *e=&d->layout->element[r];
            if(slot==J250_IA_SLOTS)slot=e->slot;
            if(slot>=J250_IA_SLOTS||slot!=e->slot||e->per_instance||
               e->format==DXGI_FORMAT_R11G11B10_FLOAT||(e->offset&3u)||
               e->offset>d->stride[slot]||j250_input_size(e->format)>d->stride[slot]-e->offset){
                slot=J250_IA_SLOTS;break;
            }
        }
        if(slot<J250_IA_SLOTS){
            Texture *vb=d->vb[slot];
            UINT stride=d->stride[slot],off=d->vertexOffset[slot];
            INT64 lastVertex=(INT64)ibMax+(indexed?base:0);
            if(vb&&vb->isBuffer&&vb->buffer&&!vb->mapped&&!vb->offered&&
               vb->usage==D3D10_DDI_USAGE_DYNAMIC&&stride&&stride<=256u&&!(stride&3u)&&
               lastVertex>=0&&off<=vb->byteCount&&nalloc<J250_RENDER_MAX_ALLOCATION_LIST){
                UINT64 bytes=(lastVertex+1)*stride;
                if(bytes<=262144u&&bytes<=vb->byteCount-off){
                    if(!snapshotStream(d,vb->buffer+off,(UINT)bytes,0,&allocs[nalloc]))IR3_REJECT();
                    snapshotIdx=nalloc++;snapshotSlot=slot;
                }
            }
        }
    }
    if(gathered){
        if(count>96||!d->cb->pfnDeallocateCb||nalloc>=J250_RENDER_MAX_ALLOCATION_LIST)IR3_REJECT();
#ifdef J250_RT_TRIAL
        /* Don't lock the buffer just submitted by the preceding 96 vertices.
         * snapshotStream still synchronizes a slot when the ring wraps. */
        if(!snapshotStream(d,(const BYTE *)d->gathered,count*sizeof(d->gathered[0]),0,&allocs[nalloc]))IR3_REJECT();
        vbIdx0=nalloc++;
#else
        if(!ensureBufferGpu(d,d->gathered,sizeof(d->gathered),J250_RENDER_BIND_VERTEX_BUFFER,&d->vs->gatheredAlloc,TRUE))IR3_REJECT();
        vbIdx0=nalloc;allocs[nalloc++]=d->vs->gatheredAlloc;
#endif
    }
    for(UINT r=0;r<J250_IA_REGS && attrCount<J250_A3XX_MAX_VTX_ATTRS;r++){
        /* Mesa 24.3 tgsi_to_nir maps IN[r] to VERT_ATTRIB_GENERIC0+r.
         * Only emit live fetches: extra lanes disagree with VFD_TOTALATTRTOVS. */
        UINT regid=0,wmask=0;
        for(UINT k=0;k<d->vs->ir3Bin.inputs_count;k++){
            const struct j250_ir3_input *in=&d->vs->ir3Bin.inputs[k];
            if(!(in->flags&J250_IR3_IN_SYSVAL)&&in->slot==15u+r){
                regid=in->regid;
                wmask=in->component_mask;
                break;
            }
        }
        if(!wmask)continue;
        if(gathered){
            UINT *word=attrCmds[attrCount++].word;
            word[0]=J250_RENDER_CUSTOM_ATTR;word[1]=J250_RENDER_COMMAND_BYTES;
            word[2]=vbIdx0;word[3]=16u*r;word[4]=sizeof(d->gathered[0]);
            word[5]=j250_ia[J250_IA_FLOAT4].vfd|(regid<<8)|(wmask<<16)|(16u<<20);
            continue;
        }
        if(!(d->layout->mask&(1u<<r)))IR3_REJECT();
        const J250InputElement *el=&d->layout->element[r];
        if(!j250_input_size(el->format))IR3_REJECT();
        Texture *vb=d->vb[el->slot];
        if(!vb||!vb->isBuffer||!vb->buffer||vb->mapped||vb->offered)IR3_REJECT();
        J250InputBuffer source={vb->buffer,vb->byteCount,d->stride[el->slot],d->vertexOffset[el->slot]};
        UINT capacity=j250_input_capacity(&source,el);
        if(!capacity)IR3_REJECT();
        UINT stride=source.stride,voff=source.offset+el->offset;
        UINT vfmt,shift,swap,isInt;
        mapIaToA3xxVfd(el->format,&vfmt,&shift,&swap,&isInt);
        UINT idx=nalloc;
        if(el->slot==snapshotSlot){
            idx=snapshotIdx;voff=el->offset;
        }else if(el->format==DXGI_FORMAT_R11G11B10_FLOAT||((stride|voff)&3u)||stride>256u){
            Layout *layout=d->layout;
            if(nalloc>=J250_RENDER_MAX_ALLOCATION_LIST||!d->cb->pfnDeallocateCb)IR3_REJECT();
            if(el->format==DXGI_FORMAT_R11G11B10_FLOAT)shift=12;
            UINT step=(shift+3u)&~3u;
            UINT64 bytes=(UINT64)(stride?capacity:1u)*step;
            if(bytes>J250_MAX_BUFFER_BYTES)IR3_REJECT();
            if(bytes>layout->capacity[r]){
                if(!drainDraws(d)||!freePacked(d,&layout->packed[r]))IR3_REJECT();
                layout->capacity[r]=0;
            }
            if(!uploadBuffer(d,&source,(UINT)bytes,(UINT)bytes,J250_RENDER_BIND_VERTEX_BUFFER,&layout->packed[r],TRUE,el,step))IR3_REJECT();
            if(!layout->capacity[r])layout->capacity[r]=(UINT)bytes;
            allocs[nalloc++]=layout->packed[r];
            voff=0;stride=stride?step:0;
        }else{
            if(vb->allocation)for(UINT m=0;m<nalloc;m++)if(allocs[m]==vb->allocation){idx=m;break;}
            if(idx==nalloc){
                if(nalloc>=J250_RENDER_MAX_ALLOCATION_LIST)IR3_REJECT();
                if(!syncStream(d,vb,J250_RENDER_BIND_VERTEX_BUFFER))IR3_REJECT();
                allocs[nalloc++]=vb->allocation;
            }
        }
        if(!attrCount)vbIdx0=idx;
        /* VFD_INDEX_OFFSET / VFD_INSTANCEID_OFFSET supply the draw start and
         * start instance, exactly as fd3_draw.c does. Offsetting the fetch
         * address here would apply those bases twice. */
        attrCmds[attrCount].word[0]=J250_RENDER_CUSTOM_ATTR;
        attrCmds[attrCount].word[1]=J250_RENDER_COMMAND_BYTES;
        attrCmds[attrCount].word[2]=idx;
        attrCmds[attrCount].word[3]=voff;
        attrCmds[attrCount].word[4]=stride;
        attrCmds[attrCount].word[5]=(vfmt&255u)|((regid&255u)<<8)|((wmask&15u)<<16)|((shift&31u)<<20)|
                                   ((swap&7u)<<25)|((isInt&1u)<<28)|((el->per_instance&1u)<<29);
        attrCmds[attrCount].word[6]=el->step;
        attrCount++;
    }
    if(!attrCount)IR3_REJECT();

    d->tmpLinkMeta=d->vs->ir3Meta;
    struct j250_a3xx_shader_meta *vmp=&d->tmpLinkMeta;
    #define vm (*vmp)
    const struct j250_a3xx_shader_meta *fm=&d->ps->ir3Meta;
    j250_ir3_link_varyings_interp(&d->vs->ir3Bin,&d->ps->ir3Bin,d->ps->programmable?d->ps->program.interp:NULL,&vm);

    struct j250_render_command *extraCmds=d->extraCmds;
    memset(extraCmds,0,sizeof(d->extraCmds));
    UINT extraCount=0u;
    if(j250_ir3_needs_varying_command(&vm)){
        for(UINT base_v=0;base_v<vm.varying_count;base_v+=4u){
            UINT cnt=(vm.varying_count-base_v>4u)?4u:(vm.varying_count-base_v);
            struct j250_render_command *vc=&extraCmds[extraCount++];
            vc->word[0]=J250_RENDER_CUSTOM_VARYINGS;vc->word[1]=J250_RENDER_COMMAND_BYTES;
            vc->word[2]=base_v;vc->word[3]=cnt;
            for(UINT j=0;j<cnt;j++){
                vc->word[4u+j]=vm.varying_regids[base_v+j];
                vc->word[8u+j]=vm.varying_locs[base_v+j];
                vc->word[12]|=(vm.varying_masks[base_v+j]&15u)<<(4u*j);
                vc->word[13]|=(vm.varying_interp[base_v+j]&15u)<<(4u*j);
            }
        }
    }
    if(d->ps->program.resource_mask){
        for(UINT s=0;s<16u;s++){
            if(!(d->ps->program.resource_mask&(1u<<s)))continue;
            View *v=d->inputs[s];Texture *tx=v?v->resource:NULL;
            if(!tx||!tx->allocation||tx->mapped||tx->offered||tx->allocation==t->allocation)IR3_REJECT();
            UINT tidx=nalloc;
            for(UINT m=0;m<nalloc;m++)if(allocs[m]==tx->allocation){tidx=m;break;}
            if(tidx==nalloc){if(nalloc>=J250_RENDER_MAX_ALLOCATION_LIST)return FALSE;allocs[nalloc++]=tx->allocation;}
            Sampler *smp=NULL;
            for(UINT i=0;i<d->ps->program.count;i++){
                const J250Instruction *ins=&d->ps->program.ins[i];
                if(ins->op>=69u&&ins->op<=74u&&ins->tex_slot==s){
                    if(ins->samp_slot>=16u)return FALSE;
                    smp=d->samplers[ins->samp_slot];break;
                }
            }
            struct j250_render_command *tc=&extraCmds[extraCount++];
            tc->word[0]=J250_RENDER_CUSTOM_TEXTURE;tc->word[1]=J250_RENDER_COMMAND_BYTES;
            tc->word[2]=s;tc->word[3]=tidx;
            tc->word[4]=smp?(smp->bits|(smp->address_w<<6)|(smp->mip_filter<<8)):0u;
            tc->word[5]=v->firstMip;tc->word[6]=v->mipCount?v->mipCount:tx->levels;
            tc->word[7]=smp?smp->min_lod:0u;tc->word[8]=smp?smp->max_lod:0u;tc->word[9]=smp?smp->lod_bias:0u;
        }
    }
    if((d->blend&&d->blend->mode==3u)||(d->depth&&d->depth->state.stencil_enable)){
        struct j250_render_command *bc=&extraCmds[extraCount++];
        bc->word[0]=J250_RENDER_CUSTOM_BLEND;bc->word[1]=J250_RENDER_COMMAND_BYTES;
        if(d->blend){
            const J250BlendState *bs=&d->blend->state;
            bc->word[2]=(bs->enable?1u:0u)|((bs->mask&15u)<<1)|
                        (packBlendFactorA3xx(bs->src)<<5)|(packBlendFactorA3xx(bs->dst)<<10)|
                        (packBlendOpA3xx(bs->op)<<15)|(packBlendFactorA3xx(bs->src_alpha)<<18)|
                        (packBlendFactorA3xx(bs->dst_alpha)<<23)|(packBlendOpA3xx(bs->op_alpha)<<28);
            for(UINT k=0;k<4u;k++)memcpy(&bc->word[3u+k],&d->blendFactor[k],4u);
        }else{
            bc->word[2]=(15u<<1);
        }
        if(d->depth&&d->depth->state.stencil_enable){
            const J250DepthState *ds=&d->depth->state;
            UINT ffunc=ds->face[0].func?(ds->face[0].func-1u):7u;
            UINT bfunc=ds->face[1].func?(ds->face[1].func-1u):7u;
            bc->word[7]=1u|((ffunc&7u)<<1)|(packStencilOpA3xx(ds->face[0].fail)<<4)|
                        (packStencilOpA3xx(ds->face[0].depth_fail)<<8)|(packStencilOpA3xx(ds->face[0].pass)<<12)|
                        ((d->stencilRef&255u)<<16)|((ds->read_mask&255u)<<24);
            bc->word[8]=(ds->write_mask&255u)|(ds->face[1].enable?(1u<<8):0u)|((bfunc&7u)<<9)|
                        (packStencilOpA3xx(ds->face[1].fail)<<12)|(packStencilOpA3xx(ds->face[1].depth_fail)<<16)|
                        (packStencilOpA3xx(ds->face[1].pass)<<20);
        }
    }
    if(d->hasViewport==1||(indexed&&base!=0)||(d->raster&&(d->raster->depth_bias_scale||d->raster->depth_bias_offset||d->raster->depth_clip_disable))){
        struct j250_render_command *rc=&extraCmds[extraCount++];
        rc->word[0]=J250_RENDER_CUSTOM_RASTER;rc->word[1]=J250_RENDER_COMMAND_BYTES;
        if(d->hasViewport==1){
            rc->word[2]=(UINT)d->viewport.TopLeftX;rc->word[3]=(UINT)d->viewport.TopLeftY;
            rc->word[4]=(UINT)d->viewport.Width;rc->word[5]=(UINT)d->viewport.Height;
            memcpy(&rc->word[6],&d->viewport.MinDepth,4u);
            float zrange=d->viewport.MaxDepth-d->viewport.MinDepth;
            memcpy(&rc->word[7],&zrange,4u);
            rc->word[11]|=2u;
        }
        if(d->raster){
            rc->word[8]=d->raster->depth_bias_scale;
            rc->word[9]=d->raster->depth_bias_offset;
            if(d->raster->depth_clip_disable)rc->word[11]|=1u;
        }
        if(indexed)rc->word[10]=(UINT)base;
    }

    /* Coalesce consecutive draws into one batch/RenderCb while space allows.
     * Multiple commands in one job execute in order under one binding
     * capture, cache flush and fence; auto-drain only when a buffer fills.
     * A split DrawIndexed chain starts with a clean batch and keeps the
     * existing pending continuation layout (state shared across its quads). */
    /* Slot zero is the color target, but means absent for optional inputs.
     * Submit before a target switch so sampling the old target gets a real
     * texture index and the producer retires before its consumer. */
    if(d->stagedDraws && (d->list[0].hAllocation!=t->allocation || (pending&&!continuation))){
        if(!drainBatch(d,pending?JBR_CHAIN:JBR_TARGET))IR3_REJECT();
    }
    /* A packed vertex upload can itself drain the previous range. */
    if(!d->stagedDraws)continuation=FALSE;
    UINT oldCmds=0u,oldEntries=0u,ncmds=0u,finalEntries=0u,newCount=0u;
    UINT cmdsBytes=0u,addCmds=0u;
    UINT remap[J250_RENDER_MAX_ALLOCATION_LIST];
    UINT newAllocs[J250_RENDER_MAX_ALLOCATION_LIST];
    struct j250_render_batch_header hdr={0};
    BOOL append=FALSE;
    for(;;){
        /* A continuation may need to restart with full state if its growing
         * batch exhausts command or allocation-list space. */
        addCmds=continuation?2u:3u+attrCount+extraCount;
        append=d->stagedDraws!=0;
        oldCmds=append?((struct j250_render_batch_header*)d->commands)->command_count:0u;
        oldEntries=append?d->stagedEntries:0u;
        ncmds=oldCmds+addCmds;
        cmdsBytes=sizeof(struct j250_render_batch_header)+ncmds*sizeof(struct j250_render_command);
        finalEntries=oldEntries;newCount=0u;
        BOOL overflow=FALSE;
        if(append){
            for(UINT i=0;i<nalloc;i++){
                UINT found=0xffffffffu;
                for(UINT m=0;m<oldEntries;m++)if(d->list[m].hAllocation==allocs[i]){found=m;break;}
                if(found==0xffffffffu){
                    for(UINT m=0;m<newCount;m++)if(newAllocs[m]==allocs[i]){found=oldEntries+m;break;}
                    if(found==0xffffffffu){
                        if(finalEntries>=J250_RENDER_MAX_ALLOCATION_LIST||finalEntries>=d->listEntries){overflow=TRUE;break;}
                        newAllocs[newCount++]=allocs[i];found=finalEntries++;
                    }
                }
                remap[i]=found;
            }
        }else{
            if(nalloc>d->listEntries||nalloc>J250_RENDER_MAX_ALLOCATION_LIST)overflow=TRUE;
            else for(UINT i=0;i<nalloc;i++){remap[i]=i;newAllocs[i]=allocs[i];}
            finalEntries=nalloc;newCount=nalloc;
        }
        if(!overflow&&ncmds<=J250_RENDER_MAX_COMMANDS&&cmdsBytes<=d->commandBytes&&
           finalEntries<=d->listEntries)break;
        if(append){
            /* Flush the completed portion and retry in fresh buffers. */
            if(!drainBatch(d,overflow?JBR_LIST:JBR_COMMANDS))IR3_REJECT();
            continuation=FALSE;
            continue;
        }
        IR3_REJECT();
    }
    hdr.magic=J250_RENDER_USER_BATCH_MAGIC;hdr.version=J250_RENDER_USER_ABI_VERSION;
    hdr.total_bytes=cmdsBytes;hdr.command_count=ncmds;

    struct j250_render_command cmd[3]={0};
    cmd[0].word[0]=J250_RENDER_CUSTOM_STATE;cmd[0].word[1]=J250_RENDER_COMMAND_BYTES;
    cmd[0].word[2]=0u;cmd[0].word[3]=depIdx;cmd[0].word[4]=1u;cmd[0].word[5]=2u;cmd[0].word[6]=vbIdx0;
    cmd[0].word[7]=texIdx;
    cmd[0].word[8]=d->vs->ir3Bytes;cmd[0].word[9]=d->ps->ir3Bytes;
    cmd[0].word[10]=(vm.instruction_groups&1023u)|((vm.full_registers&63u)<<10)|
                    ((vm.constant_vec4s&1023u)<<16)|((vm.varying_count&31u)<<26);
    cmd[0].word[11]=(fm->instruction_groups&1023u)|((fm->full_registers&63u)<<10)|
                    ((fm->constant_vec4s&1023u)<<16)|((fm->sysval_components&63u)<<26);
    cmd[0].word[12]=(vm.position_regid&255u)|((fm->color_regid[0]&255u)<<8)|
                    ((fm->depth_regid&255u)<<16)|((input&&drawSampler(d)?drawSampler(d)->bits:0u)<<24);
    for(UINT k=0;k<4u&&k<vm.varying_count;k++){
        cmd[0].word[13]|=(vm.varying_regids[k]&255u)<<(8u*k);
        cmd[0].word[14]|=(vm.varying_locs[k]&255u)<<(8u*k);
    }
    BOOL clipped=(pending||left||top||right!=(LONG)t->width||bottom!=(LONG)t->height);
    UINT dtest=(d->depth&&d->depth->state.depth_enable)?1u:0u;
    UINT dwrite=(d->depth&&d->depth->state.depth_write)?1u:0u;
    UINT dfunc=(d->depth&&d->depth->state.depth_func)?(d->depth->state.depth_func-1u):7u;
    UINT blendMode=d->blend?d->blend->mode:0u;
    if((blendMode==1u||blendMode==2u)&&!d->depthView&&d->ps->nativePlan&&
       j250_comp_opaque(&d->ps->plan,input&&input->format==DXGI_FORMAT_B8G8R8X8_UNORM))
        blendMode=0;
    cmd[0].word[15]=blendMode|((d->raster?d->raster->cull:6u)<<2)|
                    (clipped?(1u<<5):0u)|(dtest<<6)|(dwrite<<7)|((dfunc&7u)<<8)|
                    ((vm.half_registers&63u)<<11)|((fm->half_registers&63u)<<17)|
                    ((fm->flags&J250_IR3_NEEDS_PIXEL_LOD)?(1u<<23):0u);

    cmd[1].word[0]=J250_RENDER_CUSTOM_CONSTANTS;cmd[1].word[1]=J250_RENDER_COMMAND_BYTES;
    cmd[1].word[2]=vsCbIdx;cmd[1].word[3]=vsConstVec4s;
    cmd[1].word[4]=fsCbIdx;cmd[1].word[5]=fsConstVec4s;
    cmd[1].word[6]=ibIdx;cmd[1].word[7]=indexed?d->indexSize:0u;
    cmd[1].word[8]=ibOffset;
    cmd[1].word[9]=(vm.total_input_components&255u)|((fm->total_input_components&255u)<<8)|
                   ((fm->barycentric_regid&255u)<<16)|((vm.point_size_regid&255u)<<24);
    cmd[1].word[10]=((strip?6u:4u)&255u)|((instances&0xffffu)<<8);
    /* Draw bases and the real index bounds (fd3_draw.c VFD_INDEX_MIN/MAX,
     * VFD_INSTANCEID_OFFSET and VFD_INDEX_OFFSET). */
    /* Auto-index bounds include StartVertexLocation. Indexed bounds below
     * instead come from the index data, before applying BaseVertexLocation. */
    cmd[1].word[11]=start;
    cmd[1].word[12]=first;
    cmd[1].word[13]=ibMin;
    cmd[1].word[14]=ibMax;
    cmd[1].word[15]=1u;

    cmd[2].word[0]=J250_RENDER_CUSTOM_DRAW;cmd[2].word[1]=J250_RENDER_COMMAND_BYTES;
    cmd[2].word[2]=count;cmd[2].word[3]=attrCmds[0].word[4];
    if(clipped){
        cmd[2].word[4]=((UINT)left&0xffffu)|(((UINT)top&0xffffu)<<16);
        cmd[2].word[5]=((UINT)right&0xffffu)|(((UINT)bottom&0xffffu)<<16);
    }

    /* Rewrite local allocation-list indices to the coalesced batch list. */
    cmd[0].word[2]=remap[0];
    cmd[0].word[4]=remap[1];
    cmd[0].word[5]=remap[2];
    if(cmd[0].word[3])cmd[0].word[3]=remap[cmd[0].word[3]];
    if(cmd[0].word[6])cmd[0].word[6]=remap[cmd[0].word[6]];
    if(cmd[0].word[7])cmd[0].word[7]=remap[cmd[0].word[7]];
    if(cmd[1].word[2])cmd[1].word[2]=remap[cmd[1].word[2]];
    if(cmd[1].word[4])cmd[1].word[4]=remap[cmd[1].word[4]];
    if(cmd[1].word[6])cmd[1].word[6]=remap[cmd[1].word[6]];
    for(UINT a=0;a<attrCount;a++)attrCmds[a].word[2]=remap[attrCmds[a].word[2]];
    for(UINT e=0;e<extraCount;e++)
        if(extraCmds[e].word[0]==J250_RENDER_CUSTOM_TEXTURE&&extraCmds[e].word[3])
            extraCmds[e].word[3]=remap[extraCmds[e].word[3]];

    /* Append only complete records; drainDraws publishes the batch. */
    memcpy(d->commands,&hdr,sizeof(hdr));
    BYTE *dst=(BYTE*)d->commands+sizeof(hdr)+oldCmds*sizeof(struct j250_render_command);
    /* A single DrawIndexed has immutable bindings. Keep the initial state,
     * then append just the index range and scissor for each later quad. */
    if(!continuation){memcpy(dst,&cmd[0],sizeof(cmd[0]));dst+=sizeof(cmd[0]);}
    memcpy(dst,&cmd[1],sizeof(cmd[1]));dst+=sizeof(cmd[1]);
    if(!continuation){
        for(UINT a=0;a<attrCount;a++){memcpy(dst,&attrCmds[a],sizeof(attrCmds[a]));dst+=sizeof(attrCmds[a]);}
        for(UINT e=0;e<extraCount;e++){memcpy(dst,&extraCmds[e],sizeof(extraCmds[e]));dst+=sizeof(extraCmds[e]);}
    }
    memcpy(dst,&cmd[2],sizeof(cmd[2]));

    /* Merge allocations into the current batch list, preserving write flags. */
    if(!append){
        memset(d->list,0,finalEntries*sizeof(*d->list));
        for(UINT i=0;i<finalEntries;i++)d->list[i].hAllocation=newAllocs[i];
    }else{
        for(UINT i=0;i<newCount;i++){
            D3DDDI_ALLOCATIONLIST zero={0};
            d->list[oldEntries+i]=zero;
            d->list[oldEntries+i].hAllocation=newAllocs[i];
        }
    }
    for(UINT i=0;i<nalloc;i++)
        if(i==0||i==depIdx)d->list[remap[i]].WriteOperation=1;
    d->stagedEntries=finalEntries;
    d->stagedDraws=1;
    d->nativeDrawsSubmitted++;
    if(pending){
        if(!last && ncmds+2u<=J250_RENDER_MAX_COMMANDS &&
           cmdsBytes+2u*sizeof(cmd[0])<=d->commandBytes){
            *pending=ncmds;
            return TRUE;
        }
        *pending=0;
        drainBatch(d,JBR_CHAIN);
    }
#ifndef J250_RT_BATCH_COMPOSITOR
    else if(!depIdx&&((t->misc&D3D10_DDI_RESOURCE_MISC_SHARED)
#ifndef J250_RT_TRIAL
        ||(t->bind&D3D10_DDI_BIND_PRESENT)
#endif
    )){
        /* Depth passes publish at ResolveSharedResource, Flush, Present,
         * target changes and hazards. Keep immediate compositor publication. */
        drainBatch(d,(t->misc&D3D10_DDI_RESOURCE_MISC_SHARED)?JBR_SHARED:JBR_FRONT);
    }
#endif
    return TRUE;
    #undef vm
}
static void submitVertices(Device *d,Texture *t,Texture *input,UINT count)
{
    UINT blend=d->blend?d->blend->mode:0;
#ifdef J250_RT_TRIAL
    /* Check the actual clipped vertices: DWM supplies opacity as a varying.
     * Both source-over modes reduce to overwrite only for unit source alpha. */
    if((blend==1u||blend==2u)&&input&&d->ps->nativePlan&&
       (input->format==DXGI_FORMAT_B8G8R8X8_UNORM||d->ps->plan.rgb_only)){
        UINT i;
        for(i=0;i<count;i++){
            const UINT *v=i<3?d->batch.frame.vertices+8*i:d->batch.extra+8*(i-3);
            if(v[7]!=0x3f800000u)break;
        }
        if(i==count)blend=0;
    }
#endif
#ifdef J250_RT_BATCH_FIXED
    /* Fixed compositor triangles and IR3 commands use the same private
     * wire format. Keep slot zero as the target and share read bindings.
     * Only append a complete draw, never split a triangle across drains. */
    if(FAILED(d->failure))return;
    if(count&&count%3u==0&&count<=J250_RENDER_MAX_COMMANDS&&
       (!input||input->allocation!=t->allocation)){
        for(unsigned attempt=0;attempt<2;attempt++){
            struct j250_render_batch_header *h=d->commands;
            UINT used=d->stagedDraws?h->command_count:0;
            UINT entries=used?d->stagedEntries:1u,slot=0;
            if(input){
                for(slot=1;slot<entries;slot++)
                    if(d->list[slot].hAllocation==input->allocation)break;
                if(slot==entries)++entries;
            }
            UINT bytes=sizeof(*h)+(used+count)*J250_RENDER_COMMAND_BYTES;
            if((used&&d->list[0].hAllocation!=t->allocation)||
               used+count>J250_RENDER_MAX_COMMANDS||bytes>d->commandBytes||
               entries>d->listEntries||entries>J250_RENDER_MAX_ALLOCATION_LIST){
                if(!used)break;
                if(!drainBatch(d,JBR_COMMANDS))return;
                continue;
            }
            if(!used){
                memset(h,0,sizeof(*h));
                h->magic=J250_RENDER_USER_BATCH_MAGIC;
                h->version=J250_RENDER_USER_ABI_VERSION;
                memset(d->list,0,sizeof(*d->list));
                d->list[0].hAllocation=t->allocation;
                d->list[0].WriteOperation=1;
            }
            if(input&&slot>=d->stagedEntries){
                memset(&d->list[slot],0,sizeof(*d->list));
                d->list[slot].hAllocation=input->allocation;
            }
            struct j250_render_command *cmd=(struct j250_render_command *)(h+1)+used;
            memset(cmd,0,count*sizeof(*cmd));
            for(UINT i=0;i<count;i++){
                UINT *w=cmd[i].word;
                w[0]=input?J250_RENDER_TEXTURE_VERTEX:J250_RENDER_COLOR_VERTEX;
                w[1]=sizeof(*cmd);
                memcpy(w+3,i<3?d->batch.frame.vertices+8*i:d->batch.extra+8*(i-3),32);
                w[14]=d->clipMin;
                w[15]=d->clipMax|blend|((d->raster?d->raster->cull:6)<<2);
                if(input){
                    w[11]=slot;w[12]=d->uv[i][0];w[13]=d->uv[i][1];
                    w[14]|=drawSampler(d)->bits;
                    if(d->ps->nativePlan&&d->ps->plan.rgb_only)w[14]|=J250_TEXTURE_RGB_ONLY;
                }
            }
            h->command_count=used+count;h->total_bytes=bytes;
            d->stagedEntries=entries;d->stagedDraws=1;
            return;
        }
    }
#endif
    if(!drainDraws(d))return;
    UINT sent=0;
    while(sent<count){
        UINT n=(d->commandBytes-J250_RENDER_BATCH_HEADER_BYTES)/J250_RENDER_COMMAND_BYTES;
        if(n>J250_RENDER_MAX_COMMANDS)n=J250_RENDER_MAX_COMMANDS;
        if(n>count-sent)n=count-sent;
        n-=n%3;
        if(!n){d->failure=E_OUTOFMEMORY;fail(d,d->failure);return;}
        struct j250_render_batch_header *header=d->commands;
        struct j250_render_command *cmd=(void*)(header+1);
        UINT bytes=sizeof(*header)+n*sizeof(*cmd);
        memset(header,0,bytes);
        header->magic=J250_RENDER_USER_BATCH_MAGIC;header->version=J250_RENDER_USER_ABI_VERSION;
        header->total_bytes=bytes;header->command_count=n;
        for(UINT i=0;i<n;i++){
            UINT j=sent+i;
            const UINT *v=j<3?d->batch.frame.vertices+8*j:d->batch.extra+8*(j-3);
            cmd[i].word[0]=input?J250_RENDER_TEXTURE_VERTEX:J250_RENDER_COLOR_VERTEX;cmd[i].word[1]=sizeof(*cmd);
            memcpy(cmd[i].word+3,v,32);
            cmd[i].word[14]=d->clipMin;
            cmd[i].word[15]=d->clipMax|blend|((d->raster?d->raster->cull:6)<<2);
            if(input){
                cmd[i].word[11]=1;cmd[i].word[12]=d->uv[j][0];cmd[i].word[13]=d->uv[j][1];
                cmd[i].word[14]|=drawSampler(d)->bits;
                if(d->ps->nativePlan&&d->ps->plan.rgb_only)cmd[i].word[14]|=J250_TEXTURE_RGB_ONLY;
            }
        }
        memset(d->list,0,(input?2:1)*sizeof(*d->list));
        if(input)d->list[1].hAllocation=input->allocation;
        d->list[0].hAllocation=t->allocation;d->list[0].WriteOperation=1;
        D3DDDICB_RENDER r={0};
        r.NumAllocations=input?2:1;r.hContext=d->context;r.CommandLength=bytes;
        d->failure=d->cb->pfnRenderCb(d->rt,&r);
        if(SUCCEEDED(d->failure)&&!buffers(d,r.pNewCommandBuffer,r.NewCommandBufferSize,
                                          r.pNewAllocationList,r.NewAllocationListSize))d->failure=E_FAIL;
        if(FAILED(d->failure)){fail(d,d->failure);return;}
        sent+=n;
    }
}
static void setConstantRanges(D3D10DDI_HDEVICE h,UINT stage,UINT slot,UINT n,
    const D3D10DDI_HRESOURCE *resources,const UINT *first,const UINT *count)
{
    Device *d=h.pDrvPrivate;
    if(slot>J250_VM_CB||n>J250_VM_CB-slot||(n&&!resources)||((first==NULL)!=(count==NULL))){
        fail(d,E_INVALIDARG);return;
    }
    for(UINT i=0;i<n;i++){
        Texture *t=resources[i].pDrvPrivate;
        if(t&&(t->owner!=d||!t->isBuffer||t->bind!=D3D10_DDI_BIND_CONSTANT_BUFFER||
              (first&&(first[i]&15u))||(count&&((count[i]&15u)||count[i]>4096u)))){
            fail(d,E_INVALIDARG);return;
        }
    }
    /* Prevalidate the whole update before replacing any binding. An offset
     * beyond the resource is legal and reads as zero. Never form an out-of-
     * allocation C pointer in that case. The shader-visible window is 64KiB. */
    for(UINT i=0;i<n;i++){
        d->constant[stage][slot+i]=resources[i].pDrvPrivate;
        d->constantFirst[stage][slot+i]=first?first[i]:0;
        d->constantCount[stage][slot+i]=count?count[i]:4096u;
    }
}
static void setConstants(D3D10DDI_HDEVICE h,UINT stage,UINT slot,UINT n,const D3D10DDI_HRESOURCE *r)
{setConstantRanges(h,stage,slot,n,r,NULL,NULL);}
static void APIENTRY vsConstants(D3D10DDI_HDEVICE h,UINT slot,UINT n,const D3D10DDI_HRESOURCE *r){setConstants(h,0,slot,n,r);}
static void APIENTRY psConstants(D3D10DDI_HDEVICE h,UINT slot,UINT n,const D3D10DDI_HRESOURCE *r){setConstants(h,1,slot,n,r);}
static BOOL constantsForDraw(Device *d,J250Constants cb[2][J250_VM_CB])
{
    memset(cb,0,2u*J250_VM_CB*sizeof(J250Constants));
    for(UINT stage=0;stage<2;stage++)for(UINT i=0;i<J250_VM_CB;i++){
        Texture *b=d->constant[stage][i];
        if(!b)continue;
        if(b->mapped){fail(d,E_INVALIDARG);return FALSE;}
        UINT64 offset=(UINT64)d->constantFirst[stage][i]*16u;
        UINT bytes=d->constantCount[stage][i]*16u;
        if(offset>=b->byteCount||!bytes)continue;
        UINT remaining=b->byteCount-(UINT)offset;
        cb[stage][i].data=b->buffer+(UINT)offset;
        cb[stage][i].bytes=bytes<remaining?bytes:remaining;
    }
    return TRUE;
}
static UINT vertexInputs(const Shader *s)
{
    if(s->programmable){UINT m=0;for(UINT r=0;r<J250_VM_IO;r++)if(s->program.inputs[r])m|=1u<<r;return m&~(s->program.vertex_id|s->program.instance_id);}
    return s->textured?7u:3u;
}
static UINT inputCapacity(Device *d,UINT instances,UINT first)
{
    UINT available=UINT32_MAX,needed=vertexInputs(d->vs);
    if(!d->layout&&(needed&~7u))return 0;
    for(UINT r=0;r<J250_IA_REGS;r++)if(needed&(1u<<r)){
        J250InputElement implicit={0,r==2?32u:r*16u,r==2?J250_IA_FLOAT2:J250_IA_FLOAT4,0,0};
        const J250InputElement *e=d->layout?&d->layout->element[r]:&implicit;
        if(d->layout&&!(d->layout->mask&(1u<<r)))return 0;
        Texture *t=d->vb[e->slot];if(!t||t->mapped||t->owner!=d)return 0;
        J250InputBuffer b={t->buffer,t->byteCount,d->stride[e->slot],d->vertexOffset[e->slot]};
        if(e->per_instance){if(!j250_input_address(&b,e,0,instances-1u,first))return 0;}
        else {UINT cap=j250_input_capacity(&b,e);if(cap<available)available=cap;}
    }
    return available;
}
static int fetchVertex(Device *d,UINT index,UINT instance,UINT first,float attributes[J250_VM_IO][4])
{
    const J250Program *p=&d->vs->program;
    UINT needed=vertexInputs(d->vs);memset(attributes,0,J250_VM_IO*16u);
    if(!d->layout&&(needed&~7u))return 0;
    for(UINT r=0;r<J250_VM_IO;r++){
        if(d->vs->programmable&&((p->vertex_id|p->instance_id)&(1u<<r))){
            UINT id=(p->vertex_id&(1u<<r))?index:instance;
            for(UINT lane=0;lane<4;lane++)attributes[r][lane]=j250_float(id);
            continue;
        }
        if(!(needed&(1u<<r)))continue;
        J250InputElement implicit={0,r==2?32u:r*16u,r==2?J250_IA_FLOAT2:J250_IA_FLOAT4,0,0};
        const J250InputElement *e=d->layout?&d->layout->element[r]:&implicit;
        if(d->layout&&!(d->layout->mask&(1u<<r)))return 0;
        Texture *t=d->vb[e->slot];if(!t||t->mapped||t->owner!=d)return 0;
        J250InputBuffer b={t->buffer,t->byteCount,d->stride[e->slot],d->vertexOffset[e->slot]};
        if(!j250_input_fetch(&b,e,index,instance,first,attributes[r]))return 0;
    }
    return 1;
}
static int softwareVertex(Device *d,UINT index,UINT instance,UINT first,const J250Constants *cb,J250SwVertex *v)
{
    float in[J250_VM_IO][4],out[J250_VM_IO][4]={{0}};
    if(!fetchVertex(d,index,instance,first,in))return 0;
    if(d->vs->programmable){
        const J250Program *p=&d->vs->program;
        if(p->position_reg!=0)return 0;
        for(UINT r=3;r<J250_VM_IO;r++)if(p->outputs[r])return 0;
        if(j250_execute_regs(p,in,cb,out,NULL,NULL,J250_VM_IO)!=J250_VM_OK)return 0;
    }
    else for(UINT j=0;j<4;j++){
        out[0][j]=in[0][(d->vs->position>>(2*j))&3U];
        out[1][j]=in[1][(d->vs->color>>(2*j))&3U];
    }
    memcpy(v->p,out[0],16);memcpy(v->c,out[1],16);
    memset(v->uv,0,sizeof(v->uv));
    if(d->vs->textured)memcpy(v->uv,in[2],8);
    else if(d->vs->programmable)memcpy(v->uv,out[2],sizeof(v->uv));
    return 1;
}
#ifdef J250_WP81
/* Bound small primitives before cache and GMEM scheduling. Only use simple
 * transforms with positive W; retain the application scissor on uncertainty.
 * The native VS still runs on the original buffers and indices. */
static void boundTiles(Device *d,Texture *t,const J250TriangleStream *stream,
                       UINT offset,UINT count,UINT first,const J250Constants *cb,
                       LONG *left,LONG *top,LONG *right,LONG *bottom)
{
    if(!count||count>96||d->depthView)return;
    uint16_t plan[J250_VM_INS];
    int steps=0;
    if(d->vs->programmable){
        steps=j250_position_plan(&d->vs->program,plan);
        if(!steps)return;
    }
    FLOAT x0=0,y0=0,w=(FLOAT)t->width,h=(FLOAT)t->height;
    if(d->hasViewport==1){
        x0=d->viewport.TopLeftX;y0=d->viewport.TopLeftY;
        w=d->viewport.Width;h=d->viewport.Height;
    }
    LONG l=*right,r=*left,u=*bottom,b=*top;
    UINT seen[16]={0};
    for(UINT i=0;i<count;i++){
        UINT index;J250SwVertex v;
        if(j250_draw_vertex(stream,offset+i,&index)!=1)return;
        /* Within this instance the transform is immutable. A collision
         * only causes another evaluation, never a skipped vertex. */
        if(index!=~0u&&seen[index&15u]==index+1u)continue;
        seen[index&15u]=index+1u;
        if(steps){
            float in[J250_VM_IO][4];
            if(!fetchVertex(d,index,0,first,in))return;
            j250_position(&d->vs->program,plan,steps,in,cb,v.p);
        }else if(!softwareVertex(d,index,0,first,cb,&v))return;
        if(!(v.p[3]>=0.01f && v.p[3]<=65536.f))return;
        FLOAT x=x0+(1.f+v.p[0]/v.p[3])*w*.5f;
        FLOAT y=y0+(1.f-v.p[1]/v.p[3])*h*.5f;
        if(!(x>=-8192.f&&x<=8192.f&&y>=-8192.f&&y<=8192.f))return;
        if((LONG)x-2<l)l=(LONG)x-2;
        if((LONG)x+3>r)r=(LONG)x+3;
        if((LONG)y-2<u)u=(LONG)y-2;
        if((LONG)y+3>b)b=(LONG)y+3;
    }
    if(l>=*right||r<=*left||u>=*bottom||b<=*top)return;
    if(l>*left)*left=l;
    if(r<*right)*right=r;
    if(u>*top)*top=u;
    if(b<*bottom)*bottom=b;
}
#endif
/* 1: native eligible, 0: requires reference renderer, -1: invalid fetch. */
static int nativeVertex(Device *d,UINT index,UINT instance,UINT first,J250SwVertex *v,const J250Constants cb[2][J250_VM_CB])
{
    float color[4],coord[2]={0};
    if(!softwareVertex(d,index,instance,first,cb[0],v))return d->vs->programmable?0:-1;
    if(d->ps->programmable){
        float in[3][4]={{0}};memcpy(in[1],v->c,16);memcpy(in[2],v->uv,16);
        if(!d->ps->nativePlan||!j250_comp_vertex(&d->ps->plan,in,cb[1],color,coord))return 0;
    }else{
        for(UINT j=0;j<4;j++)color[j]=v->c[(d->ps->color>>(2*j))&3u];
        if(d->ps->textured)memcpy(coord,v->uv,8);
    }
    memcpy(v->c,color,16);memcpy(v->uv,coord,8);return 1;
}
static int nativePolygon(Device *d,Texture *t,const UINT order[3],UINT instance,UINT first,BOOL scheduled,
                         const J250Constants cb[2][J250_VM_CB],J250SwVertex out[J250_NATIVE_MAX_CLIPPED],UINT *n)
{
    J250SwVertex v[3];
    for(UINT j=0;j<3;j++){
        int r=nativeVertex(d,order[j],instance,first,&v[j],cb);
        if(r!=1)return r;
    }
    if(scheduled){if(!j250_native_clip(v,out,n))return 0;}
    else{memcpy(out,v,sizeof(v));*n=3;}
    if(d->hasViewport)for(UINT j=0;j<*n;j++){
        float *xy=out[j].p;
        xy[0]=((xy[0]+1)*d->viewport.Width+2*d->viewport.TopLeftX)/t->width-1;
        xy[1]=1-((1-xy[1])*d->viewport.Height+2*d->viewport.TopLeftY)/t->height;
        if(scheduled){xy[0]=j250_native_clamp(xy[0],-1.f,1.f);xy[1]=j250_native_clamp(xy[1],-1.f,1.f);}
    }
    return 1;
}
static void softwareDraw(Device *d,Texture *t,Texture *input,J250TriangleStream stream,UINT instances,UINT first)
{
    J250Constants cb[2][J250_VM_CB]={0};
    D3D10DDI_MAPPED_SUBRESOURCE map={0};
    if(!constantsForDraw(d,cb))return;
    J250SwTarget target={0};
    target.width=t->width;target.height=t->height;target.bgra=colorLayout(t->format);
    target.blend=d->blend?d->blend->mode:0;target.cull=d->raster?d->raster->cull:6;
    target.max_depth=1.f;
    if(d->blend){target.bs=&d->blend->state;memcpy(target.blend_factor,d->blendFactor,16);}
    target.w=(FLOAT)t->width;target.h=(FLOAT)t->height;target.right=(LONG)t->width;target.bottom=(LONG)t->height;
    target.ps=d->ps->programmable?&d->ps->program:NULL;target.constants=cb[1];target.swizzle=d->ps->color;
    if(d->hasViewport){target.x=d->viewport.TopLeftX;target.y=d->viewport.TopLeftY;target.w=d->viewport.Width;target.h=d->viewport.Height;target.min_depth=d->viewport.MinDepth;target.max_depth=d->viewport.MaxDepth;}
    if(d->raster&&d->raster->scissor){
        if(!d->hasScissor)return;
        if(d->scissor.left>target.left)target.left=d->scissor.left;
        if(d->scissor.top>target.top)target.top=d->scissor.top;
        if(d->scissor.right<target.right)target.right=d->scissor.right;
        if(d->scissor.bottom<target.bottom)target.bottom=d->scissor.bottom;
    }
    if(target.left>=target.right||target.top>=target.bottom)return;
    J250DepthState default_depth={0};default_depth.depth_enable=default_depth.depth_write=1;default_depth.depth_func=2;
    if(d->depthView){
        Texture *z=d->depthView->resource;
        if(z->width!=t->width||z->height!=t->height){fail(d,E_INVALIDARG);return;}
        target.depth=(uint32_t*)z->buffer;target.depth_pitch=z->width;target.depth16=z->format==DXGI_FORMAT_D16_UNORM;target.depth24=z->format==DXGI_FORMAT_D24_UNORM_S8_UINT;
        target.ds=d->depth?&d->depth->state:&default_depth;target.depth_flags=d->depthView->flags;target.stencil_ref=d->stencilRef;
    }
    D3D10DDI_MAPPED_SUBRESOURCE texmap={0};J250SwTexture tex={0};
    HRESULT hr;
    J250SwBindings bindings={0};
    Texture *locked[16]={0};
    if(input&&target.ps&&target.ps->resource_mask){
        target.bindings=&bindings;
        for(UINT i=0;i<target.ps->count;i++){
            const J250Instruction *ins=&target.ps->ins[i];
            if(ins->op!=69u)continue;
            UINT s=ins->tex_slot,k=ins->samp_slot;
            if(s>=16||k>=16||!d->samplers[k]||!d->inputs[s]){fail(d,E_INVALIDARG);goto unlockInputs;}
            Sampler *sampler=d->samplers[k];
            bindings.samplers[k]=sampler->bits|(sampler->address_w<<6);
            J250SwTexture *slot=&bindings.textures[s];
            if(slot->pixels)continue;
            Texture *tx=d->inputs[s]->resource;
            if(!tx||tx->allocation==t->allocation||!colorFormat(tx->format)||d->inputs[s]->firstMip){
                fail(d,E_INVALIDARG);goto unlockInputs;
            }
            for(UINT j=0;j<16;j++)if(locked[j]==tx){*slot=bindings.textures[j];break;}
            if(slot->pixels)continue;
            hr=lockTexture(d,tx,D3D10_DDI_CPU_ACCESS_READ,0,&texmap);
            if(FAILED(hr)){
                j2log("mapSRV",(tx->width<<16)|tx->height,(tx->format<<16)|s,tx->allocation);
                j2log("mapDraw",(t->width<<16)|t->height,d->ps->program.resource_mask,
                      (d->vs->ir3Ready<<17)|(d->ps->ir3Ready<<16)|d->ps->program.count);
                fail(d,hr);goto unlockInputs;
            }
            locked[s]=tx;
            *slot=(J250SwTexture){texmap.pData,tx->width,tx->height,texmap.RowPitch,colorLayout(tx->format),0,tx->volumeDepth};
        }
    }else if(input){
        hr=lockTexture(d,input,D3D10_DDI_CPU_ACCESS_READ,0,&texmap);
        if(FAILED(hr)){fail(d,hr);return;}
        tex.pixels=texmap.pData;tex.width=input->width;tex.height=input->height;tex.pitch=texmap.RowPitch;
        tex.bgra=colorLayout(input->format);tex.bits=drawSampler(d)->bits;target.texture=&tex;
        if(input->volumeDepth){tex.depth=input->volumeDepth;tex.bits|=drawSampler(d)->address_w<<6;}
    }
    hr=lockTexture(d,t,D3D10_DDI_CPU_ACCESS_MASK,0,&map);
    if(FAILED(hr)){
        if(target.bindings){fail(d,hr);goto unlockInputs;}
        if(input)releaseMap(d,input);
#ifdef J250_WP81_TRACE
        if(!d->vs->ir3Ready){fail(d,hr);return;}
        if(d->ir3Reject){failAt(d,hr,d->ir3Reject);return;}
        if(d->ps->textured&&!d->ps->tgsiReady){fail(d,hr);return;}
        if(!d->ps->programmable&&!d->ps->tgsiReady){fail(d,hr);return;}
        if(!d->ps->programmable&&!d->ps->ir3Ready){fail(d,hr);return;}
        if(!d->ps->tgsiReady){
            for(UINT i=0;i<d->ps->program.count;i++){
                UINT op=d->ps->program.ins[i].op;
                if(op!=0&&op!=54&&op!=56&&op!=50&&op!=62&&op!=69){
                    failAt(d,hr,2560u|(op&511u));return;
                }
            }
            fail(d,hr);return;
        }
        if(!d->ps->ir3Ready){fail(d,hr);return;}
        if(!d->layout||!d->layout->mask){fail(d,hr);return;}
        if(FAILED(d->failure)){fail(d,hr);return;}
#endif
        fail(d,hr);return;
    }
    target.pixels=map.pData;target.pitch=map.RowPitch;
    UINT order[3];int next=0,fault=0;target.execution_fault=&fault;
    for(UINT instance=0;instance<instances&&!fault;instance++){
        J250TriangleStream iter=stream;
        while((next=j250_next_triangle(&iter,order))>0){
            J250SwVertex v[3];
            for(UINT j=0;j<3;j++)if(!softwareVertex(d,order[j],instance,first,cb[0],&v[j])){fault=2;break;}
            if(fault)break;
            j250_sw_triangle(&target,v);if(fault)break;
        }
        if(next<0)break;
    }
    if(next<0)fail(d,E_INVALIDARG);
#ifdef J250_RT_TRIAL
    if(fault){
        static LONG faults;
        LONG n=InterlockedIncrement(&faults);
        if(n<=3||!(n&(n-1))){
            Shader *shader=fault==2?d->vs:d->ps;
            J250Program *p=&shader->program;
            UINT inputs=0,outputs=0;
            for(UINT r=0;r<J250_VM_IO;r++){
                if(p->inputs[r])inputs|=1u<<r;
                if(p->outputs[r])outputs|=1u<<r;
            }
            j2log("vmFault",n,(fault<<24)|(d->vs->ir3Ready<<17)|(d->ps->ir3Ready<<16)|p->count,(t->width<<16)|t->height);
            j2log("vmIO",inputs,outputs,p->resource_mask);
            for(UINT i=0;i<p->count;i+=3)
                j2log("vmOps",p->ins[i].op,i+1<p->count?p->ins[i+1].op:0xff,i+2<p->count?p->ins[i+2].op:0xff);
        }
    }
#endif
    if(fault){d->failure=E_FAIL;fail(d,d->failure);}
    hr=releaseMap(d,t);if(FAILED(hr))fail(d,hr);
    if(input&&!target.bindings){hr=releaseMap(d,input);if(FAILED(hr))fail(d,hr);}
unlockInputs:
    for(UINT s=0;s<16;s++)if(locked[s]){
        hr=releaseMap(d,locked[s]);if(FAILED(hr))fail(d,hr);
    }
}
static void storeVertex(Device *d,const J250SwVertex *v,UINT i)
{
    UINT *dst=i<3?d->batch.frame.vertices+8u*i:d->batch.extra+8u*(i-3u);
    memcpy(dst,v->p,16);memcpy(dst+4,v->c,16);memcpy(d->uv[i],v->uv,8);
}
static void storeFan(Device *d,const J250SwVertex *poly,UINT n,UINT *total)
{
    for(UINT k=1;k+1<n;k++){
        storeVertex(d,poly,(*total)++);
        storeVertex(d,poly+k,(*total)++);
        storeVertex(d,poly+k+1,(*total)++);
    }
}
static void recordDraw(D3D10DDI_HDEVICE h,UINT count,UINT start,INT base,BOOL indexed,UINT instances,UINT first)
{
    Device *d=h.pDrvPrivate;
    Texture *t=d->target?d->target->resource:NULL;
    D3DDDICB_ESCAPE call={0};
    J250_DRAW *request=&d->batch.frame;
    if(FAILED(d->failure)){fail(d,d->failure);return;}
    if(count<3||!instances||d->suppressDraw)return;
    if(instances-1u>UINT32_MAX-first){fail(d,E_INVALIDARG);return;}
    BOOL strip=d->topology==D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    UINT targetWire=0;
    BOOL scheduled=t&&dxgiToWireFormat(t->format,&targetWire,NULL,NULL)&&j250_render_color32(targetWire)&&t->width<=4096&&
        !(((t->width*4U+J250_RENDER_ROW_ALIGNMENT-1u)&~(J250_RENDER_ROW_ALIGNMENT-1u))&127U);
#ifdef J250_TEST_SCRATCH_DRAW
    scheduled=FALSE;
#endif
    BOOL software=d->vs&&d->ps&&
        ((d->ps->programmable&&!d->ps->nativePlan)||d->depthView||!scheduled||(d->blend&&d->blend->mode==3));
    if(d->hasViewport==1){
        D3D10_DDI_VIEWPORT *vp=&d->viewport;
        if(t&&(vp->TopLeftX<0||vp->TopLeftY<0||vp->TopLeftX+vp->Width>t->width||vp->TopLeftY+vp->Height>t->height||
               vp->TopLeftX!=(LONG)vp->TopLeftX||vp->TopLeftY!=(LONG)vp->TopLeftY||vp->Width!=(LONG)vp->Width||vp->Height!=(LONG)vp->Height))software=TRUE;
    }
#ifdef J250_TEST_SCRATCH_DRAW
    software=FALSE;
#endif
    if(!d->vs || !d->ps || !t || (indexed&&d->ib&&d->ib->mapped) || t->mapped || t->offered || count<3 ||
       (!strip && d->topology!=D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLELIST) ||
       (!software&&!scheduled&&(!t->cleared||t->width!=64||t->height!=64||!d->cb->pfnEscapeCb||
                     !d->cb->pfnLockCb||!d->cb->pfnUnlockCb))||(indexed&&!d->ib)){
        fail(d,E_INVALIDARG);return;
    }

#ifdef J250_TEST_SCRATCH_DRAW
    if(d->vs->programmable||d->ps->programmable||d->depthView){fail(d,E_NOTIMPL);return;}
#endif
    J250Constants nativeCB[2][J250_VM_CB]={0};
    if(!constantsForDraw(d,nativeCB))return;
    if(!software&&d->blend&&(d->blend->mode==3||(!scheduled&&d->blend->mode))){fail(d,E_NOTIMPL);return;}
    Texture *input=NULL;
    for(UINT r=1;r<3;r++){
        UINT need=d->ps->programmable?d->ps->program.inputs[r]:r==1?15u:d->ps->textured?3u:0u;
        UINT have=d->vs->programmable?d->vs->program.outputs[r]:r==1?15u:d->vs->textured?3u:0u;
        if(need&~have){fail(d,E_INVALIDARG);return;}
    }
    if(d->ps->textured||(d->ps->programmable&&d->ps->program.sampled)){
        View *view=d->inputs[d->ps->programmable?d->ps->program.resource_slot:0];
        input=view?view->resource:NULL;
        for(UINT s=0;s<16;s++)if((d->ps->program.resource_mask&(1u<<s))&&d->inputs[s]&&
           d->inputs[s]->resource&&d->inputs[s]->resource->volumeDepth){
            software=TRUE;scheduled=FALSE;
        }
        if(input&&input->volumeDepth){
            if(!d->ps->programmable||!d->ps->program.resource_mask){fail(d,E_NOTIMPL);return;}
            software=TRUE;scheduled=FALSE;
        }
        if(!input||input->mapped||input->offered||input->allocation==t->allocation||!drawSampler(d)||
           !colorFormat(input->format)){fail(d,E_INVALIDARG);return;}
#ifndef J250_TEST_SCRATCH_DRAW
        if(!colorFormat(input->format)||(((input->width*4U+J250_RENDER_ROW_ALIGNMENT-1u)&~(J250_RENDER_ROW_ALIGNMENT-1u))&127U))software=TRUE;
#else
        if(!scheduled){fail(d,E_NOTIMPL);return;}
#endif
    }
    if(d->hasViewport==2)return;
    LONG left=0,top=0,right=(LONG)t->width,bottom=(LONG)t->height;
    if(!software&&d->hasViewport){
        D3D10_DDI_VIEWPORT *vp=&d->viewport;
        if(!vp->Width||!vp->Height)return;
        if(vp->TopLeftX<0||vp->TopLeftY<0||vp->TopLeftX+vp->Width>t->width||
           vp->TopLeftY+vp->Height>t->height||vp->TopLeftX!=(LONG)vp->TopLeftX||
           vp->TopLeftY!=(LONG)vp->TopLeftY||vp->Width!=(LONG)vp->Width||vp->Height!=(LONG)vp->Height){
            fail(d,E_NOTIMPL);return;
        }
        left=(LONG)vp->TopLeftX;top=(LONG)vp->TopLeftY;
        right=left+(LONG)vp->Width;bottom=top+(LONG)vp->Height;
    }
    if(d->raster&&d->raster->scissor){
        if(!d->hasScissor)return;
        if(d->scissor.left>left)left=d->scissor.left;
        if(d->scissor.top>top)top=d->scissor.top;
        if(d->scissor.right<right)right=d->scissor.right;
        if(d->scissor.bottom<bottom)bottom=d->scissor.bottom;
    }
    if(left>=right||top>=bottom)return;
    /* JRB2 currently allocates ten X bits to the optional scissor. Unclipped
     * 4K targets fit the native hardware fields; a wide clipped target must
     * not silently truncate X into the Y field. */
    if(!software&&(left||top||right!=(LONG)t->width||bottom!=(LONG)t->height)&&
       (left>1023||right>1024))software=TRUE;
    d->clipMin=d->clipMax=0;
    if(!software&&(left||top||right!=(LONG)t->width||bottom!=(LONG)t->height)){
        if(!scheduled){fail(d,E_NOTIMPL);return;}
        d->clipMin=((UINT)left<<8)|((UINT)top<<18);
        d->clipMax=32U|((UINT)(right-1)<<8)|((UINT)(bottom-1)<<18);
    }
    UINT available=inputCapacity(d,instances,first);
    if(!available){fail(d,E_INVALIDARG);return;}
    UINT limit=indexed?((d->ib->byteCount-d->indexOffset)>>(d->indexSize==2?1:2)):available;
    if(start>limit||count>limit-start){fail(d,E_INVALIDARG);return;}
    J250TriangleStream stream={0};stream.start=start;stream.count=count;stream.strip=strip;
    stream.available=available;stream.base=base;
    if(indexed){stream.indices=d->ib->buffer+d->indexOffset;stream.index_size=d->indexSize;stream.index_count=limit;}
    if(!j250_validate_draw(&stream)){fail(d,E_INVALIDARG);return;}
    {J250TriangleStream probe=stream;UINT tri[3];if(!j250_next_triangle(&probe,tri))return;}
    /* Preflight every expanded vertex and every instance before writing any
     * target. If a native restriction fails, the whole draw uses the reference
     * renderer; never replay an already submitted prefix on the CPU. */
    /* Cache a complete native batch during preflight. Small draws (including
     * desktop quads) then need only one pass through VS, clipping and fetch.
     * No commands are published until the entire draw has passed. */
#ifdef J250_WP81_TRACE
    d->ir3Reject=0;
#endif
    if(d->vs&&d->vs->compilePending)compileShader(d,d->vs);
    if(d->ps&&d->ps->compilePending)compileShader(d,d->ps);
    BOOL useIr3=scheduled&&d->vs->ir3Ready&&d->ps->ir3Ready&&(!d->blend||!j250_dual_source(&d->blend->state));
#ifdef J250_RT_TRIAL
    /* HTML glyph atlases may be secondary SRVs. Do not force DWM's
     * GPU-only composition surfaces through a CPU read lock. */
    if(!d->strictHardware&&d->htmlGlyphMasks){
        BOOL mask=t->format==DXGI_FORMAT_A8_UNORM;
        if(input){
            mask|=input->format==DXGI_FORMAT_A8_UNORM||input->format==DXGI_FORMAT_R8_UNORM;
            for(UINT slot=0;slot<16&&!mask;slot++){
                if(!(d->ps->program.resource_mask&(1u<<slot))||!d->inputs[slot])continue;
                Texture *tx=d->inputs[slot]->resource;
                if(tx&&(tx->format==DXGI_FORMAT_A8_UNORM||tx->format==DXGI_FORMAT_R8_UNORM))mask=TRUE;
            }
        }
        if(mask){useIr3=FALSE;software=TRUE;}
    }
    if(input&&input->levels==1){
        /* DWM uses small alpha textures for captions and window icons.
         * Their eligibility depends on the shader, not texture size. */
        /* Window damage may span several quads. Use one fixed GPU draw
         * when the complete clipped geometry fits; never split a prefix. */
        if(useIr3&&!software&&!d->strictHardware&&d->ps->nativePlan&&count<=J250_MAX_VERTICES&&instances==1&&
           (input->format==DXGI_FORMAT_B8G8R8X8_UNORM||input->format==DXGI_FORMAT_B8G8R8A8_UNORM||
            input->format==DXGI_FORMAT_R8G8B8A8_UNORM)){
            /* A valid pixel specialization does not imply the VS can be
             * evaluated with three registers. Keep IR3 on any rejection. */
            J250TriangleStream iter=stream;
            UINT order[3],total=0;
            int next;
            while((next=j250_next_triangle(&iter,order))>0){
                J250SwVertex poly[J250_NATIVE_MAX_CLIPPED];UINT n=0;
                if(nativePolygon(d,t,order,0,first,TRUE,nativeCB,poly,&n)!=1||
                   (n>2&&3*(n-2)>J250_MAX_VERTICES-total))break;
                if(n>2)storeFan(d,poly,n,&total);
            }
            if(!next){
                if(total){t->history=t->cleared=0;submitVertices(d,t,input,total);}
                return;
            }
        }
    }
#endif
    if(useIr3){
        if(d->vs->program.gather){
            /* Expand only indexed-constant shaders. Preserve restart, winding
             * and per-instance addressing. IR3 still handles raster and PS. */
            for(UINT instance=0;instance<instances;instance++){
                J250TriangleStream it=stream;
                UINT order[3],used=0;
#ifdef J250_RT_TRIAL
                UINT keys[32],slots[32]={0};
#endif
                int next;
                while((next=j250_next_triangle(&it,order))>0){
                    for(UINT j=0;j<3;j++){
#ifdef J250_RT_TRIAL
                        UINT bucket=order[j]&31u;
                        if(slots[bucket]&&keys[bucket]==order[j]){
                            memcpy(d->gathered[used],d->gathered[slots[bucket]-1],sizeof(d->gathered[0]));
                            ++used;continue;
                        }
                        keys[bucket]=order[j];slots[bucket]=used+1;
#endif
                        float in[J250_VM_IO][4]={{0}};
                        for(UINT r=0;r<J250_VM_IO;r++)if(d->vs->program.inputs[r]){
                            if((d->vs->program.vertex_id|d->vs->program.instance_id)&(1u<<r)){
                                UINT id=(d->vs->program.vertex_id&(1u<<r))?order[j]:instance;
                                for(UINT lane=0;lane<4;lane++)in[r][lane]=j250_float(id);
                                continue;
                            }
                            if(!d->layout){fail(d,E_INVALIDARG);return;}
                            const J250InputElement *el=&d->layout->element[r];
                            Texture *vb=d->vb[el->slot];
                            J250InputBuffer b={vb->buffer,vb->byteCount,d->stride[el->slot],d->vertexOffset[el->slot]};
                            if(!j250_input_fetch(&b,el,order[j],instance,first,in[r])){fail(d,E_INVALIDARG);return;}
                        }
                        if(j250_execute_regs(&d->vs->program,in,nativeCB[0],d->gathered[used++],NULL,NULL,J250_VM_IO)!=J250_VM_OK){
                            fail(d,E_NOTIMPL);return;
                        }
                    }
                    if(used==96){
                        if(!submitCustomIr3Draw(d,t,input,used,0,0,FALSE,FALSE,1,0,left,top,right,bottom,NULL,TRUE)){fail(d,E_NOTIMPL);return;}
                        used=0;
#ifdef J250_RT_TRIAL
                        memset(slots,0,sizeof(slots));
#endif
                    }
                }
                if(next<0||(used&&!submitCustomIr3Draw(d,t,input,used,0,0,FALSE,FALSE,1,0,left,top,right,bottom,NULL,TRUE))){
                    fail(d,E_INVALIDARG);return;
                }
            }
            t->history=t->cleared=0;
            return;
        }
#ifdef J250_WP81
        /* Depth draws cannot use the CPU tile bounds below. Keep the original
         * index range intact up to the hardware limit. Split on a multiple
         * of six so 16-bit indices retain their original dword alignment. */
        UINT rangeLimit=d->depthView?65535u:96u;
        /* Rejoin adjacent ranges from the same DrawIndexed when they
         * touch the same blocks. Keep the original primitive order, packet
         * boundary and exact index bytes. Never join separate API draws. */
        if(indexed&&!strip&&instances==1&&count>rangeLimit&&count%3u==0){
            UINT pending=0;
            for(UINT offset=0;offset<count;){
                UINT n=count-offset;
                if(n>rangeLimit)n=d->depthView?65532u:96u;
                LONG l=left,u=top,r=right,b=bottom;
                boundTiles(d,t,&stream,offset,n,first,nativeCB[0],&l,&u,&r,&b);
                while(!d->depthView&&offset+n<count&&(offset+n)%(8u*96u)){
                    UINT more=count-offset-n;
                    if(more>96u)more=96u;
                    LONG x=left,y=top,endx=right,endy=bottom;
                    boundTiles(d,t,&stream,offset+n,more,first,nativeCB[0],&x,&y,&endx,&endy);
                    if(!j250_join_bounds(l,u,r,b,x,y,endx,endy))break;
                    if(x<l)l=x;
                    if(y<u)u=y;
                    if(endx>r)r=endx;
                    if(endy>b)b=endy;
                    n+=more;
                }
                BOOL last=d->depthView||offset+n==count||((offset+n)%(8u*96u))==0;
                if(!submitCustomIr3Draw(d,t,input,n,start+offset,base,TRUE,FALSE,1,first,l,u,r,b,&pending,last)){
                    fail(d,FAILED(d->failure)?d->failure:E_NOTIMPL);return;
                }
                if(FAILED(d->failure))return;
                if(!pending)t->history=t->cleared=0;
                offset+=n;
            }
            return;
        }
        if(instances==1)boundTiles(d,t,&stream,0,count,first,nativeCB[0],&left,&top,&right,&bottom);
#endif
        if(submitCustomIr3Draw(d,t,input,count,start,base,indexed,strip,instances,first,left,top,right,bottom,NULL,TRUE)){
            t->history=t->cleared=0;return;
        }
    }
    /* A8 glyph masks cannot be submitted as packed 32-bit render targets.
     * Keep native A8/R8 sampling on color targets, and handle mask writes
     * through the byte-pitched reference path. */
    if(t->format==DXGI_FORMAT_R8_UNORM){fail(d,E_NOTIMPL);return;}
    if(t->format==DXGI_FORMAT_A8_UNORM||
       (input&&(input->format==DXGI_FORMAT_A8_UNORM||input->format==DXGI_FORMAT_R8_UNORM)))software=TRUE;
    if(d->strictHardware){
        d->softwareDrawsRejected++;
        fail(d,E_NOTIMPL);return;
    }
    UINT order[3],total=0;int next=0;
    BOOL cached=scheduled&&!software;
    for(UINT instance=0;instance<instances;instance++){
        J250TriangleStream iter=stream;
        while((next=j250_next_triangle(&iter,order))>0){
            if(!software){
                J250SwVertex poly[J250_NATIVE_MAX_CLIPPED];UINT n=0;
                int status=nativePolygon(d,t,order,instance,first,scheduled,nativeCB,poly,&n);
                if(status<0){fail(d,E_INVALIDARG);return;}
                if(!status){
#ifdef J250_TEST_SCRATCH_DRAW
                    fail(d,E_INVALIDARG);return;
#else
                    software=TRUE;
#endif
                }else if(!scheduled){
                    if(total>J250_MAX_VERTICES-3u){fail(d,E_INVALIDARG);return;}total+=3;
                }else if(cached){
                    UINT needed=n>2?3*(n-2):0;
                    if(needed>J250_MAX_VERTICES-total)cached=FALSE;
                    else storeFan(d,poly,n,&total);
                }
            }
            if(software){
                for(UINT j=0;j<3;j++){
                    float attrs[J250_VM_IO][4];
                    if(!fetchVertex(d,order[j],instance,first,attrs)){fail(d,E_INVALIDARG);return;}
                }
            }
        }
        if(next<0){fail(d,E_INVALIDARG);return;}
    }
    if(!software&&cached){
        if(total){t->history=t->cleared=0;submitVertices(d,t,input,total);}
        return;
    }
    if(scheduled)total=0;
    if(software){
        if(!colorFormat(t->format)){fail(d,E_NOTIMPL);return;}
        softwareDraw(d,t,input,stream,instances,first);return;
    }
    UINT history=scheduled?0:t->history;
    if(history>J250_MAX_VERTICES-total){fail(d,E_INVALIDARG);return;}
    BOOL bgra=colorLayout(t->format)!=0;
    request->result=0;request->fence=0;request->magic=J250_DRAW_MAGIC;
    request->background=bgra?swapRB(t->background):t->background;
    for(UINT i=0;i<history;i++){
        UINT *dst=i<3?request->vertices+8u*i:d->batch.extra+8u*(i-3u);
        memcpy(dst,t->vertices+8u*i,32u);
    }
    total=history;
    for(UINT instance=0;instance<instances;instance++){
        J250TriangleStream iter=stream;
        while((next=j250_next_triangle(&iter,order))>0){
            J250SwVertex poly[J250_NATIVE_MAX_CLIPPED];UINT n=0;
            if(nativePolygon(d,t,order,instance,first,scheduled,nativeCB,poly,&n)!=1){fail(d,E_FAIL);return;}
            for(UINT k=1;k+1<n;k++){
                UINT fan[3]={0,k,k+1u};
                for(UINT j=0;j<3;j++){
                    storeVertex(d,&poly[fan[j]],total++);
                }
                if(scheduled&&total==J250_MAX_VERTICES){
                    t->history=t->cleared=0;submitVertices(d,t,input,total);total=0;
                    if(FAILED(d->failure))return;
                }
            }
        }
        if(next<0){fail(d,E_INVALIDARG);return;}
    }
    if(scheduled){if(total){t->history=t->cleared=0;submitVertices(d,t,input,total);}return;}
    if(total==history)return;
    call.pPrivateDriverData=request;call.PrivateDriverDataSize=sizeof(*request);
    if(total>3){
        request->magic=J250_BATCH_MAGIC;
        d->batch.count=total;
        call.PrivateDriverDataSize=sizeof(d->batch);
    }
    call.Flags.HardwareAccess=1;
    if(!drainDraws(d))return;
    HRESULT status=d->cb->pfnEscapeCb(d->rt,&call);
    if(FAILED(status) || request->result!=J250_DRAW_COMPLETE || !request->fence){
        fail(d,FAILED(status)?status:E_FAIL);return;
    }
    /* Synchronize with the preceding clear. Never keep the allocation locked
       across an escape or expose stale contents after an unlock failure. */
    D3DDDICB_LOCK lock={0};
    lock.hAllocation=t->allocation;
    lock.Flags.LockEntire=1;lock.Flags.WriteOnly=1;
    status=d->cb->pfnLockCb(d->rt,&lock);
    if(FAILED(status)){fail(d,status);return;}
    D3DDDICB_UNLOCK unlock={0};
    unlock.NumAllocations=1;unlock.phAllocations=&lock.hAllocation;
    BOOL valid=lock.pData && lock.hAllocation==t->allocation;
    if(bgra)for(UINT i=0;i<4096;i++)request->pixels[i]=swapRB(request->pixels[i]);
    if(valid)memcpy(lock.pData,request->pixels,sizeof(request->pixels));
    status=d->cb->pfnUnlockCb(d->rt,&unlock);
    if(FAILED(status) || !valid){
        d->failure=FAILED(status)?status:E_FAIL;
        fail(d,d->failure);return;
    }
    memcpy(t->vertices,request->vertices,96U);
    if(total>3)memcpy(t->vertices+24,d->batch.extra,(total-3)*32U);
    t->history=total;
}
static void emitDraw(D3D10DDI_HDEVICE h,UINT count,UINT start,INT base,BOOL indexed,UINT instances,UINT first)
{
    recordDraw(h,count,start,base,indexed,instances,first);
#ifdef J250_RT_TRIAL
    /* Publish HTML draws at DDI boundaries, keeping intra-draw GPU batching. */
    Device *d=h.pDrvPrivate;
    if(d->htmlGlyphMasks&&d->stagedDraws)drainDraws(d);
#endif
}
static void APIENTRY drawTriangle(D3D10DDI_HDEVICE h,UINT count,UINT start)
{frameStep(((Device*)h.pDrvPrivate),11);emitDraw(h,count,start,0,FALSE,1,0);}
static void APIENTRY drawIndexed(D3D10DDI_HDEVICE h,UINT count,UINT start,INT base)
{frameStep(((Device*)h.pDrvPrivate),11);emitDraw(h,count,start,base,TRUE,1,0);}
static void APIENTRY drawInstanced(D3D10DDI_HDEVICE h,UINT count,UINT instances,UINT start,UINT first)
{emitDraw(h,count,start,0,FALSE,instances,first);}
static void APIENTRY drawIndexedInstanced(D3D10DDI_HDEVICE h,UINT count,UINT instances,UINT start,INT base,UINT first)
{emitDraw(h,count,start,base,TRUE,instances,first);}
static void indirectDraw(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r,UINT offset,BOOL indexed)
{
    Device *d=h.pDrvPrivate;Texture *t=r.pDrvPrivate;J250IndirectDraw a;
    if(!t||t->owner!=d||!t->isBuffer||t->mapped||!(t->misc&D3D11_DDI_RESOURCE_MISC_DRAWINDIRECT_ARGS)||
       !j250_indirect_draw(t->buffer,t->byteCount,offset,indexed,&a)){fail(d,E_INVALIDARG);return;}
    emitDraw(h,a.count,a.start,a.base,indexed,a.instances,a.first);
}
static void APIENTRY drawInstancedIndirect(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r,UINT offset)
{indirectDraw(h,r,offset,FALSE);}
static void APIENTRY drawIndexedInstancedIndirect(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r,UINT offset)
{indirectDraw(h,r,offset,TRUE);}
static void APIENTRY destroyDevice(D3D10DDI_HDEVICE h)
{
    Device *d=h.pDrvPrivate;D3DDDICB_DESTROYCONTEXT a={0};a.hContext=d->context;
    j2log("destroy",d->failure,d->modePresents,d->modeRotation);
    drainDraws(d);
    for(UINT i=0;i<2;i++)for(UINT b=0;b<4;b++)for(UINT j=0;j<8;j++)
        if(!freePacked(d,&d->streamPool[i][b][j]))fail(d,E_FAIL);
    HRESULT hr=d->cb->pfnDestroyContextCb(d->rt,&a);
    if(FAILED(hr))fail(d,hr);
    else memset(d,0,sizeof(*d));
}
static Texture *surface(Device *d,DXGI_DDI_HRESOURCE h)
{
    Texture *t=(Texture*)h;
    return d&&t&&t->owner==d&&t->allocation&&!t->mapped&&!t->offered?t:NULL;
}
static HRESULT APIENTRY presentFrame(DXGI_DDI_ARG_PRESENT *a)
{
    if(a&&a->hDevice)presentStep(((Device*)a->hDevice),0);
    DXGIDDICB_PRESENT p={0};
    Device *d;
    Texture *src,*dst;
    if(!a||!a->hDevice||a->SrcSubResourceIndex||a->DstSubResourceIndex)return E_INVALIDARG;
    d=(Device*)a->hDevice;
    presentStep(d,1);
    if(a->Flags.Flip)presentStep(d,2);
    if(a->Flags.Blt)presentStep(d,3);
    if(a->Flags.Value&~3u)presentStep(d,4);
    if(a->hDstResource)presentStep(d,5);
    if(!d->present||!d->context)return DXGI_ERROR_UNSUPPORTED;
    if(a->Flags.Value&~3u||(a->Flags.Flip&&a->hDstResource))
        j2log("presentFlags",a->Flags.Value,!!a->hDstResource,a->FlipInterval);
#ifdef J250_WP81
    if(a->Flags.Flip){
        DXGI_DDI_PRESENT_FLAGS flip={0};flip.Flip=1;
        if(a->Flags.Value!=flip.Value||a->hDstResource)return DXGI_ERROR_UNSUPPORTED;
    }else
#endif
    if(a->Flags.Value&~1U)return DXGI_ERROR_UNSUPPORTED;
    src=surface(d,a->hSurfaceToPresent);dst=surface(d,a->hDstResource);
    presentStep(d,6);
    if(!src||(a->hDstResource&&!dst)||src==dst)return E_INVALIDARG;
    presentStep(d,7);
    if(a->Flags.Flip&&!(src->bind&D3D10_DDI_BIND_PRESENT)){
        j2log("flipBind",src->bind,src->width,src->height);return DXGI_ERROR_UNSUPPORTED;
    }
    presentStep(d,8);
    if(!drainBatch(d,JBR_PRESENT))return d->failure;
    if(FAILED(d->failure))return d->failure;
    p.hContext=d->context;p.pDXGIContext=a->pDXGIContext;
    p.hSrcAllocation=src->allocation;p.hDstAllocation=dst?dst->allocation:0;
    presentStep(d,9);
    HRESULT result=d->present(d->rt,&p);
    if(d->modeRotation>1&&++d->modePresents<=2)
        j2log("rotPresent",result,a->Flags.Value,(src->width<<16)|(dst?dst->width:0));
    if(FAILED(result))j2log("presentError",result,a->Flags.Value,(src->width<<16)|src->height);
    presentStep(d,FAILED(result)?11:10);
    if(FAILED(result)){
        for(UINT bit=0;bit<16;bit++)if((UINT)result&(1u<<bit))presentStep(d,12+bit);
    }
    return result;
}
static HRESULT APIENTRY mode(DXGI_DDI_ARG_SETDISPLAYMODE *a)
{
    D3DDDICB_SETDISPLAYMODE m={0};
    if(a&&a->hDevice)frameStep(((Device*)a->hDevice),12);
    Texture *t=a?surface((Device*)a->hDevice,a->hResource):NULL;
    if(!t||a->SubResourceIndex)return E_INVALIDARG;
    if(!t->owner->cb->pfnSetDisplayModeCb)return DXGI_ERROR_UNSUPPORTED;
    m.hPrimaryAllocation=t->allocation;
    HRESULT result=t->owner->cb->pfnSetDisplayModeCb(t->owner->rt,&m);
    t->owner->modePresents=0;
    j2log("setMode",result,t->width,t->height);
    if(SUCCEEDED(result))frameStep(t->owner,14);
    return result;
}
static HRESULT APIENTRY priority(DXGI_DDI_ARG_SETRESOURCEPRIORITY *a)
{
    D3DDDICB_SETPRIORITY p={0};
    Texture *t=a?surface((Device*)a->hDevice,a->hResource):NULL;
    if(!t)return E_INVALIDARG;
    if(!t->owner->cb->pfnSetPriorityCb)return DXGI_ERROR_UNSUPPORTED;
    p.NumAllocations=1;p.HandleList=&t->allocation;p.pPriorities=&a->Priority;
    HRESULT result=t->owner->cb->pfnSetPriorityCb(t->owner->rt,&p);
    return result;
}
static HRESULT APIENTRY residency(DXGI_DDI_ARG_QUERYRESOURCERESIDENCY *a)
{
    if(a&&a->hDevice)frameStep(((Device*)a->hDevice),23);
    D3DDDICB_QUERYRESIDENCY q={0};
    D3DDDI_RESIDENCYSTATUS status;
    Device *d;
    if(!a||!a->hDevice||!a->pStatus||!a->pResources||!a->Resources)return E_INVALIDARG;
    d=(Device*)a->hDevice;
    if(!d->cb->pfnQueryResidencyCb)return DXGI_ERROR_UNSUPPORTED;
    q.NumAllocations=1;q.pResidencyStatus=&status;
    for(UINT i=0;i<a->Resources;i++){
        Texture *t=surface(d,a->pResources[i]);HRESULT hr;
        if(!t)return E_INVALIDARG;
        q.HandleList=&t->allocation;status=0;
        hr=d->cb->pfnQueryResidencyCb(d->rt,&q);
        if(FAILED(hr))return hr;
        if(status<1||status>3)return E_FAIL;
        a->pStatus[i]=(DXGI_DDI_RESIDENCY)status;
    }
    return S_OK;
}
static HRESULT APIENTRY gammaCaps(DXGI_DDI_ARG_GET_GAMMA_CONTROL_CAPS *a)
{
    if(a&&a->hDevice)frameStep(((Device*)a->hDevice),24);
    if(!a||!a->pGammaCapabilities)return E_INVALIDARG;
    memset(a->pGammaCapabilities,0,sizeof(*a->pGammaCapabilities));
    return DXGI_ERROR_UNSUPPORTED;
}
static HRESULT APIENTRY rotateResources(DXGI_DDI_ARG_ROTATE_RESOURCE_IDENTITIES *a)
{
    if(a&&a->hDevice)frameStep(((Device*)a->hDevice),25);
    Device *d;
    Texture *first;
    if(!a||!a->pResources||!a->Resources||a->Resources>16)return E_INVALIDARG;
    d=(Device*)a->hDevice;first=surface(d,a->pResources[0]);
    if(!first)return E_INVALIDARG;
    for(UINT i=1;i<a->Resources;i++){
        Texture *t=surface(d,a->pResources[i]);
        if(!t||t->width!=first->width||t->height!=first->height||t->format!=first->format||
           t->bind!=first->bind)return E_INVALIDARG;
        for(UINT j=0;j<i;j++)if(a->pResources[i]==a->pResources[j])return E_INVALIDARG;
    }
    if(!drainDraws(d))return d->failure;
    D3DKMT_HANDLE saved=first->allocation;
    for(UINT i=0;i<a->Resources;i++){
        Texture *t=(Texture*)a->pResources[i];
        t->allocation=i+1<a->Resources?((Texture*)a->pResources[i+1])->allocation:saved;
        t->history=t->cleared=0;
    }
    return S_OK;
}
static HRESULT rotatedBlt(Device *d,Texture *src,Texture *dst,UINT rotation,
    UINT sx,UINT sy,UINT sw,UINT sh,UINT dx,UINT dy,UINT dw,UINT dh)
{
    BOOL half=rotation==DXGI_DDI_MODE_ROTATION_ROTATE180;
    if(rotation<2||rotation>4||!sw||!sh||dw!=(half?sw:sh)||dh!=(half?sh:sw)||
       src->allocation==dst->allocation||src->format!=dst->format||
       (src->format!=DXGI_FORMAT_B8G8R8A8_UNORM&&src->format!=DXGI_FORMAT_B8G8R8X8_UNORM&&
        src->format!=DXGI_FORMAT_R8G8B8A8_UNORM))return DXGI_ERROR_UNSUPPORTED;
    D3D10DDI_MAPPED_SUBRESOURCE in={0},out={0};
    HRESULT hr=lockTexture(d,src,D3D10_DDI_CPU_ACCESS_READ,0,&in);
    if(FAILED(hr))return hr;
    hr=lockTexture(d,dst,D3D10_DDI_CPU_ACCESS_MASK,0,&out);
    if(SUCCEEDED(hr)){
        for(UINT y=0;y<sh;y++){
            const UINT *row=(const UINT*)((BYTE*)in.pData+(sy+y)*in.RowPitch)+sx;
            for(UINT x=0;x<sw;x++){
                UINT u=half?sw-1-x:rotation==2?sh-1-y:y;
                UINT v=half?sh-1-y:rotation==2?x:sw-1-x;
                ((UINT*)((BYTE*)out.pData+(dy+v)*out.RowPitch))[dx+u]=row[x];
            }
        }
        hr=releaseMap(d,dst);
    }
    HRESULT unlocked=releaseMap(d,src);
    return FAILED(hr)?hr:unlocked;
}
static HRESULT APIENTRY bltFrame(DXGI_DDI_ARG_BLT *a)
{
    if(!a)return E_INVALIDARG;
    Device *d=(Device*)a->hDevice;
    Texture *src=surface(d,a->hSrcResource),*dst=surface(d,a->hDstResource);
    if(!src||!dst||src->allocation==dst->allocation||dst->usage==D3D10_DDI_USAGE_IMMUTABLE||
       a->DstLeft>a->DstRight||a->DstTop>a->DstBottom||
       a->DstRight>dst->width||a->DstBottom>dst->height)return E_INVALIDARG;
    /* Legacy Blt always consumes the entire source, even for an inset destination. */
    if(a->Rotate>1&&!(a->Flags.Value&~8u)&&!a->SrcSubresource&&!a->DstSubresource)
        return rotatedBlt(d,src,dst,a->Rotate,0,0,src->width,src->height,a->DstLeft,a->DstTop,
                          a->DstRight-a->DstLeft,a->DstBottom-a->DstTop);
    if((a->Flags.Value&~8u)||a->Rotate>DXGI_DDI_MODE_ROTATION_IDENTITY||a->SrcSubresource||
       a->DstSubresource||a->DstRight-a->DstLeft!=src->width||a->DstBottom-a->DstTop!=src->height||
       src->format!=dst->format)return DXGI_ERROR_UNSUPPORTED;
    if(src->width==dst->width&&src->height==dst->height)
        copy((D3D10DDI_HDEVICE){d},(D3D10DDI_HRESOURCE){dst},(D3D10DDI_HRESOURCE){src});
    else copyRegion((D3D10DDI_HDEVICE){d},(D3D10DDI_HRESOURCE){dst},0,a->DstLeft,a->DstTop,0,
                    (D3D10DDI_HRESOURCE){src},0,NULL);
    return d->failure;
}
static void APIENTRY checkFormat(D3D10DDI_HDEVICE h,DXGI_FORMAT format,UINT *out)
{
    UINT flags=0,wire=0,bc=0;
    (void)h;
    if(dxgiToWireFormat(format,&wire,&bc,&bc)){
        flags=D3D10_DDI_FORMAT_SUPPORT_SHADER_SAMPLE;
        if(format==DXGI_FORMAT_B8G8R8A8_UNORM||format==DXGI_FORMAT_R8G8B8A8_UNORM||
           format==DXGI_FORMAT_B8G8R8X8_UNORM||format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB||
           format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB||format==DXGI_FORMAT_R10G10B10A2_UNORM){
            flags|=D3D10_DDI_FORMAT_SUPPORT_RENDERTARGET|D3D10_DDI_FORMAT_SUPPORT_BLENDABLE;
        }
    }
    if(out)*out=flags;
}
static void APIENTRY checkCounterInfo(D3D10DDI_HDEVICE h,D3D10DDI_COUNTER_INFO *out)
{
    (void)h;
    /* No device-dependent performance counters are exposed. */
    if(out)memset(out,0,sizeof(*out));
}
static void APIENTRY checkCounter(D3D10DDI_HDEVICE h,D3D10DDI_QUERY query,
    D3D10DDI_COUNTER_TYPE *type,UINT *active,LPSTR name,UINT *names,
    LPSTR units,UINT *unitBytes,LPSTR description,UINT *descriptionBytes)
{
    (void)query;(void)type;(void)name;(void)units;(void)description;
    if(active)*active=0;
    if(names)*names=0;
    if(unitBytes)*unitBytes=0;
    if(descriptionBytes)*descriptionBytes=0;
    fail(h.pDrvPrivate,E_INVALIDARG);
}
static void APIENTRY checkSamples(D3D10DDI_HDEVICE h,DXGI_FORMAT format,UINT samples,UINT *out)
{
    UINT support=0;checkFormat(h,format,&support);
    if(out)*out=(support||depthFormat(format))&&samples==1;
}
static void APIENTRY flushImmediate(D3D10DDI_HDEVICE h)
{
    frameStep(((Device*)h.pDrvPrivate),26);
    Device *d=h.pDrvPrivate;
    if(!drainBatch(d,JBR_FLUSH))return;
    if(FAILED(d->failure))fail(d,d->failure);
}
static SIZE_T APIENTRY layoutSize(D3D10DDI_HDEVICE h,const D3D10DDIARG_CREATEELEMENTLAYOUT *a)
{(void)h;(void)a;return sizeof(Layout);}
static void APIENTRY createLayout(D3D10DDI_HDEVICE h,const D3D10DDIARG_CREATEELEMENTLAYOUT *a,
                                  D3D10DDI_HELEMENTLAYOUT out,D3D10DDI_HRTELEMENTLAYOUT rt)
{
    Device *d=h.pDrvPrivate;Layout *l=out.pDrvPrivate;
    (void)rt;
    if(!l||!a){fail(d,E_INVALIDARG);return;}
    if(a->NumElements>J250_IA_REGS){fail(d,E_INVALIDARG);return;}
    if(a->NumElements&&!a->pVertexElements){fail(d,E_INVALIDARG);return;}
    memset(l,0,sizeof(*l));
    for(UINT i=0;i<a->NumElements;i++){
        const D3D10DDIARG_INPUT_ELEMENT_DESC *e=a->pVertexElements+i;
        UINT r=e->InputRegister,fmt=j250_input_size(e->Format)?e->Format:0;
        UINT per=e->InputSlotClass==D3D10_DDI_INPUT_PER_INSTANCE_DATA;
#if defined(J250_TRACE_FRAME) && defined(J250_WP81_TRACE)
        if(!fmt){failAt(d,E_INVALIDARG,3072u|((UINT)e->Format&1023u));return;}
        if(r>=J250_IA_REGS){fail(d,E_INVALIDARG);return;}
        if(l->mask&(1U<<r)){fail(d,E_INVALIDARG);return;}
        if(e->InputSlot>=J250_IA_SLOTS){fail(d,E_INVALIDARG);return;}
#endif
        if(r>=J250_IA_REGS||(l->mask&(1U<<r))||e->InputSlot>=J250_IA_SLOTS||!fmt||
           (!per&&(e->InputSlotClass!=D3D10_DDI_INPUT_PER_VERTEX_DATA||e->InstanceDataStepRate))||
           e->AlignedByteOffset>2048u-j250_input_size(fmt)){fail(d,E_INVALIDARG);return;}
        for(UINT j=0;j<J250_IA_REGS;j++)if((l->mask&(1u<<j))&&l->element[j].slot==e->InputSlot&&
            (l->element[j].per_instance!=per||l->element[j].step!=e->InstanceDataStepRate)){fail(d,E_INVALIDARG);return;}
        l->element[r]=(J250InputElement){e->InputSlot,e->AlignedByteOffset,fmt,per,e->InstanceDataStepRate};l->mask|=1u<<r;
    }
    l->owner=d;
}
static SIZE_T APIENTRY rasterSize(D3D10DDI_HDEVICE h,const D3D10_DDI_RASTERIZER_DESC *a)
{(void)h;(void)a;return sizeof(Raster);}
static void APIENTRY createRaster(D3D10DDI_HDEVICE h,const D3D10_DDI_RASTERIZER_DESC *a,
                                  D3D10DDI_HRASTERIZERSTATE out,D3D10DDI_HRTRASTERIZERSTATE rt)
{
    Device *d=h.pDrvPrivate;Raster *r=out.pDrvPrivate;
    (void)rt;
    if(!r||!a||a->FillMode!=D3D10_DDI_FILL_SOLID||a->CullMode<1||a->CullMode>3){fail(d,E_NOTIMPL);return;}
    r->owner=d;r->cull=(a->CullMode-1U)|(a->FrontCounterClockwise?0:4);
    r->scissor=a->ScissorEnable;
    r->depth_clip_disable=!a->DepthClipEnable;
    float dbf=(float)a->DepthBias;
    memcpy(&r->depth_bias_offset,&dbf,4u);
    memcpy(&r->depth_bias_scale,&a->SlopeScaledDepthBias,4u);
}
static SIZE_T APIENTRY depthSize(D3D10DDI_HDEVICE h,const D3D10_DDI_DEPTH_STENCIL_DESC *a)
{(void)h;(void)a;return sizeof(Depth);}
static BOOL stencilFace(J250StencilFace *f,const D3D10_DDI_DEPTH_STENCILOP_DESC *a,UINT enable)
{
    if(!enable)return TRUE;
    if(a->StencilFunc<1||a->StencilFunc>8||a->StencilFailOp<1||a->StencilFailOp>8||
       a->StencilDepthFailOp<1||a->StencilDepthFailOp>8||a->StencilPassOp<1||a->StencilPassOp>8)return FALSE;
    f->enable=1;f->func=a->StencilFunc;f->fail=a->StencilFailOp;f->depth_fail=a->StencilDepthFailOp;f->pass=a->StencilPassOp;return TRUE;
}
static void APIENTRY createDepth(D3D10DDI_HDEVICE h,const D3D10_DDI_DEPTH_STENCIL_DESC *a,
                                 D3D10DDI_HDEPTHSTENCILSTATE out,D3D10DDI_HRTDEPTHSTENCILSTATE rt)
{
    Device *d=h.pDrvPrivate;Depth *s=out.pDrvPrivate;(void)rt;
    if(s)memset(s,0,sizeof(*s));
    if(!s||!a||(a->DepthEnable&&(a->DepthFunc<1||a->DepthFunc>8||a->DepthWriteMask>1))||
       (a->StencilEnable&&(!stencilFace(&s->state.face[0],&a->FrontFace,a->FrontEnable)||
        !stencilFace(&s->state.face[1],&a->BackFace,a->BackEnable)))){fail(d,E_INVALIDARG);return;}
    s->state.depth_enable=!!a->DepthEnable;s->state.depth_write=a->DepthWriteMask==1;s->state.depth_func=a->DepthFunc;
    s->state.stencil_enable=!!a->StencilEnable;s->state.read_mask=a->StencilReadMask;s->state.write_mask=a->StencilWriteMask;
    s->owner=d;
}
static void APIENTRY setDepth(D3D10DDI_HDEVICE h,D3D10DDI_HDEPTHSTENCILSTATE state,UINT ref)
{
    Device *d=h.pDrvPrivate;Depth *s=state.pDrvPrivate;
    if(s&&s->owner!=d){fail(d,E_INVALIDARG);return;}
    d->depth=s;d->stencilRef=ref&255u;
}
static SIZE_T APIENTRY depthViewSize(D3D10DDI_HDEVICE h,const D3D11DDIARG_CREATEDEPTHSTENCILVIEW *a)
{(void)h;(void)a;return sizeof(View);}
static void APIENTRY createDepthView(D3D10DDI_HDEVICE h,const D3D11DDIARG_CREATEDEPTHSTENCILVIEW *a,
    D3D10DDI_HDEPTHSTENCILVIEW out,D3D10DDI_HRTDEPTHSTENCILVIEW rt)
{
    Device *d=h.pDrvPrivate;View *v=out.pDrvPrivate;Texture *t=a?a->hDrvResource.pDrvPrivate:NULL;(void)rt;
    if(v)memset(v,0,sizeof(*v));
    if(!v||!t||t->owner!=d||!t->isDepth||a->Format!=t->format||a->ResourceDimension!=D3D10DDIRESOURCE_TEXTURE2D||
       a->Tex2D.MipSlice||a->Tex2D.FirstArraySlice||a->Tex2D.ArraySize!=1||(a->Flags&~3u)||
       (a->Format!=DXGI_FORMAT_D24_UNORM_S8_UINT&&(a->Flags&2u))||t->views==~0u){fail(d,E_INVALIDARG);return;}
    v->resource=t;v->flags=a->Flags;t->views++;
}
static void APIENTRY destroyDepthView(D3D10DDI_HDEVICE h,D3D10DDI_HDEPTHSTENCILVIEW view)
{
    Device *d=h.pDrvPrivate;View *v=view.pDrvPrivate;
    if(!v||!v->resource||v->resource->owner!=d||!v->resource->isDepth||!v->resource->views){fail(d,E_INVALIDARG);return;}
    if(d->depthView==v)d->depthView=NULL;
    v->resource->views--;memset(v,0,sizeof(*v));
}
static void APIENTRY clearDepthView(D3D10DDI_HDEVICE h,D3D10DDI_HDEPTHSTENCILVIEW view,UINT flags,FLOAT depth,UINT8 stencil)
{
    Device *d=h.pDrvPrivate;View *v=view.pDrvPrivate;Texture *t=v?v->resource:NULL;
    if(!t||t->owner!=d||!t->isDepth||(flags&~3u)||(flags&v->flags)||
       (t->format!=DXGI_FORMAT_D24_UNORM_S8_UINT&&(flags&2u))){fail(d,E_INVALIDARG);return;}
    if(t->allocation&&d->cb->pfnRenderCb){
        UINT val=(t->format==DXGI_FORMAT_D16_UNORM)?j250_depth16(depth):
                 j250_depth_clear(0u,t->format==DXGI_FORMAT_D24_UNORM_S8_UINT,flags,depth,stencil);
        send(d,t,NULL,val);
        return;
    }
    if(d->strictHardware){d->softwareDrawsRejected++;fail(d,E_NOTIMPL);return;}
    uint32_t *pixels=(uint32_t*)t->buffer;
    if(t->format==DXGI_FORMAT_D16_UNORM){
        UINT value=j250_depth16(depth);
        if(flags&1u)for(UINT i=0;i<t->byteCount/4u;i++)pixels[i]=value;
        return;
    }
    for(UINT i=0;i<t->byteCount/4u;i++)pixels[i]=j250_depth_clear(pixels[i],t->format==DXGI_FORMAT_D24_UNORM_S8_UINT,flags,depth,stencil);
}
static void APIENTRY viewports(D3D10DDI_HDEVICE h,UINT n,UINT clearCount,const D3D10_DDI_VIEWPORT *v)
{
    Device *d=h.pDrvPrivate;(void)clearCount;
    if(n>1||(n&&(!v||!(v->Width>=0&&v->Height>=0&&v->Width<=16384&&v->Height<=16384&&
        v->TopLeftX>=-16384&&v->TopLeftX<=16384&&v->TopLeftY>=-16384&&v->TopLeftY<=16384&&
        v->MinDepth>=0&&v->MaxDepth<=1&&v->MinDepth<=v->MaxDepth)))){fail(d,E_INVALIDARG);return;}
    d->hasViewport=n?1:2;if(n)d->viewport=*v;
}
static void APIENTRY scissors(D3D10DDI_HDEVICE h,UINT n,UINT clearCount,const D3D10_DDI_RECT *r)
{
    Device *d=h.pDrvPrivate;(void)clearCount;
    /* No geometry shader emits SV_ViewportArrayIndex on this pipeline.
     * The runtime can still restore the full scissor array. */
    if(n>16||(n&&!r)){fail(d,E_INVALIDARG);return;}
    d->hasScissor=!!n;if(n)d->scissor=*r;
}
static void APIENTRY setLayout(D3D10DDI_HDEVICE h,D3D10DDI_HELEMENTLAYOUT state)
{
    Device *d=h.pDrvPrivate;Layout *s=state.pDrvPrivate;
    if(s&&s->owner!=d){fail(d,E_INVALIDARG);return;}
    d->layout=s;
}
static void APIENTRY destroyLayout(D3D10DDI_HDEVICE h,D3D10DDI_HELEMENTLAYOUT state)
{
    Device *d=h.pDrvPrivate;Layout *s=state.pDrvPrivate;
    if(!s||s->owner!=d){fail(d,E_INVALIDARG);return;}
    if(d->layout==s)d->layout=NULL;
    drainDraws(d);
    for(UINT i=0;i<J250_IA_REGS;i++)if(!freePacked(d,&s->packed[i]))fail(d,E_FAIL);
    s->owner=NULL;
}
static void APIENTRY setRaster(D3D10DDI_HDEVICE h,D3D10DDI_HRASTERIZERSTATE state)
{
    Device *d=h.pDrvPrivate;Raster *s=state.pDrvPrivate;
    if(s&&s->owner!=d){fail(d,E_INVALIDARG);return;}
    d->raster=s;
}
static void APIENTRY destroyRaster(D3D10DDI_HDEVICE h,D3D10DDI_HRASTERIZERSTATE state)
{
    Device *d=h.pDrvPrivate;Raster *s=state.pDrvPrivate;
    if(!s||s->owner!=d){fail(d,E_INVALIDARG);return;}
    if(d->raster==s)d->raster=NULL;
    s->owner=NULL;
}
static void APIENTRY destroyDepth(D3D10DDI_HDEVICE h,D3D10DDI_HDEPTHSTENCILSTATE state)
{
    Device *d=h.pDrvPrivate;Depth *s=state.pDrvPrivate;
    if(!s||s->owner!=d){fail(d,E_INVALIDARG);return;}
    if(d->depth==s)d->depth=NULL;
    s->owner=NULL;
}
static SIZE_T APIENTRY blendSize(D3D10DDI_HDEVICE h,const D3D10_1_DDI_BLEND_DESC *a)
{ (void)h;(void)a;return sizeof(Blend); }
static void APIENTRY createBlend(D3D10DDI_HDEVICE h,const D3D10_1_DDI_BLEND_DESC *a,
    D3D10DDI_HBLENDSTATE out,D3D10DDI_HRTBLENDSTATE rt)
{
    Device *d=h.pDrvPrivate;Blend *b=out.pDrvPrivate;
    (void)rt;
    if(b)memset(b,0,sizeof(*b));
    if(!b||!a||a->AlphaToCoverageEnable){fail(d,E_INVALIDARG);return;}
    const D3D10_DDI_RENDER_TARGET_BLEND_DESC1 *r=&a->RenderTarget[0];
    if(r->RenderTargetWriteMask&~15u){fail(d,E_INVALIDARG);return;}
    J250BlendState *bs=&b->state;
    bs->mask=r->RenderTargetWriteMask;bs->enable=!!r->BlendEnable;
    if(bs->enable){
        if(!j250_blend_valid(r->SrcBlend)||!j250_blend_valid(r->DestBlend)||!j250_blend_valid(r->SrcBlendAlpha)||!j250_blend_valid(r->DestBlendAlpha)||
           r->BlendOp<1||r->BlendOp>5||r->BlendOpAlpha<1||r->BlendOpAlpha>5){fail(d,E_NOTIMPL);return;}
        bs->src=r->SrcBlend;bs->dst=r->DestBlend;bs->op=r->BlendOp;
        bs->src_alpha=r->SrcBlendAlpha;bs->dst_alpha=r->DestBlendAlpha;bs->op_alpha=r->BlendOpAlpha;
        b->mode=3;
        if(bs->mask==15u&&bs->op==1u&&bs->op_alpha==1u&&bs->src==2u&&
           bs->src_alpha==2u&&bs->dst==1u&&bs->dst_alpha==1u)b->mode=0;
        if(bs->mask==15u&&bs->op==1u&&bs->op_alpha==1u&&bs->src_alpha==2u&&bs->dst_alpha==6u&&bs->dst==6u&&(bs->src==2u||bs->src==5u))b->mode=bs->src==2u?1u:2u;
    }else if(bs->mask!=15u)b->mode=3;
    b->owner=d;
}
static void APIENTRY setBlend(D3D10DDI_HDEVICE h,D3D10DDI_HBLENDSTATE state,const FLOAT factor[4],UINT mask)
{
    Device *d=h.pDrvPrivate;Blend *b=state.pDrvPrivate;
    if(b&&b->owner!=d){fail(d,E_INVALIDARG);return;}
    d->blend=b;d->suppressDraw=!(mask&1);
    for(UINT i=0;i<4;i++)d->blendFactor[i]=factor?factor[i]:1.f;
}
static void APIENTRY destroyBlend(D3D10DDI_HDEVICE h,D3D10DDI_HBLENDSTATE state)
{
    Device *d=h.pDrvPrivate;Blend *b=state.pDrvPrivate;
    if(!b||b->owner!=d){fail(d,E_INVALIDARG);return;}
    if(d->blend==b)d->blend=NULL;
    b->owner=NULL;
}
static SIZE_T APIENTRY srvSize(D3D10DDI_HDEVICE h,const D3D11DDIARG_CREATESHADERRESOURCEVIEW *a)
{ (void)h;(void)a;return sizeof(View); }
static void APIENTRY createSrv(D3D10DDI_HDEVICE h,const D3D11DDIARG_CREATESHADERRESOURCEVIEW *a,
    D3D10DDI_HSHADERRESOURCEVIEW out,D3D10DDI_HRTSHADERRESOURCEVIEW rt)
{
    Device *d=h.pDrvPrivate;View *v=out.pDrvPrivate;
    Texture *t=a?a->hDrvResource.pDrvPrivate:NULL;
    (void)rt;
    if(v)v->resource=NULL;
    if(t&&t->volumeDepth){
        if(!v||t->owner!=d||!t->allocation||a->Format!=t->format||t->views==~0U||
           a->ResourceDimension!=D3D10DDIRESOURCE_TEXTURE3D||a->Tex3D.MostDetailedMip||a->Tex3D.MipLevels!=1){
            fail(d,E_INVALIDARG);return;
        }
        v->flags=0;v->resource=t;v->firstMip=0;v->mipCount=1;t->views++;return;
    }
    if(!v||!t||t->owner!=d||!(t->bind&D3D10_DDI_BIND_SHADER_RESOURCE)||!t->allocation||
       (!colorFormat(t->format))||a->Format!=(t->expandedRG8?DXGI_FORMAT_R8G8_UNORM:t->format)||
       a->ResourceDimension!=D3D10DDIRESOURCE_TEXTURE2D||a->Tex2D.MostDetailedMip>=t->levels||
       !a->Tex2D.MipLevels||a->Tex2D.MipLevels>t->levels-a->Tex2D.MostDetailedMip||
       a->Tex2D.ArraySize!=1||a->Tex2D.FirstArraySlice||t->views==~0U){
        fail(d,E_INVALIDARG);return;
    }
    v->flags=0;v->resource=t;v->firstMip=a->Tex2D.MostDetailedMip;v->mipCount=a->Tex2D.MipLevels;t->views++;
}
static void APIENTRY destroySrv(D3D10DDI_HDEVICE h,D3D10DDI_HSHADERRESOURCEVIEW handle)
{
    Device *d=h.pDrvPrivate;View *v=handle.pDrvPrivate;
    if(!v||!v->resource||v->resource->owner!=d||!v->resource->views){fail(d,E_INVALIDARG);return;}
    for(UINT i=0;i<128;i++)if(d->inputs[i]==v)d->inputs[i]=NULL;
    v->resource->views--;v->resource=NULL;
}
static void APIENTRY setInputs(D3D10DDI_HDEVICE h,UINT slot,UINT n,const D3D10DDI_HSHADERRESOURCEVIEW *views)
{
    Device *d=h.pDrvPrivate;
    if(!n)return;
    if(!views||slot>=128||n>128-slot){fail(d,E_INVALIDARG);return;}
    for(UINT i=0;i<n;i++){
        View *v=views[i].pDrvPrivate;
        if(v&&(!v->resource||v->resource->owner!=d)){fail(d,E_INVALIDARG);return;}
    }
    for(UINT i=0;i<n;i++)d->inputs[slot+i]=views[i].pDrvPrivate;
}
static SIZE_T APIENTRY samplerSize(D3D10DDI_HDEVICE h,const D3D10_DDI_SAMPLER_DESC *a)
{(void)h;(void)a;return sizeof(Sampler);}
static void APIENTRY createSampler(D3D10DDI_HDEVICE h,const D3D10_DDI_SAMPLER_DESC *a,
    D3D10DDI_HSAMPLER out,D3D10DDI_HRTSAMPLER rt)
{
    Device *d=h.pDrvPrivate;Sampler *s=out.pDrvPrivate;
    (void)rt;
    if(s)memset(s,0,sizeof(*s));
    if(!a||!s||(a->Filter&~0x95U)||a->AddressU<1||a->AddressU>5||a->AddressV<1||a->AddressV>5){fail(d,E_INVALIDARG);return;}
    UINT au=a->AddressU<=3?a->AddressU:1u;
    UINT av=a->AddressV<=3?a->AddressV:1u;
    UINT aw=a->AddressW<=3?a->AddressW:1u;
    s->min_filter=(a->Filter>>4)&1u;
    s->mag_filter=(a->Filter>>2)&1u;
    s->mip_filter=a->Filter&1u;
    s->address_u=(au%3u);s->address_v=(av%3u);s->address_w=(aw%3u);
    s->bits=s->min_filter|(s->mag_filter<<1)|(s->address_u<<2)|(s->address_v<<4);
    if(a->MinLOD>0.f)s->min_lod=(UINT)(a->MinLOD*64.f)&0x3ffu;
    if(a->MaxLOD>0.f&&a->MaxLOD<16.f)s->max_lod=(UINT)(a->MaxLOD*64.f)&0x3ffu;
    s->owner=d;
}
static void APIENTRY destroySampler(D3D10DDI_HDEVICE h,D3D10DDI_HSAMPLER handle)
{
    Device *d=h.pDrvPrivate;Sampler *s=handle.pDrvPrivate;
    if(!s||s->owner!=d){fail(d,E_INVALIDARG);return;}
    for(UINT i=0;i<16;i++)if(d->samplers[i]==s)d->samplers[i]=NULL;
    for(UINT stage=0;stage<5;stage++)for(UINT i=0;i<16;i++)
        if(d->stageSamplers[stage][i]==s)d->stageSamplers[stage][i]=NULL;
    s->owner=NULL;
}
static void APIENTRY setSamplers(D3D10DDI_HDEVICE h,UINT slot,UINT n,const D3D10DDI_HSAMPLER *states)
{
    Device *d=h.pDrvPrivate;
    if(!n)return;
    if(!states||slot>=16||n>16-slot){fail(d,E_INVALIDARG);return;}
    for(UINT i=0;i<n;i++){
        Sampler *s=states[i].pDrvPrivate;
        if(s&&s->owner!=d){fail(d,E_INVALIDARG);return;}
    }
    for(UINT i=0;i<n;i++)d->samplers[slot+i]=states[i].pDrvPrivate;
}
/* ClearState can unbind slots on stages outside the 9_1 pipeline. Never
 * dereference a null callback or silently accept an unsupported binding. */
static void APIENTRY unusedShader(D3D10DDI_HDEVICE h,D3D10DDI_HSHADER s)
{if(s.pDrvPrivate)fail(h.pDrvPrivate,E_NOTIMPL);}
static void APIENTRY unusedResources(D3D10DDI_HDEVICE h,UINT start,UINT n,const D3D10DDI_HSHADERRESOURCEVIEW *a)
{
    (void)start;
    for(UINT i=0;a&&i<n;i++)if(a[i].pDrvPrivate){fail(h.pDrvPrivate,E_NOTIMPL);return;}
}
/* RT initializes default sampler objects even on inactive stages. Keep
 * bindings independent; binding state does not imply shader support. */
static void stageSamplers(Device *d,UINT stage,UINT start,UINT n,const D3D10DDI_HSAMPLER *a)
{
    if(!n)return;
    if(!a||start>=16||n>16-start){fail(d,E_INVALIDARG);return;}
    for(UINT i=0;i<n;i++){
        Sampler *s=a[i].pDrvPrivate;
        if(s&&s->owner!=d){fail(d,E_INVALIDARG);return;}
    }
    for(UINT i=0;i<n;i++)d->stageSamplers[stage][start+i]=a[i].pDrvPrivate;
}
#define STAGE_SAMPLERS(name,index) \
static void APIENTRY name(D3D10DDI_HDEVICE h,UINT start,UINT n,const D3D10DDI_HSAMPLER *a) \
{stageSamplers(h.pDrvPrivate,index,start,n,a);}
STAGE_SAMPLERS(vsSamplers,0)
STAGE_SAMPLERS(gsSamplers,1)
STAGE_SAMPLERS(hsSamplers,2)
STAGE_SAMPLERS(dsSamplers,3)
STAGE_SAMPLERS(csSamplers,4)
#undef STAGE_SAMPLERS
static void APIENTRY unusedCB(D3D10DDI_HDEVICE h,UINT start,UINT n,const D3D10DDI_HRESOURCE *a)
{
    (void)start;
    for(UINT i=0;a&&i<n;i++)if(a[i].pDrvPrivate){fail(h.pDrvPrivate,E_NOTIMPL);return;}
}
static void APIENTRY unusedCB1(D3D10DDI_HDEVICE h,UINT start,UINT n,const D3D10DDI_HRESOURCE *a,const UINT *first,const UINT *count)
{(void)first;(void)count;unusedCB(h,start,n,a);}
static void APIENTRY unusedSO(D3D10DDI_HDEVICE h,UINT n,UINT clearCount,const D3D10DDI_HRESOURCE *a,const UINT *offsets)
{(void)clearCount;(void)offsets;unusedCB(h,0,n,a);}
static void APIENTRY setPredicate(D3D10DDI_HDEVICE h,D3D10DDI_HQUERY q,BOOL value)
{(void)value;if(q.pDrvPrivate)fail(h.pDrvPrivate,E_NOTIMPL);}
#include "j250_event.inc"
#include "j250_ddi11_1.inc"
static void deviceFunctions11_0(D3D11DDI_DEVICEFUNCS *f)
{
    memset(f,0,sizeof(*f));
#include "j250_device_common.inc"
    f->pfnCalcPrivateRasterizerStateSize=rasterSize;
    f->pfnCreateRasterizerState=createRaster;
    f->pfnCalcPrivateBlendStateSize=blendSize;
    f->pfnCreateBlendState=createBlend;
    f->pfnCalcPrivateShaderSize=shaderSize;
    f->pfnCreateVertexShader=createVS;
    f->pfnCreatePixelShader=createPS;
    f->pfnResourceCopyRegion=copyRegion;
    f->pfnResourceUpdateSubresourceUP=updatePixels;
    f->pfnDefaultConstantBufferUpdateSubresourceUP=updatePixels;
    f->pfnGsSetConstantBuffers=f->pfnHsSetConstantBuffers=f->pfnDsSetConstantBuffers=f->pfnCsSetConstantBuffers=unusedCB;
    f->pfnVsSetConstantBuffers=vsConstants;
    f->pfnPsSetConstantBuffers=psConstants;
    f->pfnFlush=flushImmediate;
    f->pfnRelocateDeviceFuncs=relocate11_0;
}
static void deviceFunctions11_1(D3D11_1DDI_DEVICEFUNCS *f)
{
    memset(f,0,sizeof(*f));
#include "j250_device_11plus.inc"
    f->pfnRelocateDeviceFuncs=relocate11_1;
}
#ifdef J250_WP81
static void APIENTRY checkSamples13(D3D10DDI_HDEVICE h,DXGI_FORMAT format,UINT samples,UINT flags,UINT *out)
{
    if(flags){if(out)*out=0;return;}
    checkSamples(h,format,samples,out);
}
static void APIENTRY relocate13(D3D10DDI_HDEVICE h,D3DWDDM1_3DDI_DEVICEFUNCS *table)
{(void)h;(void)table;}
static void deviceFunctions13(D3DWDDM1_3DDI_DEVICEFUNCS *f)
{
    memset(f,0,sizeof(*f));
#define J250_TABLE_13
#include "j250_device_11plus.inc"
#undef J250_TABLE_13
    f->pfnRelocateDeviceFuncs=relocate13;
}
#endif
static BOOL interfaceSupported(UINT interface,UINT version)
{
#ifdef J250_WP81
    if(interface==D3DWDDM1_3_DDI_INTERFACE_VERSION)
        return (version>>16)>=D3DWDDM1_3_DDI_BUILD_VERSION;
#endif
    return interface==D3D11_1_DDI_INTERFACE_VERSION||
        (interface==D3D11_0_DDI_INTERFACE_VERSION&&(version>>16)>=D3D11_0_DDI_BUILD_VERSION);
}
static SIZE_T APIENTRY deviceSize(D3D10DDI_HADAPTER h,const D3D10DDIARG_CALCPRIVATEDEVICESIZE *a)
{
    BOOL valid=VALID_ADAPTER(h) && a && interfaceSupported(a->Interface,a->Version);
#ifdef J250_WP81_PROBE
    /* Record phone 9.x selection before rejecting an unknown table ABI. */
    if(a && a->Interface==0xb0001u)traceStep(h,28);
#endif
    traceStep(h,valid?5:6);
    j2log("devSize", a?a->Interface:0, a?a->Version:0, valid?(UINT)sizeof(Device):0);
    return valid?sizeof(Device):0;
}
#ifdef J250_RT_TRIAL
static void j2log(const char *tag, UINT a, UINT b, UINT c)
{
    static LONG lines,vmLines,errors;
    if(tag[0]=='v'&&tag[1]=='m'){
        if(InterlockedIncrement(&vmLines)>256)return;
    }else if(tag[0]=='f'||(tag[0]=='d'&&tag[1]=='x')||tag[0]=='m'){
        if(InterlockedIncrement(&errors)>64)return;
    }else if(InterlockedIncrement(&lines)>256)return;
    HANDLE f = CreateFileA("C:\\J250FSetup\\rt_trial.txt", FILE_APPEND_DATA, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if(f==INVALID_HANDLE_VALUE&&GetModuleHandleW(L"WWAHost.exe")){
        WCHAR path[MAX_PATH];
        static const WCHAR name[]=L"J250Frames.txt";
        DWORD len=GetTempPathW(MAX_PATH,path);
        if(!len||len>MAX_PATH-sizeof(name)/sizeof(WCHAR))return;
        memcpy(path+len,name,sizeof(name));
        f=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    }
    if (f == INVALID_HANDLE_VALUE) return;
    char buf[128];
    int n = 0;
    while (tag[n] && n < 40) { buf[n] = tag[n]; n++; }
    UINT vals[4] = {GetCurrentProcessId(),a, b, c};
    static const char hx[] = "0123456789ABCDEF";
    for (int i = 0; i < 4; i++) {
        buf[n++] = ' ';
        for (int s = 28; s >= 0; s -= 4) buf[n++] = hx[(vals[i] >> s) & 15];
    }
    buf[n++] = '\r'; buf[n++] = '\n';
    DWORD w = 0;
    WriteFile(f, buf, (DWORD)n, &w, NULL);
    CloseHandle(f);
}
#endif
static HRESULT APIENTRY createDevice(D3D10DDI_HADAPTER h,D3D10DDIARG_CREATEDEVICE *a)
{
    D3DDDICB_CREATECONTEXT ctx={0};Device *d;HRESULT hr;
    j2log("CreateDevice", a?a->Interface:0, a?a->Version:0, a?a->Flags:0);
    traceStep(h,7);
    if(!VALID_ADAPTER(h) || !a || !interfaceSupported(a->Interface,a->Version) ||
       !a->hDrvDevice.pDrvPrivate || !a->p11DeviceFuncs || !a->pKTCallbacks ||
       !a->p11UMCallbacks || !a->p11UMCallbacks->pfnSetErrorCb)return E_INVALIDARG;
    d=a->hDrvDevice.pDrvPrivate;
    memset(d,0,sizeof(*d));d->ddiInterface=a->Interface;d->cb=a->pKTCallbacks;d->rt=a->hRTDevice.handle;
#ifdef J250_WP81_TRACE
    d->traceHandle=h;
#ifdef J250_TRACE_FRAME
    /* Probe once per device. Older drivers keep receiving ordinary JRB2. */
    TraceAdapter *trace=traceAdapter(h);
    if(trace){
        UINT probe[48]={0};
        D3DDDICB_QUERYADAPTERINFO q={0};
        q.pPrivateDriverData=probe;q.PrivateDriverDataSize=sizeof(probe);
        d->batchTrace=SUCCEEDED(trace->query(trace->rt,&q))&&probe[0]==J250_RENDER_DIAG_MAGIC;
    }
#endif
#endif
    {
        WCHAR strictVal[8]={0};
#ifdef J250_RT_TRIAL
        d->htmlGlyphMasks=GetModuleHandleW(L"WWAHost.exe")!=NULL;
#endif
        if(GetEnvironmentVariableW(L"J250_STRICT_HARDWARE",strictVal,8)&&strictVal[0]==L'1')
            d->strictHardware=1u;
    }
    if(!d->rt || !d->cb->pfnCreateContextCb || !d->cb->pfnDestroyContextCb ||
       !d->cb->pfnAllocateCb || !d->cb->pfnDeallocateCb || !d->cb->pfnRenderCb)return E_INVALIDARG;
    d->error=a->p11UMCallbacks->pfnSetErrorCb;d->layer=a->hRTCoreLayer;
    ctx.EngineAffinity=1;
    hr=d->cb->pfnCreateContextCb(d->rt,&ctx);
    j2log("context",hr,ctx.CommandBufferSize,ctx.AllocationListSize);
    traceStep(h,FAILED(hr)?8:9);
    if(FAILED(hr))return hr;
    d->context=ctx.hContext;
    if(!d->context || !buffers(d,ctx.pCommandBuffer,ctx.CommandBufferSize,ctx.pAllocationList,ctx.AllocationListSize)){
        if(d->context)destroyDevice(a->hDrvDevice);
        return E_FAIL;
    }
#ifdef J250_WP81
    if(a->Interface==D3DWDDM1_3_DDI_INTERFACE_VERSION)deviceFunctions13(a->pWDDM1_3DeviceFuncs);
    else
#endif
    if(a->Interface==D3D11_1_DDI_INTERFACE_VERSION)deviceFunctions11_1(a->p11_1DeviceFuncs);
    else deviceFunctions11_0(a->p11DeviceFuncs);
    if(a->DXGIBaseDDI.pDXGIBaseCallbacks)d->present=a->DXGIBaseDDI.pDXGIBaseCallbacks->pfnPresentCb;
    if(a->DXGIBaseDDI.pDXGIDDIBaseFunctions)dxgiFunctions(a);
    if(a->Interface>=D3D11_1_DDI_INTERFACE_VERSION&&a->ppfnRetrieveSubObject)
        *a->ppfnRetrieveSubObject=retrieveSubObject;
    return S_OK;
}
static HRESULT APIENTRY versions(D3D10DDI_HADAPTER h,UINT32 *count,UINT64 *out)
{
    if(!VALID_ADAPTER(h) || !count)return E_INVALIDARG;
    traceStep(h,!out?1:(*count<2u?2:3));
    j2log("versions_in", out?1:0, *count, 0);
#if defined(J250_WP81) && !defined(J250_WP81_PROBE)
    if(out&&*count<3u){*count=3;return DXGI_ERROR_MORE_DATA;}
    if(out){out[0]=D3DWDDM1_3_DDI_SUPPORTED;out[1]=D3D11_1_DDI_SUPPORTED;out[2]=D3D11_0_DDI_SUPPORTED;}
    *count=3;return S_OK;
#else
    if(out&&*count<2u){*count=2;return DXGI_ERROR_MORE_DATA;}
    if(out){
        out[0]=D3D11_1_DDI_SUPPORTED;
#ifdef J250_WP81_PROBE
        out[1]=(UINT64)0xb0001u<<32;
#else
        out[1]=D3D11_0_DDI_SUPPORTED;
#endif
    }
    *count=2;return S_OK;
#endif
}
static HRESULT APIENTRY caps(D3D10DDI_HADAPTER h,const D3D10_2DDIARG_GETCAPS *a)
{
    UINT bytes;
    if(!VALID_ADAPTER(h)||!a||!a->pData)return E_INVALIDARG;
    traceStep(h,10u+((UINT)a->Type&15u));
    switch(a->Type){
    case D3D11DDICAPS_THREADING:bytes=sizeof(D3D11DDI_THREADING_CAPS);break;
    case D3D11DDICAPS_SHADER:bytes=sizeof(D3D11DDI_SHADER_CAPS);break;
    case D3D11DDICAPS_3DPIPELINESUPPORT:bytes=sizeof(D3D11DDI_3DPIPELINESUPPORT_CAPS);break;
    case D3D11_1DDICAPS_D3D11_OPTIONS:bytes=sizeof(D3D11_1DDI_D3D11_OPTIONS_DATA);break;
    case D3D11_1DDICAPS_ARCHITECTURE_INFO:bytes=sizeof(D3D11_1DDI_ARCHITECTURE_INFO_DATA);break;
    case D3D11_1DDICAPS_SHADER_MIN_PRECISION_SUPPORT:bytes=sizeof(D3D11_DDI_SHADER_MIN_PRECISION_SUPPORT_DATA);break;
#ifdef J250_WP81
    case D3DWDDM1_3DDICAPS_D3D11_OPTIONS1:bytes=sizeof(D3DWDDM1_3DDI_D3D11_OPTIONS_DATA1);break;
    case D3DWDDM1_3DDICAPS_MARKER:bytes=sizeof(D3DWDDM1_3DDI_MARKER_TYPE);break;
#endif
    default:j2log("unknownCap",a->Type,a->DataSize,0);traceStep(h,26);return E_NOTIMPL;
    }
    j2log("caps_in", (UINT)a->Type, (UINT)a->DataSize, (UINT)bytes);
    if(a->DataSize!=bytes){traceStep(h,27);return E_INVALIDARG;}
    memset(a->pData,0,bytes);
    /* Opt-in shell trial. 9_1 is a test target, not a conformance claim.
     * Never advertise this in the display-only or scratch build. */
#if defined(J250_SHELL_TRIAL_93) && !defined(J250_TEST_SCRATCH_DRAW)
    if(a->Type==D3D11DDICAPS_3DPIPELINESUPPORT)
        ((D3D11DDI_3DPIPELINESUPPORT_CAPS*)a->pData)->Caps=
            D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11_1DDI_3DPIPELINELEVEL_9_1)|
            D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11_1DDI_3DPIPELINELEVEL_9_2)|
            D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11_1DDI_3DPIPELINELEVEL_9_3);
    else if(a->Type==D3D11_1DDICAPS_ARCHITECTURE_INFO)
        ((D3D11_1DDI_ARCHITECTURE_INFO_DATA*)a->pData)->TileBasedDeferredRenderer=TRUE;
    else if(a->Type==D3D11_1DDICAPS_SHADER_MIN_PRECISION_SUPPORT){
        D3D11_DDI_SHADER_MIN_PRECISION_SUPPORT_DATA *mp=a->pData;
        mp->PixelShaderMinPrecision=D3D11_DDI_SHADER_MIN_PRECISION_16_BIT;
        mp->AllOtherStagesMinPrecision=D3D11_DDI_SHADER_MIN_PRECISION_16_BIT;
    }
#elif defined(J250_SHELL_TRIAL_91) && !defined(J250_TEST_SCRATCH_DRAW)
    if(a->Type==D3D11DDICAPS_3DPIPELINESUPPORT)
        ((D3D11DDI_3DPIPELINESUPPORT_CAPS*)a->pData)->Caps=
            D3D11DDI_ENCODE_3DPIPELINESUPPORT_CAP(D3D11_1DDI_3DPIPELINELEVEL_9_1);
#endif
#if defined(J250_RT_TRIAL) && defined(J250_SHELL_TRIAL_93) && !defined(J250_TEST_SCRATCH_DRAW)
    /* Experimental RT DWM path: request the SM4 interface only for trials. */
    if(a->Type==D3D11DDICAPS_3DPIPELINESUPPORT)
        ((D3D11DDI_3DPIPELINESUPPORT_CAPS*)a->pData)->Caps|=1u;
#endif
    j2log("caps_out", (UINT)a->Type, *(UINT*)a->pData, 0);
    return S_OK;
}
static HRESULT APIENTRY closeAdapter(D3D10DDI_HADAPTER h)
{
#ifdef J250_WP81_TRACE
    TraceAdapter *t=traceAdapter(h);
    if(!t)return E_INVALIDARG;
    InterlockedExchange(&t->used,0);
    return S_OK;
#else
    return VALID_ADAPTER(h)?S_OK:E_INVALIDARG;
#endif
}
HRESULT APIENTRY OpenAdapter10_2(D3D10DDIARG_OPENADAPTER *a)
{
    struct j250_render_adapter_info i={0};D3DDDICB_QUERYADAPTERINFO q={0};
    D3D10_2DDI_ADAPTERFUNCS *f;HRESULT hr;
    if(!a || !a->pAdapterFuncs_2 || !a->pAdapterCallbacks || !a->pAdapterCallbacks->pfnQueryAdapterInfoCb)return E_INVALIDARG;
    q.pPrivateDriverData=&i;q.PrivateDriverDataSize=sizeof(i);
    j2log("OpenAdapter_in", a->Interface, a->Version, 0);
    hr=a->pAdapterCallbacks->pfnQueryAdapterInfoCb(a->hRTAdapter.handle,&q);
    j2log("OpenAdapter_q", (UINT)hr, i.magic, i.version);
#ifdef J250_RT_TRIAL
    static UINT lastFailure;
    UINT v[12]={0};
    q.pPrivateDriverData=v;q.PrivateDriverDataSize=sizeof(v);
    if(SUCCEEDED(a->pAdapterCallbacks->pfnQueryAdapterInfoCb(a->hRTAdapter.handle,&q))&&v[0]!=lastFailure){
        lastFailure=v[0];
        j2log("kPresent",v[0],v[1],v[2]);
        j2log("kSource",v[3],v[4],v[5]);
        j2log("kDest",v[6],v[7],v[8]);
        j2log("kDamage",v[9],v[10],v[11]);
    }
#endif
    if(FAILED(hr))return hr;
    if(i.magic!=J250_RENDER_ADAPTER_MAGIC || i.version!=J250_RENDER_USER_ABI_VERSION ||
       i.size!=sizeof(i) || i.command_mask!=J250_RENDER_USER_COMMAND_MASK || !i.max_commands ||
       i.max_commands>J250_RENDER_MAX_COMMANDS || i.max_allocations<2 ||
       i.max_allocations>J250_RENDER_MAX_ALLOCATION_LIST || i.flags || i.reserved)return E_FAIL;
#ifdef J250_WP81_TRACE
    UINT slot=0;
    while(slot<64 && InterlockedCompareExchange(&adapters[slot].used,1,0))++slot;
    if(slot==64)return E_OUTOFMEMORY;
    adapters[slot].rt=a->hRTAdapter.handle;
    adapters[slot].query=a->pAdapterCallbacks->pfnQueryAdapterInfoCb;
    a->hAdapter.pDrvPrivate=&adapters[slot];
    traceStep(a->hAdapter,0);
#else
    a->hAdapter.pDrvPrivate=(void*)&adapterTag;
#endif
    f=a->pAdapterFuncs_2;f->pfnGetSupportedVersions=versions;f->pfnGetCaps=caps;
    f->pfnCalcPrivateDeviceSize=deviceSize;f->pfnCreateDevice=createDevice;f->pfnCloseAdapter=closeAdapter;
    return S_OK;
}
/* A D3D10 runtime may probe the second INF slot. The old OpenAdapter10
 * contract has a smaller adapter table and cannot be aliased to OpenAdapter10_2.
 * Only the negotiated 11.0/11.1 entry point is implemented at present. */
HRESULT APIENTRY OpenAdapter10(D3D10DDIARG_OPENADAPTER *a)
{(void)a;return DXGI_ERROR_UNSUPPORTED;}
