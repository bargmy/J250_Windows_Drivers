/* SPDX-License-Identifier: MIT
 * ABI-correct Direct3D 11.1 adapters for the implemented resource paths.
 * These functions do not establish a complete 9.x pipeline. In particular,
 * changing the adapter capability mask is not part of this integration.
 * Signatures are checked by assignments to the original WDK 8.1 tables.
 */
static void APIENTRY vsConstants11_1(D3D10DDI_HDEVICE h,UINT start,UINT n,
    const D3D10DDI_HRESOURCE *r,const UINT *first,const UINT *count)
{setConstantRanges(h,0,start,n,r,first,count);}
static void APIENTRY psConstants11_1(D3D10DDI_HDEVICE h,UINT start,UINT n,
    const D3D10DDI_HRESOURCE *r,const UINT *first,const UINT *count)
{setConstantRanges(h,1,start,n,r,first,count);}

static BOOL copyFlags11_1(Device *d,UINT flags)
{
    /* These are optimization permissions, not requests to omit synchronization.
     * The current queue submits immediately; preserving discarded contents is
     * legal. TILEABLE does not require a tile-local copy. */
    if(flags&~(D3D11_1DDI_COPY_NO_OVERWRITE|D3D11_1DDI_COPY_DISCARD|D3D11_1DDI_COPY_TILEABLE)){
        fail(d,E_INVALIDARG);return FALSE;
    }
    return TRUE;
}
static BOOL emptyBox11_1(const D3D10_DDI_BOX *b)
{return b&&(b->left>=b->right||b->top>=b->bottom||b->front>=b->back);}

static void APIENTRY updatePixels11_1(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r,UINT sub,
    const D3D10_DDI_BOX *box,const void *pixels,UINT stride,UINT depth,UINT flags)
{
    Device *d=h.pDrvPrivate;Texture *t=r.pDrvPrivate;
    if(!copyFlags11_1(d,flags)||emptyBox11_1(box))return;
    if(t&&t->isBuffer&&(t->bind&D3D10_DDI_BIND_CONSTANT_BUFFER)){
        UINT off,bytes;
        if(t->owner!=d||sub||!pixels||t->mapped||t->usage!=D3D10_DDI_USAGE_DEFAULT||
           !bufferRange(t,box,&off,&bytes)||(off&15u)||(bytes&15u)){
            fail(d,E_INVALIDARG);return;
        }
        memcpy(t->buffer+off,pixels,bytes);t->gpuCurrent=0;return;
    }
    updatePixels(h,r,sub,box,pixels,stride,depth);
}

/* Keep HRESULT propagation separate from the void D3D callback. DXGI Blt1
 * must return a lock failure to its caller without poisoning a device whose
 * allocation was never acquired or written. */
static HRESULT overlapCopy11_1(Device *d,Texture *dst,Texture *src,UINT dx,UINT dy,
    const D3D10_DDI_BOX *box)
{
    D3D10DDI_MAPPED_SUBRESOURCE map={0};
    UINT bpp,bc;
    if(!src||!dst||src->owner!=d||dst->owner!=d||!src->allocation||
       src->allocation!=dst->allocation||src->mapped||dst->mapped||src->offered||dst->offered||
       dst->usage==D3D10_DDI_USAGE_IMMUTABLE||src->format!=dst->format||
       !dxgiToWireFormat(src->format,NULL,&bpp,&bc)||src->width!=dst->width||src->height!=dst->height)
        return E_INVALIDARG;
    if(FAILED(d->failure))return d->failure;
    if(emptyBox11_1(box))return S_OK;
    if(!box2D(src,box))return E_INVALIDARG;
    UINT sx=box?(UINT)box->left:0,sy=box?(UINT)box->top:0;
    UINT w=box?(UINT)(box->right-box->left):src->width;
    UINT rows=box?(UINT)(box->bottom-box->top):src->height;
    if(dx>dst->width||dy>dst->height||w>dst->width-dx||rows>dst->height-dy)
        return E_INVALIDARG;
    if(dx==sx&&dy==sy)return S_OK;
    if(bc)return DXGI_ERROR_UNSUPPORTED;
    HRESULT hr=lockTexture(d,dst,D3D10_DDI_CPU_ACCESS_READ|D3D10_DDI_CPU_ACCESS_WRITE,0,&map);
    if(FAILED(hr))return hr;
    for(UINT j=0;j<rows;j++){
        UINT row=dy>sy?rows-1u-j:j;
        memmove((BYTE*)map.pData+(dy+row)*map.RowPitch+dx*bpp,
                (BYTE*)map.pData+(sy+row)*map.RowPitch+sx*bpp,w*bpp);
    }
    src->history=src->cleared=dst->history=dst->cleared=0;
    return releaseMap(d,dst);
}

static void APIENTRY copyRegion11_1(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE dest,UINT ds,
    UINT dx,UINT dy,UINT dz,D3D10DDI_HRESOURCE source,UINT ss,const D3D10_DDI_BOX *box,UINT flags)
{
    Device *d=h.pDrvPrivate;Texture *dst=dest.pDrvPrivate,*src=source.pDrvPrivate;
    if(!copyFlags11_1(d,flags)||emptyBox11_1(box))return;
    if(dst&&src&&(dst->isBuffer||src->isBuffer)){
        UINT off,bytes;
        if(ds||ss||dy||dz||!dst->isBuffer||!src->isBuffer||dst->owner!=d||src->owner!=d||
           dst->mapped||src->mapped||dst->usage==D3D10_DDI_USAGE_IMMUTABLE||
           !bufferRange(src,box,&off,&bytes)||dx>dst->byteCount||bytes>dst->byteCount-dx||
           (((dst->bind|src->bind)&D3D10_DDI_BIND_CONSTANT_BUFFER)&&((dx|off|bytes)&15u))){
            fail(d,E_INVALIDARG);return;
        }
        memmove(dst->buffer+dx,src->buffer+off,bytes);dst->gpuCurrent=0;return;
    }
    /* Overlap is supported by 11.1. Lock one physical allocation once, then
     * memmove rows in the direction that preserves all source pixels. */
    if(src&&dst&&src->allocation&&src->allocation==dst->allocation){
        if(ds||ss||dz){fail(d,E_INVALIDARG);return;}
        HRESULT hr=overlapCopy11_1(d,dst,src,dx,dy,box);
        if(FAILED(hr))fail(d,hr);
        return;
    }
    copyRegion(h,dest,ds,dx,dy,dz,source,ss,box);
}

static void APIENTRY clearView11_1(D3D10DDI_HDEVICE h,D3D11DDI_HANDLETYPE type,
    VOID *handle,const FLOAT color[4],const D3D10_DDI_RECT *rects,UINT count)
{
    Device *d=h.pDrvPrivate;
    if(type!=D3D10DDI_HT_RENDERTARGETVIEW||!handle||!color||(count&&!rects)){
        fail(d,E_INVALIDARG);return;
    }
    /* hView is the value of pDrvPrivate, not the address of an H* wrapper.
     * Microsoft's D3D11On12 Context::ClearView makes the typed handle from
     * this value in exactly the same way. */
    View *v=handle;
    Texture *t=v?v->resource:NULL;
    if(!t||t->owner!=d||!t->allocation||t->mapped||t->offered||!colorFormat(t->format)){
        fail(d,E_INVALIDARG);return;
    }
    UINT pixel=clearPixel(t->format,color);
    if(!count){
        send(d,t,NULL,pixel);
        if(SUCCEEDED(d->failure)){t->background=pixel;t->cleared=1;t->history=0;}
        return;
    }
    for(UINT i=0;i<count;i++){
        LONG left=rects[i].left,top=rects[i].top,right=rects[i].right,bottom=rects[i].bottom;
        if(left<0)left=0;if(top<0)top=0;
        if(right>(LONG)t->width)right=(LONG)t->width;
        if(bottom>(LONG)t->height)bottom=(LONG)t->height;
        if(left>=right||top>=bottom)continue;
        t->cleared=t->history=0;
        submitRect(d,t,NULL,pixel,0,0,(UINT)left,(UINT)top,(UINT)(right-left),(UINT)(bottom-top));
        if(FAILED(d->failure))return;
    }
}

static void APIENTRY discard11_1(D3D10DDI_HDEVICE h,D3D11DDI_HANDLETYPE type,
    VOID *handle,const D3D10_DDI_RECT *rects,UINT count)
{
    /* Discard is a permission to stop preserving contents. Retaining both the
     * backing and its contents is legal and avoids invalidating queued work or
     * shared views. No fake eviction, renaming, or fence completion is reported. */
    (void)h;(void)type;(void)handle;(void)rects;(void)count;
}
static BOOL APIENTRY flush11_1(D3D10DDI_HDEVICE h,UINT flags)
{
    Device *d=h.pDrvPrivate;(void)flags;
    flushImmediate(h);
    return SUCCEEDED(d->failure);
}
static void APIENTRY directFlip11_1(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE a,
    D3D10DDI_HRESOURCE b,UINT flags,BOOL *supported)
{
    if(!supported)return;
    frameStep(((Device*)h.pDrvPrivate),27);
    *supported=FALSE;
#if defined(J250_WP81) && !defined(J250_FORCE_COMPOSITION)
    Texture *src=a.pDrvPrivate,*dst=b.pDrvPrivate;
    if(!flags && src && dst && src->owner==h.pDrvPrivate && dst->owner==h.pDrvPrivate &&
       src->allocation && dst->allocation && (src->bind&D3D10_DDI_BIND_PRESENT) &&
       (dst->bind&D3D10_DDI_BIND_PRESENT) && src->format==dst->format &&
       src->width==540 && src->height==960 && dst->width==540 && dst->height==960 &&
       (src->format==DXGI_FORMAT_B8G8R8A8_UNORM || src->format==DXGI_FORMAT_B8G8R8X8_UNORM)){
        *supported=TRUE;
        j2log("dflip",src->misc,flags,1);
    }
#else
    (void)h;(void)a;(void)b;(void)flags;
#endif
}
static void APIENTRY resourceHazard(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r)
{
    /* A staged write has no scheduler dependency until RenderCb. */
    Device *d=h.pDrvPrivate;Texture *t=r.pDrvPrivate;
    if(!t||t->owner!=d){fail(d,E_INVALIDARG);return;}
    for(UINT i=0;i<d->stagedEntries;i++)
        if(d->list[i].WriteOperation&&d->list[i].hAllocation==t->allocation){
            drainBatch(d,JBR_HAZARD);return;
        }
    if(FAILED(d->failure))fail(d,d->failure);
}
static void APIENTRY viewHazard(D3D10DDI_HDEVICE h,D3D10DDI_HSHADERRESOURCEVIEW r,
    D3D10DDI_HRESOURCE resource)
{
    Device *d=h.pDrvPrivate;View *v=r.pDrvPrivate;
    if(!v||v->resource!=resource.pDrvPrivate){fail(d,E_INVALIDARG);return;}
    resourceHazard(h,resource);
}
static BOOL APIENTRY stagingBusy(D3D10DDI_HDEVICE h,D3D10DDI_HRESOURCE r)
{
    Device *d=h.pDrvPrivate;Texture *t=r.pDrvPrivate;D3D10DDI_MAPPED_SUBRESOURCE map={0};
    if(!t||t->owner!=d||t->usage!=D3D10_DDI_USAGE_STAGING){fail(d,E_INVALIDARG);return TRUE;}
    if(t->isBuffer||t->mapped)return FALSE;
    HRESULT hr=lockTexture(d,t,t->access,D3D10_DDI_MAP_FLAG_DONOTWAIT,&map);
    if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return TRUE;
    if(FAILED(hr)){fail(d,hr);return TRUE;}
    hr=releaseMap(d,t);
    if(FAILED(hr)){fail(d,hr);return TRUE;}
    return FALSE;
}
static void APIENTRY relocate11_0(D3D10DDI_HDEVICE h,D3D11DDI_DEVICEFUNCS *table)
{(void)h;(void)table; /* No retained pointer to the runtime-owned table. */}
static void APIENTRY relocate11_1(D3D10DDI_HDEVICE h,D3D11_1DDI_DEVICEFUNCS *table)
{(void)h;(void)table;}

static SIZE_T APIENTRY shaderSize11_1(D3D10DDI_HDEVICE h,const UINT *code,
    const D3D11_1DDIARG_STAGE_IO_SIGNATURES *sig)
{(void)h;(void)code;(void)sig;return sizeof(Shader);}
static void APIENTRY createVS11_1(D3D10DDI_HDEVICE h,const UINT *code,D3D10DDI_HSHADER shader,
    D3D10DDI_HRTSHADER rt,const D3D11_1DDIARG_STAGE_IO_SIGNATURES *sig)
{(void)rt;(void)sig;createShader(h.pDrvPrivate,shader.pDrvPrivate,code,1);}
static void APIENTRY createPS11_1(D3D10DDI_HDEVICE h,const UINT *code,D3D10DDI_HSHADER shader,
    D3D10DDI_HRTSHADER rt,const D3D11_1DDIARG_STAGE_IO_SIGNATURES *sig)
{(void)rt;(void)sig;createShader(h.pDrvPrivate,shader.pDrvPrivate,code,2);}

static SIZE_T APIENTRY rasterSize11_1(D3D10DDI_HDEVICE h,const D3D11_1_DDI_RASTERIZER_DESC *desc)
{(void)h;(void)desc;return sizeof(Raster);}
static void APIENTRY createRaster11_1(D3D10DDI_HDEVICE h,const D3D11_1_DDI_RASTERIZER_DESC *a,
    D3D10DDI_HRASTERIZERSTATE out,D3D10DDI_HRTRASTERIZERSTATE rt)
{
    Device *d=h.pDrvPrivate;D3D10_DDI_RASTERIZER_DESC b={0};
    /* All supported render targets are single-sample. Forcing one sample
     * therefore needs no change to the rasterizer's coverage calculation. */
    if(!a||a->ForcedSampleCount>1){
        j2log("raster",a?a->ForcedSampleCount:0,0,0);
        fail(d,E_INVALIDARG);return;
    }
    b.FillMode=a->FillMode;b.CullMode=a->CullMode;b.FrontCounterClockwise=a->FrontCounterClockwise;
    b.DepthBias=a->DepthBias;b.DepthBiasClamp=a->DepthBiasClamp;b.SlopeScaledDepthBias=a->SlopeScaledDepthBias;
    b.DepthClipEnable=a->DepthClipEnable;b.ScissorEnable=a->ScissorEnable;
    b.MultisampleEnable=a->MultisampleEnable;b.AntialiasedLineEnable=a->AntialiasedLineEnable;
    createRaster(h,&b,out,rt);
}
static SIZE_T APIENTRY blendSize11_1(D3D10DDI_HDEVICE h,const D3D11_1_DDI_BLEND_DESC *a)
{(void)h;(void)a;return sizeof(Blend);}
static void APIENTRY createBlend11_1(D3D10DDI_HDEVICE h,const D3D11_1_DDI_BLEND_DESC *a,
    D3D10DDI_HBLENDSTATE out,D3D10DDI_HRTBLENDSTATE rt)
{
    Device *d=h.pDrvPrivate;D3D10_1_DDI_BLEND_DESC b={0};
    if(!a){fail(d,E_INVALIDARG);return;}
    b.AlphaToCoverageEnable=a->AlphaToCoverageEnable;b.IndependentBlendEnable=a->IndependentBlendEnable;
    for(UINT i=0;i<8;i++){
        if(a->RenderTarget[i].LogicOpEnable){fail(d,E_INVALIDARG);return;}
        b.RenderTarget[i].BlendEnable=a->RenderTarget[i].BlendEnable;
        b.RenderTarget[i].SrcBlend=a->RenderTarget[i].SrcBlend;
        b.RenderTarget[i].DestBlend=a->RenderTarget[i].DestBlend;
        b.RenderTarget[i].BlendOp=a->RenderTarget[i].BlendOp;
        b.RenderTarget[i].SrcBlendAlpha=a->RenderTarget[i].SrcBlendAlpha;
        b.RenderTarget[i].DestBlendAlpha=a->RenderTarget[i].DestBlendAlpha;
        b.RenderTarget[i].BlendOpAlpha=a->RenderTarget[i].BlendOpAlpha;
        b.RenderTarget[i].RenderTargetWriteMask=a->RenderTarget[i].RenderTargetWriteMask;
    }
    createBlend(h,&b,out,rt);
}

static HRESULT APIENTRY resolveShared(DXGI_DDI_ARG_RESOLVESHAREDRESOURCE *a)
{
    if(a&&a->hDevice)frameStep(((Device*)a->hDevice),28);
    Device *d=a?(Device*)a->hDevice:NULL;
    Texture *t=a?surface(d,a->hResource):NULL;
    if(!t)return E_INVALIDARG;
    /* Publish deferred writes before another device consumes the surface. */
    drainDraws(d);
    return d->failure;
}
static HRESULT APIENTRY bltFrame11_1(DXGI_DDI_ARG_BLT1 *a)
{
    if(!a)return E_INVALIDARG;
    Device *d=(Device*)a->hDevice;
    Texture *src=surface(d,a->hSrcResource),*dst=surface(d,a->hDstResource);
    if(!src||!dst||src->format!=dst->format||a->DstSubresource||a->SrcSubresource||
       dst->usage==D3D10_DDI_USAGE_IMMUTABLE)return E_INVALIDARG;
    if(a->Flags.Value&~8u)return DXGI_ERROR_UNSUPPORTED;
    if(a->SrcLeft>a->SrcRight||a->SrcTop>a->SrcBottom||a->DstLeft>a->DstRight||a->DstTop>a->DstBottom||
       a->SrcRight>src->width||a->SrcBottom>src->height||a->DstRight>dst->width||a->DstBottom>dst->height)
        return E_INVALIDARG;
    if(a->Rotate>1)return rotatedBlt(d,src,dst,a->Rotate,a->SrcLeft,a->SrcTop,
        a->SrcRight-a->SrcLeft,a->SrcBottom-a->SrcTop,a->DstLeft,a->DstTop,
        a->DstRight-a->DstLeft,a->DstBottom-a->DstTop);
    if(a->SrcRight-a->SrcLeft!=a->DstRight-a->DstLeft||
       a->SrcBottom-a->SrcTop!=a->DstBottom-a->DstTop)return DXGI_ERROR_UNSUPPORTED;
    D3D10_DDI_BOX box={(LONG)a->SrcLeft,(LONG)a->SrcTop,0,(LONG)a->SrcRight,(LONG)a->SrcBottom,1};
    if(src->allocation==dst->allocation)
        return overlapCopy11_1(d,dst,src,a->DstLeft,a->DstTop,&box);
    copyRegion11_1((D3D10DDI_HDEVICE){d},(D3D10DDI_HRESOURCE){dst},0,a->DstLeft,a->DstTop,0,
                  (D3D10DDI_HRESOURCE){src},0,&box,0);
    return d->failure;
}
/* VidMm tracks ordinary textures by runtime resource. Presentable surfaces
 * rotate allocations, and private stream uploads have no runtime handle.
 * A CPU shadow with no GPU allocation has nothing to hand to VidMm. */
enum { OFFER_CPU, OFFER_RESOURCE, OFFER_ALLOCATION };
#if defined(J250_TRACE_FRAME) && defined(J250_WP81_TRACE)
static __declspec(noinline) HRESULT dxgiResult(Device *,UINT,HRESULT);
#define OFFER_ERROR(op,hr) dxgiResult(d,op,hr)
#else
#define OFFER_ERROR(op,hr) (hr)
#endif
static UINT offerKind(const Texture *t)
{
    if(!t->allocation)return OFFER_CPU;
    return t->rt&&!(t->bind&D3D10_DDI_BIND_PRESENT)?OFFER_RESOURCE:OFFER_ALLOCATION;
}
typedef union { HANDLE resources[64]; D3DKMT_HANDLE allocations[64]; } OfferBatch;
static UINT offerBatch(const DXGI_DDI_HRESOURCE *list,UINT remaining,UINT kind,OfferBatch *batch)
{
    UINT n=0;
    while(n<remaining&&n<64){
        const Texture *t=(const Texture*)list[n];
        if(offerKind(t)!=kind)break;
        if(kind==OFFER_RESOURCE)batch->resources[n]=t->rt;
        else batch->allocations[n]=t->allocation;
        ++n;
    }
    return n;
}
static HRESULT APIENTRY offerResources(DXGI_DDI_ARG_OFFERRESOURCES *a)
{
    if(!a||!a->hDevice)return E_INVALIDARG;
    Device *d=(Device*)a->hDevice;
    if((a->Resources&&!a->pResources)||a->Priority<D3DDDI_OFFER_PRIORITY_LOW||
       a->Priority>D3DDDI_OFFER_PRIORITY_HIGH)return OFFER_ERROR(11,E_INVALIDARG);
    if(!d->cb->pfnOfferAllocationsCb)return OFFER_ERROR(6,DXGI_ERROR_UNSUPPORTED);
    if(!drainDraws(d)||FAILED(d->failure))return OFFER_ERROR(6,d->failure);
    /* Validate every resource before forwarding any offer. Batch only to keep
     * stack use bounded; all handles go to the actual VidMm callback. */
    for(UINT i=0;i<a->Resources;i++){
        Texture *t=(Texture*)a->pResources[i];
        if(!t||t->owner!=d||t->mapped)return OFFER_ERROR(12,E_INVALIDARG);
        if(t->offered)return OFFER_ERROR(13,E_INVALIDARG);
        if(!t->allocation&&!(t->buffer&&(t->isBuffer||t->isDepth)))return OFFER_ERROR(6,E_INVALIDARG);
    }
    for(UINT start=0;start<a->Resources;){
        OfferBatch batch;
        UINT kind=offerKind((Texture*)a->pResources[start]);
        UINT n=offerBatch(a->pResources+start,a->Resources-start,kind,&batch);
        D3DDDICB_OFFERALLOCATIONS request={0};
        if(kind==OFFER_RESOURCE)request.pResources=batch.resources;
        else request.HandleList=batch.allocations;
        request.NumAllocations=n;request.Priority=a->Priority;
        HRESULT hr=kind==OFFER_CPU?S_OK:d->cb->pfnOfferAllocationsCb(d->rt,&request);
        if(FAILED(hr))return OFFER_ERROR(kind==OFFER_RESOURCE?14:15,hr);
        for(UINT i=0;i<n;i++)((Texture*)a->pResources[start+i])->offered=1;
        start+=n;
    }
    return S_OK;
}
static HRESULT APIENTRY reclaimResources(DXGI_DDI_ARG_RECLAIMRESOURCES *a)
{
    if(!a||!a->hDevice||(a->Resources&&!a->pResources))return E_INVALIDARG;
    Device *d=(Device*)a->hDevice;
    if(!d->cb->pfnReclaimAllocationsCb)return DXGI_ERROR_UNSUPPORTED;
    if(!drainDraws(d))return d->failure;
    if(FAILED(d->failure))return d->failure;
    for(UINT i=0;i<a->Resources;i++){
        Texture *t=(Texture*)a->pResources[i];
        if(!t||t->owner!=d||t->mapped||!t->offered)return E_INVALIDARG;
    }
    for(UINT start=0;start<a->Resources;){
        OfferBatch batch;BOOL discarded[64]={0};
        UINT kind=offerKind((Texture*)a->pResources[start]);
        UINT n=offerBatch(a->pResources+start,a->Resources-start,kind,&batch);
        D3DDDICB_RECLAIMALLOCATIONS request={0};
        if(kind==OFFER_RESOURCE)request.pResources=batch.resources;
        else request.HandleList=batch.allocations;
        request.pDiscarded=discarded;request.NumAllocations=n;
        HRESULT hr=kind==OFFER_CPU?S_OK:d->cb->pfnReclaimAllocationsCb(d->rt,&request);
        if(FAILED(hr))return hr;
        for(UINT i=0;i<n;i++){
            Texture *t=(Texture*)a->pResources[start+i];t->offered=0;t->gpuCurrent=0;
            if(discarded[i])t->history=t->cleared=0;
            if(a->pDiscarded)a->pDiscarded[start+i]=discarded[i];
        }
        start+=n;
    }
    return S_OK;
}
static HRESULT APIENTRY retrieveSubObject(D3D10DDI_HDEVICE h,UINT32 id,SIZE_T size,
    void *params,SIZE_T outSize,void *out)
{
    (void)h;(void)id;(void)size;(void)params;(void)outSize;(void)out;
    frameStep(((Device*)h.pDrvPrivate),29);
    /* No video decode/processor sub-device is implemented. */
    return E_NOINTERFACE;
}
static HRESULT APIENTRY mpoCaps(DXGI_DDI_ARG_GETMULTIPLANEOVERLAYCAPS *a)
{
#ifdef J250_WP81
    if(!a||!a->hDevice)return E_INVALIDARG;
    frameStep(((Device*)a->hDevice),15);
    if(a->VidPnSourceId)return E_INVALIDARG;
    /* MaxPlanes counts the primary. No additional overlay groups. */
    a->MultiplaneOverlayCaps.MaxPlanes=1;
    a->MultiplaneOverlayCaps.NumCapabilityGroups=0;
    return S_OK;
#else
    (void)a;return DXGI_ERROR_UNSUPPORTED;
#endif
}
static HRESULT APIENTRY mpoCheck(DXGI_DDI_ARG_CHECKMULTIPLANEOVERLAYSUPPORT *a)
{
    if(!a||!a->hDevice||a->VidPnSourceId)return E_INVALIDARG;
    frameStep(((Device*)a->hDevice),16);
    a->Supported=FALSE;
    return S_OK;
}
static HRESULT APIENTRY mpoPresent(DXGI_DDI_ARG_PRESENTMULTIPLANEOVERLAY *a)
{
    if(a&&a->hDevice)frameStep(((Device*)a->hDevice),17);
    return DXGI_ERROR_UNSUPPORTED;
}
#if defined(J250_WP81) || defined(J250_TEST_PRESENT1)
static HRESULT APIENTRY present13(DXGI_DDI_ARG_PRESENT1 *a)
{
    if(a&&a->hDevice)presentStep(((Device*)a->hDevice),28);
    if(!a||!a->phSurfacesToPresent||!a->SurfacesToPresent)return E_INVALIDARG;
    /* DXGI 1.3 batches releases with a single present. Only translate the
     * last source, preserving the runtime's opaque context for the batch. */
    if(a->SurfacesToPresent>1&&a->hDstResource)return E_INVALIDARG;
    const DXGI_DDI_ARG_PRESENTSURFACE *last=&a->phSurfacesToPresent[a->SurfacesToPresent-1];
    DXGI_DDI_ARG_PRESENT p={a->hDevice,last->hSurface,
        last->SubResourceIndex,a->hDstResource,a->hDstResource?a->DstSubResourceIndex:0,
        a->pDXGIContext,a->Flags,a->FlipInterval};
    return presentFrame(&p);
}
#endif
#ifdef J250_WP81
static HRESULT APIENTRY duration13(DXGI_DDI_ARG_CHECKPRESENTDURATIONSUPPORT *a)
{(void)a;return DXGI_ERROR_UNSUPPORTED;}
static HRESULT APIENTRY group13(DXGI_DDI_ARG_GETMULTIPLANEOVERLAYGROUPCAPS *a)
{(void)a;return DXGI_ERROR_UNSUPPORTED;}
#endif
#if (defined(J250_TRACE_FRAME) && defined(J250_WP81_TRACE)) || defined(J250_RT_TRIAL)
/* DXGI DDIs return HRESULT directly, bypassing SetErrorCb. Capture failures
 * separately without changing the HRESULT or marking the device removed. */
static __declspec(noinline) HRESULT dxgiResult(Device *d,UINT op,HRESULT hr)
{
    if(d&&FAILED(hr)){
#ifdef J250_RT_TRIAL
        j2log("dxgiError",op,hr,d->failure);
#else
        UINT key=(op<<24)|((UINT)hr&0xffffffu);
        traceBit(d->traceHandle,31);
        for(UINT i=0;i<28;i++)if(key&(1u<<i))traceBit(d->traceHandle,i);
        traceBit(d->traceHandle,29);
        traceBit(d->traceHandle,28);
#endif
    }
    return hr;
}
#define DXGI_WRAP(fn,type,id) static HRESULT APIENTRY traced_##fn(type *a) \
{HRESULT hr=fn(a);return FAILED(hr)&&a?dxgiResult((Device*)a->hDevice,id,hr):hr;}
DXGI_WRAP(presentFrame,DXGI_DDI_ARG_PRESENT,1)
DXGI_WRAP(rotateResources,DXGI_DDI_ARG_ROTATE_RESOURCE_IDENTITIES,2)
DXGI_WRAP(bltFrame,DXGI_DDI_ARG_BLT,3)
DXGI_WRAP(bltFrame11_1,DXGI_DDI_ARG_BLT1,4)
DXGI_WRAP(resolveShared,DXGI_DDI_ARG_RESOLVESHAREDRESOURCE,5)
DXGI_WRAP(reclaimResources,DXGI_DDI_ARG_RECLAIMRESOURCES,7)
DXGI_WRAP(residency,DXGI_DDI_ARG_QUERYRESOURCERESIDENCY,8)
DXGI_WRAP(priority,DXGI_DDI_ARG_SETRESOURCEPRIORITY,9)
#ifdef J250_WP81
DXGI_WRAP(present13,DXGI_DDI_ARG_PRESENT1,10)
#define present13 traced_present13
#endif
#define presentFrame traced_presentFrame
#define rotateResources traced_rotateResources
#define bltFrame traced_bltFrame
#define bltFrame11_1 traced_bltFrame11_1
#define resolveShared traced_resolveShared
#define reclaimResources traced_reclaimResources
#define residency traced_residency
#define priority traced_priority
#endif
static void dxgiFunctions(D3D10DDIARG_CREATEDEVICE *a)
{
#ifdef J250_WP81
    if(IS_DXGI1_3_BASE_FUNCTIONS(a->Interface,a->Version)){
        DXGI1_3_DDI_BASE_FUNCTIONS *g=a->DXGIBaseDDI.pDXGIDDIBaseFunctions4;
        memset(g,0,sizeof(*g));
#include "j250_dxgi_common.inc"
        g->pfnResolveSharedResource=resolveShared;
        g->pfnBlt1=bltFrame11_1;g->pfnOfferResources=offerResources;g->pfnReclaimResources=reclaimResources;
        g->pfnGetMultiplaneOverlayCaps=mpoCaps;g->pfnGetMultiplaneOverlayGroupCaps=group13;
        g->pfnPresentMultiplaneOverlay=mpoPresent;g->pfnPresent1=present13;
        g->pfnCheckPresentDurationSupport=duration13;
        return;
    }
#endif
    if(IS_DXGI1_2_BASE_FUNCTIONS(a->Interface,a->Version)){
        DXGI1_2_DDI_BASE_FUNCTIONS *g=a->DXGIBaseDDI.pDXGIDDIBaseFunctions3;
        /* Do not touch the optional overlay tail when it was not negotiated. */
#include "j250_dxgi_common.inc"
        g->pfnResolveSharedResource=resolveShared;
        g->pfnBlt1=bltFrame11_1;g->pfnOfferResources=offerResources;g->pfnReclaimResources=reclaimResources;
        if(IS_DXGI_MULTIPLANE_OVERLAY_FUNCTIONS(a->Interface,a->Version)){
            g->pfnGetMultiplaneOverlayCaps=mpoCaps;
            g->pfnGetMultiplaneOverlayFilterRange=NULL; /* Reserved by the DXGI ABI. */
            g->pfnCheckMultiplaneOverlaySupport=mpoCheck;g->pfnPresentMultiplaneOverlay=mpoPresent;
        }
    }else if(IS_DXGI1_1_BASE_FUNCTIONS(a->Interface,a->Version)){
        DXGI1_1_DDI_BASE_FUNCTIONS *g=a->DXGIBaseDDI.pDXGIDDIBaseFunctions2;
#include "j250_dxgi_common.inc"
        g->pfnResolveSharedResource=resolveShared;
    }else{
        DXGI_DDI_BASE_FUNCTIONS *g=a->DXGIBaseDDI.pDXGIDDIBaseFunctions;
#include "j250_dxgi_common.inc"
    }
}
#undef present13
#undef DXGI_WRAP
#undef presentFrame
#undef rotateResources
#undef bltFrame
#undef bltFrame11_1
#undef resolveShared
#undef OFFER_ERROR
#undef reclaimResources
#undef residency
#undef priority
