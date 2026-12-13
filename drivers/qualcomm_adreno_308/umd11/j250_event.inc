/* SPDX-License-Identifier: MIT
 * A private VidMm allocation carries a marker behind prior submissions on
 * the immediate context. One allocation per query separates independent polls.
 */
typedef struct EventQuery { Texture marker; UINT issued,ready; } EventQuery;
static SIZE_T APIENTRY eventSize(D3D10DDI_HDEVICE h,const D3D10DDIARG_CREATEQUERY *a)
{
    (void)h;
    return a && a->Query==D3D10DDI_QUERY_EVENT && !a->MiscFlags ? sizeof(EventQuery):0;
}
static void APIENTRY eventCreate(D3D10DDI_HDEVICE h,const D3D10DDIARG_CREATEQUERY *a,
    D3D10DDI_HQUERY q,D3D10DDI_HRTQUERY rt)
{
    EventQuery *e=q.pDrvPrivate; Device *d=h.pDrvPrivate;
    struct j250_render_resource_desc desc={0};
    D3DDDI_ALLOCATIONINFO info={0};D3DDDICB_ALLOCATE alloc={0};
    (void)rt;
    if(!e||!eventSize(h,a)){fail(d,E_INVALIDARG);return;}
    memset(e,0,sizeof(*e));
    if(!d->cb->pfnLockCb||!d->cb->pfnUnlockCb){fail(d,DXGI_ERROR_UNSUPPORTED);return;}
    desc.size=sizeof(desc);desc.version=J250_RENDER_ABI_VERSION;
    desc.kind=J250_RENDER_TEXTURE2D;desc.levels=desc.array_size=1;
    desc.format=J250_RENDER_FORMAT_BGRA8;desc.width=desc.height=1;
    desc.bind_flags=J250_RENDER_BIND_COPY_DESTINATION|J250_RENDER_BIND_COPY_SOURCE|J250_RENDER_BIND_RENDER_TARGET;
    info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=sizeof(desc);
    alloc.pAllocationInfo=&info;alloc.NumAllocations=1;
    HRESULT hr=d->cb->pfnAllocateCb(d->rt,&alloc);
    if(FAILED(hr)||!info.hAllocation){fail(d,FAILED(hr)?hr:E_FAIL);return;}
    e->marker.owner=d;e->marker.allocation=info.hAllocation;
    e->marker.width=e->marker.height=1;e->marker.format=DXGI_FORMAT_B8G8R8A8_UNORM;
}
static void APIENTRY eventBegin(D3D10DDI_HDEVICE h,D3D10DDI_HQUERY q)
{
    (void)q;fail(h.pDrvPrivate,E_INVALIDARG);
}
static void APIENTRY eventEnd(D3D10DDI_HDEVICE h,D3D10DDI_HQUERY q)
{
    EventQuery *e=q.pDrvPrivate;Device *d=h.pDrvPrivate;
    if(!e||e->marker.owner!=d){fail(d,E_INVALIDARG);return;}
    e->issued=e->ready=0;
    send(d,&e->marker,NULL,0xffffffffu);
    if(SUCCEEDED(d->failure))e->issued=1;
}
static void APIENTRY eventData(D3D10DDI_HDEVICE h,D3D10DDI_HQUERY q,void *data,UINT bytes,UINT flags)
{
    EventQuery *e=q.pDrvPrivate;Device *d=h.pDrvPrivate;
    if(!e||e->marker.owner!=d||!e->issued||(bytes&&(!data||bytes!=sizeof(BOOL)))||
       (flags&~D3D10_DDI_GET_DATA_DO_NOT_FLUSH)){fail(d,E_INVALIDARG);return;}
    if(FAILED(d->failure)){fail(d,d->failure);return;}
    if(!e->ready){
        D3D10DDI_MAPPED_SUBRESOURCE map={0};
        HRESULT hr=lockTexture(d,&e->marker,D3D10_DDI_CPU_ACCESS_READ,D3D10_DDI_MAP_FLAG_DONOTWAIT,&map);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING){fail(d,DXGI_DDI_ERR_WASSTILLDRAWING);return;}
        if(FAILED(hr)){fail(d,hr);return;}
        hr=releaseMap(d,&e->marker);
        if(FAILED(hr)){fail(d,hr);return;}
        e->ready=1;
    }
    if(bytes){BOOL done=TRUE;memcpy(data,&done,sizeof(done));}
}
static void APIENTRY eventDestroy(D3D10DDI_HDEVICE h,D3D10DDI_HQUERY q)
{
    Device *d=h.pDrvPrivate;EventQuery *e=q.pDrvPrivate;
    if(!e||e->marker.owner!=d){fail(d,E_INVALIDARG);return;}
    D3DDDICB_DEALLOCATE a={0};a.NumAllocations=1;a.HandleList=&e->marker.allocation;
    HRESULT hr=d->cb->pfnDeallocateCb(d->rt,&a);
    if(FAILED(hr)){fail(d,hr);return;}
    memset(e,0,sizeof(*e));
}
