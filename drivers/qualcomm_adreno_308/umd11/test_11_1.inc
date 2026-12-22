/* SPDX-License-Identifier: MIT
 * Actual WDK 8.1 DDI table calls, executed by the ARM integration harness.
 * This is a callback contract test, not a Windows runtime/GPU conformance test.
 */
static UINT modelOffered,offerCalls,reclaimCalls,failOffer,failReclaim;
static HRESULT APIENTRY mockOffer(HANDLE rt,const D3DDDICB_OFFERALLOCATIONS *a)
{
    if(rt!=(HANDLE)1||!a||!a->pResources||a->HandleList||a->NumAllocations!=1||
       a->pResources[0]!=(HANDLE)10||a->Priority!=D3DDDI_OFFER_PRIORITY_NORMAL||modelOffered)return E_FAIL;
    offerCalls++;
    if(failOffer)return E_OUTOFMEMORY;
    modelOffered=1;return S_OK;
}
static HRESULT APIENTRY mockReclaim(HANDLE rt,const D3DDDICB_RECLAIMALLOCATIONS *a)
{
    if(rt!=(HANDLE)1||!a||!a->pResources||a->HandleList||a->NumAllocations!=1||
       a->pResources[0]!=(HANDLE)10||!a->pDiscarded||!modelOffered)return E_FAIL;
    reclaimCalls++;
    if(failReclaim)return E_OUTOFMEMORY;
    a->pDiscarded[0]=TRUE;modelOffered=0;return S_OK;
}

UINT J250Integration11_1(UINT unused)
{
    static D3D10_2DDI_ADAPTERFUNCS af;
    static D3DDDI_ADAPTERCALLBACKS ac;
    static D3DDDI_DEVICECALLBACKS cb;
    static D3D11DDI_CORELAYER_DEVICECALLBACKS layer;
    static struct { UINT before; D3D11_1DDI_DEVICEFUNCS table; UINT after; } functions;
    static struct { UINT before; DXGI1_2_DDI_BASE_FUNCTIONS table; UINT after; } dxgi;
    static Device storage;
    static union { Texture texture; BYTE bytes[sizeof(Texture)+131072]; } constantStorage;
    static Texture colorTexture,stagingTexture;
    static View colorView;
    D3D10DDI_HDEVICE d={&storage};
    D3D10DDIARG_OPENADAPTER open={0};
    D3D10DDIARG_CREATEDEVICE create={0};
    D3D11_1DDI_DEVICEFUNCS *f=&functions.table;
    D3D10DDI_HRESOURCE constant={&constantStorage.texture},color={&colorTexture},staging={&stagingTexture};
    D3D10DDI_HRENDERTARGETVIEW view={&colorView};
    D3D11DDIARG_CREATERESOURCE resource={0};
    D3D10DDI_MIPINFO dimension={131072,1,1,131072,1,1};
    D3D10DDIARG_CREATERENDERTARGETVIEW viewDesc={0};
    D3D10DDIARG_CALCPRIVATEDEVICESIZE sizeArgs={0};
    UINT first=16,count=16;
    (void)unused;
    T(!ITKmdInitialize());
    T(!ITKmdCreateDevice());
    ac.pfnQueryAdapterInfoCb=query;open.pAdapterCallbacks=&ac;open.pAdapterFuncs_2=&af;
    T(!OpenAdapter10_2(&open));
    cb.pfnCreateContextCb=context;cb.pfnDestroyContextCb=drop;
    cb.pfnAllocateCb=allocate;cb.pfnDeallocateCb=release;cb.pfnRenderCb=render;
    cb.pfnLockCb=mockLock;cb.pfnUnlockCb=mockUnlock;
    cb.pfnOfferAllocationsCb=mockOffer;cb.pfnReclaimAllocationsCb=mockReclaim;
    layer.pfnSetErrorCb=setError;
    create.hDrvDevice=d;create.hRTDevice.handle=(HANDLE)1;
    create.pKTCallbacks=&cb;create.p11UMCallbacks=&layer;create.p11_1DeviceFuncs=f;
    create.DXGIBaseDDI.pDXGIDDIBaseFunctions3=&dxgi.table;
    dxgi.before=dxgi.after=0xb77bb77b;
    PFND3D10DDI_RETRIEVESUBOBJECT retrieve=NULL;create.ppfnRetrieveSubObject=&retrieve;
    create.Interface=D3D11_1_DDI_INTERFACE_VERSION;
    create.Version=D3D11_1_DDI_BUILD_VERSION<<16;
    sizeArgs.Interface=create.Interface;sizeArgs.Version=create.Version;
    T(af.pfnCalcPrivateDeviceSize(open.hAdapter,&sizeArgs)==sizeof(Device));
    sizeArgs.Interface=D3D11_0_DDI_INTERFACE_VERSION;sizeArgs.Version=0;
    T(!af.pfnCalcPrivateDeviceSize(open.hAdapter,&sizeArgs));
    functions.before=functions.after=0xa55aa55a;
    T(!af.pfnCreateDevice(open.hAdapter,&create));
    T(functions.before==0xa55aa55a&&functions.after==0xa55aa55a);
    T(storage.ddiInterface==D3D11_1_DDI_INTERFACE_VERSION);
    T(dxgi.before==0xb77bb77b&&dxgi.after==0xb77bb77b);
    T(dxgi.table.pfnBlt1&&dxgi.table.pfnResolveSharedResource&&dxgi.table.pfnOfferResources&&dxgi.table.pfnReclaimResources);
    /* This DXGI 1.2 ABI slot is reserved, even when overlay DDIs are negotiated. */
    T(IS_DXGI_MULTIPLANE_OVERLAY_FUNCTIONS(create.Interface,create.Version));
    T(dxgi.table.pfnGetMultiplaneOverlayFilterRange==NULL);
    T(retrieve&&retrieve(d,D3D11_1DDI_VIDEO_FUNCTIONS,0,NULL,0,NULL)==E_NOINTERFACE);
    T(f->pfnClearView&&f->pfnDiscard&&f->pfnVsSetConstantBuffers&&f->pfnResourceIsStagingBusy);
    {
        Raster state={0};
        D3D10DDI_HRASTERIZERSTATE raster={&state};
        D3D11_1_DDI_RASTERIZER_DESC desc={0};
        desc.FillMode=D3D10_DDI_FILL_SOLID;desc.CullMode=D3D10_DDI_CULL_NONE;
        desc.ForcedSampleCount=1;
        f->pfnCreateRasterizerState(d,&desc,raster,(D3D10DDI_HRTRASTERIZERSTATE){0});
        T(!error&&state.owner==&storage);
        f->pfnDestroyRasterizerState(d,raster);
        T(!error&&!state.owner);
    }

    /* A capability query must not overwrite the caller's size or guard words. */
    {
        struct { UINT before; D3D11_1DDI_D3D11_OPTIONS_DATA data; UINT after; } options;
        D3D10_2DDIARG_GETCAPS args={0};
        memset(&options,0xcc,sizeof(options));
        args.Type=D3D11_1DDICAPS_D3D11_OPTIONS;args.pData=&options.data;args.DataSize=sizeof(options.data);
        T(!af.pfnGetCaps(open.hAdapter,&args));
        T(options.before==0xcccccccc&&options.after==0xcccccccc);
        for(UINT i=0;i<sizeof(options.data);i++)T(!((BYTE*)&options.data)[i]);
        args.DataSize--;
        T(af.pfnGetCaps(open.hAdapter,&args)==E_INVALIDARG);
    }

    /* 128 KiB allocation, with a shader-visible 256-byte window at offset256. */
    resource.ResourceDimension=D3D10DDIRESOURCE_BUFFER;resource.BindFlags=D3D10_DDI_BIND_CONSTANT_BUFFER;
    resource.pMipInfoList=&dimension;resource.ArraySize=resource.MipLevels=1;
    T(f->pfnCalcPrivateResourceSize(d,&resource)==sizeof(Texture)+131072);
    f->pfnCreateResource(d,&resource,constant,(D3D10DDI_HRTRESOURCE){(HANDLE)20});
    T(!error&&constantStorage.texture.byteCount==131072);
    FLOAT row[4]={0.25f,0.5f,0.75f,1.f};
    D3D10_DDI_BOX box={256,0,0,272,1,1};
    f->pfnDefaultConstantBufferUpdateSubresourceUP(d,constant,0,&box,row,0,0,D3D11_1DDI_COPY_NO_OVERWRITE);
    T(!error&&!memcmp(constantStorage.texture.buffer+256,row,sizeof(row)));
    f->pfnVsSetConstantBuffers(d,0,1,&constant,&first,&count);
    f->pfnPsSetConstantBuffers(d,0,1,&constant,&first,&count);
    J250Constants views[2][J250_VM_CB];
    T(!error&&constantsForDraw(&storage,views));
    T(views[0][0].data==constantStorage.texture.buffer+256&&views[0][0].bytes==256);
    T(views[1][0].data==views[0][0].data&&views[1][0].bytes==256);
    {
        /* Exercise the resulting range with a genuine parsed CB-reading shader. */
        UINT code[]={0x50,16,0x04000059,0x208e46,0,17,0x03000065,0x1020f2,0,
                     0x06000036,0x1020f2,0,0x208e46,0,0,0x0100003e};
        static J250Program program;
        FLOAT in[2][4]={{0}},out[2][4];
        T(j250_program(&program,code,16,2));
        j250_execute(&program,in,views[1],out);T(!memcmp(row,out[0],sizeof(row)));
        code[14]=16;T(j250_program(&program,code,16,2));
        j250_execute(&program,in,views[1],out);
        T(out[0][0]==0&&out[0][1]==0&&out[0][2]==0&&out[0][3]==0);
    }
    /* Binding beyond allocation and an empty window both read zero. */
    first=0xfffffff0u;
    f->pfnPsSetConstantBuffers(d,0,1,&constant,&first,&count);
    T(!error&&constantsForDraw(&storage,views)&&!views[1][0].data&&!views[1][0].bytes);
    first=0;count=0;f->pfnPsSetConstantBuffers(d,0,1,&constant,&first,&count);
    T(!error&&constantsForDraw(&storage,views)&&!views[1][0].bytes);
    first=4096;count=4096;f->pfnPsSetConstantBuffers(d,0,1,&constant,&first,&count);
    T(!error&&constantsForDraw(&storage,views)&&views[1][0].data==constantStorage.texture.buffer+65536&&views[1][0].bytes==65536);
    /* Reject a bad second range before changing the first slot. */
    D3D10DDI_HRESOURCE pair[2]={constant,constant};UINT starts[2]={16,1},counts[2]={16,16};
    f->pfnPsSetConstantBuffers(d,0,2,pair,starts,counts);
    T(error==E_INVALIDARG&&storage.constantFirst[1][0]==4096&&!storage.constant[1][1]);error=0;
    count=4112;f->pfnPsSetConstantBuffers(d,0,1,&constant,&first,&count);
    T(error==E_INVALIDARG&&storage.constantCount[1][0]==4096);error=0;
    f->pfnPsSetConstantBuffers(d,0,1,&constant,&first,NULL);
    T(error==E_INVALIDARG&&storage.constantFirst[1][0]==4096);error=0;
    f->pfnPsSetConstantBuffers(d,0,1,&constant,NULL,NULL);
    T(!error&&constantsForDraw(&storage,views)&&views[1][0].data==constantStorage.texture.buffer&&views[1][0].bytes==65536);
    /* Overlapping constant-buffer copy preserves the original source. */
    FLOAT original[16];for(UINT i=0;i<16;i++)original[i]=(FLOAT)i;
    memcpy(constantStorage.texture.buffer,original,sizeof(original));
    box=(D3D10_DDI_BOX){0,0,0,48,1,1};
    f->pfnResourceCopyRegion(d,constant,0,16,0,0,constant,0,&box,0);
    T(!error&&!memcmp(constantStorage.texture.buffer+16,original,48));
    box=(D3D10_DDI_BOX){1,0,0,17,1,1};
    f->pfnDefaultConstantBufferUpdateSubresourceUP(d,constant,0,&box,row,0,0,0);
    T(error==E_INVALIDARG);error=0;
    f->pfnDestroyResource(d,constant);T(!error&&!storage.constant[0][0]&&!storage.constant[1][0]);

    /* Dynamic CB no-overwrite is routed through the 11.1 signature/table. */
    dimension.TexelWidth=dimension.PhysicalWidth=64;resource.Usage=D3D10_DDI_USAGE_DYNAMIC;
    resource.MapFlags=D3D10_DDI_CPU_ACCESS_WRITE;
    f->pfnCreateResource(d,&resource,constant,(D3D10DDI_HRTRESOURCE){(HANDLE)20});T(!error);
    D3D10DDI_MAPPED_SUBRESOURCE map={0};
    f->pfnDynamicConstantBufferMapNoOverwrite(d,constant,0,D3D10_DDI_MAP_WRITE_NOOVERWRITE,0,&map);
    T(!error&&map.pData==constantStorage.texture.buffer);
    memcpy(map.pData,row,sizeof(row));f->pfnDynamicConstantBufferUnmap(d,constant,0);
    T(!error&&!constantStorage.texture.mapped&&!memcmp(constantStorage.texture.buffer,row,sizeof(row)));
    {
        DXGI_DDI_HRESOURCE cpu=(UINT_PTR)&constantStorage.texture;
        DXGI_DDI_ARG_OFFERRESOURCES o={(UINT_PTR)&storage,&cpu,1,D3DDDI_OFFER_PRIORITY_NORMAL};
        BOOL lost=TRUE;
        DXGI_DDI_ARG_RECLAIMRESOURCES r={(UINT_PTR)&storage,&cpu,&lost,1};
        T(!dxgi.table.pfnOfferResources(&o)&&constantStorage.texture.offered&&!offerCalls);
        T(!dxgi.table.pfnReclaimResources(&r)&&!lost&&!constantStorage.texture.offered&&!reclaimCalls);
        T(!memcmp(constantStorage.texture.buffer,row,sizeof(row)));
    }
    f->pfnDestroyResource(d,constant);T(!error);

    /* Initial upload, overlap in both directions, and row-padding preservation. */
    static UINT initial[256],oracle[256];
    for(UINT i=0;i<256;i++)initial[i]=oracle[i]=0xff000000u+i;
    memset(pixels,0,sizeof(pixels));
    D3D10_DDIARG_SUBRESOURCE_UP initialData={initial,64,1024};
    dimension=(D3D10DDI_MIPINFO){16,16,1,16,16,1};
    memset(&resource,0,sizeof(resource));resource.ResourceDimension=D3D10DDIRESOURCE_TEXTURE2D;
    resource.Format=DXGI_FORMAT_B8G8R8A8_UNORM;resource.BindFlags=D3D10_DDI_BIND_RENDER_TARGET;
    resource.MipLevels=resource.ArraySize=resource.SampleDesc.Count=1;resource.pMipInfoList=&dimension;
    resource.pInitialDataUP=&initialData;
    f->pfnCreateResource(d,&resource,color,(D3D10DDI_HRTRESOURCE){(HANDLE)10});T(!error&&!mapped);
    viewDesc.hDrvResource=color;viewDesc.Format=resource.Format;
    viewDesc.ResourceDimension=resource.ResourceDimension;viewDesc.Tex2D.ArraySize=1;
    f->pfnCreateRenderTargetView(d,&viewDesc,view,(D3D10DDI_HRTRENDERTARGETVIEW){0});T(!error);
    box=(D3D10_DDI_BOX){0,0,0,14,14,1};
    f->pfnResourceCopyRegion(d,color,0,2,2,0,color,0,&box,0);
    for(UINT y=0;y<14;y++)for(UINT x=0;x<14;x++)oracle[(y+2)*16+x+2]=initial[y*16+x];
    T(!error&&!mapped);
    for(UINT i=0;i<1024;i++)T(pixels[0][i]==(i/TEST_ROW_WORDS<16&&i%TEST_ROW_WORDS<16?oracle[(i/TEST_ROW_WORDS)*16+i%TEST_ROW_WORDS]:0));
    memcpy(initial,oracle,sizeof(oracle));box=(D3D10_DDI_BOX){2,2,0,16,16,1};
    f->pfnResourceCopyRegion(d,color,0,0,0,0,color,0,&box,D3D11_1DDI_COPY_NO_OVERWRITE);
    for(UINT y=0;y<14;y++)for(UINT x=0;x<14;x++)oracle[y*16+x]=initial[(y+2)*16+x+2];
    T(!error&&!mapped);
    for(UINT y=0;y<16;y++)for(UINT x=0;x<16;x++)T(pixels[0][TEST_PIXEL(x,y)]==oracle[y*16+x]);
    UINT saved=calls;
    box=(D3D10_DDI_BOX){0,0,0,0,16,1};
    f->pfnResourceCopyRegion(d,color,0,0,0,0,color,0,&box,0);
    T(!error&&calls==saved);
    f->pfnResourceReadAfterWriteHazard(d,color);T(!error);
    BOOL direct=TRUE;f->pfnCheckDirectFlipSupport(d,color,color,0,&direct);T(!direct&&!error);
    f->pfnDiscard(d,D3D10DDI_HT_RESOURCE,color.pDrvPrivate,NULL,0);T(!error);
    /* The generic hView DDI argument is the private pointer value. */
    FLOAT clearColor[4]={1.f,0.25f,0.5f,1.f};
    RECT rects[3]={{-5,-5,4,3},{14,13,20,18},{5,4,5,7}};
    saved=calls;
    f->pfnClearView(d,D3D10DDI_HT_RENDERTARGETVIEW,view.pDrvPrivate,clearColor,rects,3);
    T(!error&&calls==saved+2);
    for(UINT y=0;y<16;y++)for(UINT x=0;x<16;x++){
        UINT clearPixel=(x<4&&y<3)||(x>=14&&y>=13);
        T(pixels[0][TEST_PIXEL(x,y)]==(clearPixel?0xffff4080u:oracle[y*16+x]));
    }
    for(UINT y=0;y<16;y++)for(UINT x=16;x<TEST_ROW_WORDS;x++)T(!pixels[0][TEST_PIXEL(x,y)]);
    f->pfnClearView(d,D3D10DDI_HT_RENDERTARGETVIEW,view.pDrvPrivate,clearColor,NULL,0);
    T(!error&&calls==saved+3&&colorTexture.cleared);
    for(UINT y=0;y<16;y++)for(UINT x=0;x<16;x++)T(pixels[0][TEST_PIXEL(x,y)]==0xffff4080u);

    DXGI_DDI_ARG_RESOLVESHAREDRESOURCE shared={(UINT_PTR)&storage,(UINT_PTR)&colorTexture};
    T(!dxgi.table.pfnResolveSharedResource(&shared));
    DXGI_DDI_ARG_BLT1 blt={0};
    blt.hDevice=(UINT_PTR)&storage;blt.hSrcResource=blt.hDstResource=(UINT_PTR)&colorTexture;
    blt.SrcLeft=blt.SrcTop=1;blt.SrcRight=blt.SrcBottom=16;blt.DstRight=blt.DstBottom=15;
    /* Nonuniform pixels make a falsely successful or partially applied blit visible. */
    for(UINT i=0;i<256;i++)initial[i]=0xa5a50000u+i;
    f->pfnResourceUpdateSubresourceUP(d,color,0,NULL,initial,64,1024,0);
    T(!error&&!mapped);
    static UINT beforeFailedBlt[1024];
    memcpy(beforeFailedBlt,pixels[0],sizeof(beforeFailedBlt));
    UINT beforeLock=lockCalls;
    failedLockAllocation=10;
    T(dxgi.table.pfnBlt1(&blt)==E_OUTOFMEMORY);
    T(lockCalls==beforeLock+1&&!mapped&&!colorTexture.mapped&&!error&&SUCCEEDED(storage.failure));
    T(!memcmp(beforeFailedBlt,pixels[0],sizeof(beforeFailedBlt)));
    failedLockAllocation=0;
    T(!dxgi.table.pfnBlt1(&blt)&&!mapped&&!error&&SUCCEEDED(storage.failure));
    T(lockCalls==beforeLock+2);
    for(UINT y=0;y<16;y++)for(UINT x=0;x<TEST_ROW_WORDS;x++){
        UINT expected=x<15&&y<15?initial[(y+1)*16+x+1]:beforeFailedBlt[TEST_PIXEL(x,y)];
        T(pixels[0][TEST_PIXEL(x,y)]==expected);
    }
    blt.DstRight=16;T(dxgi.table.pfnBlt1(&blt)==DXGI_ERROR_UNSUPPORTED);
    {
        static Texture rotated;
        rotated=colorTexture;rotated.allocation=11;
        DXGI_DDI_ARG_BLT1 turn=blt;
        turn.hDstResource=(UINT_PTR)&rotated;
        turn.SrcRight=4;turn.SrcBottom=3;
        turn.DstLeft=2;turn.DstTop=3;turn.DstRight=4;turn.DstBottom=6;
        turn.Rotate=DXGI_DDI_MODE_ROTATION_ROTATE90;
        failedLockAllocation=11;
        T(dxgi.table.pfnBlt1(&turn)==E_OUTOFMEMORY&&!mapped);
        failedLockAllocation=0;
        for(UINT r=2;r<=4;r+=2){
            turn.Rotate=r;
            memset(pixels[1],0,sizeof(pixels[1]));
            T(!dxgi.table.pfnBlt1(&turn)&&!mapped);
            T(pixels[1][TEST_PIXEL(2,3)]==pixels[0][r==2?TEST_PIXEL(1,2):TEST_PIXEL(3,1)]);
            T(pixels[1][TEST_PIXEL(3,5)]==pixels[0][r==2?TEST_PIXEL(3,1):TEST_PIXEL(1,2)]);
            T(!pixels[1][TEST_PIXEL(4,3)]);
        }
    }

    /* Exercise the mapped path with padded rows and a snapshot oracle. */
    static Texture mask;
    mask.owner=&storage;mask.allocation=10;mask.width=mask.height=16;
    blt.hSrcResource=blt.hDstResource=(UINT_PTR)&mask;
    blt.SrcRight=13;blt.SrcBottom=12;blt.DstLeft=3;blt.DstTop=4;blt.DstRight=15;blt.DstBottom=15;
    for(UINT bytes=1;bytes<=2;bytes++){
        mask.format=bytes==1?DXGI_FORMAT_A8_UNORM:DXGI_FORMAT_B5G6R5_UNORM;
        BYTE *data=(BYTE*)pixels[0],*expected=(BYTE*)beforeFailedBlt;
        for(UINT i=0;i<sizeof(pixels[0]);i++)data[i]=expected[i]=(BYTE)(i+17*(i/J250_RENDER_ROW_ALIGNMENT));
        for(UINT y=0;y<11;y++)
            memcpy(expected+(y+4)*J250_RENDER_ROW_ALIGNMENT+3*bytes,
                   data+(y+1)*J250_RENDER_ROW_ALIGNMENT+bytes,12*bytes);
        T(!dxgi.table.pfnBlt1(&blt)&&!mapped&&!error);
        T(!memcmp(data,expected,sizeof(pixels[0])));
    }
    mask.format=DXGI_FORMAT_BC1_UNORM;beforeLock=lockCalls;
    T(dxgi.table.pfnBlt1(&blt)==DXGI_ERROR_UNSUPPORTED&&lockCalls==beforeLock);
    /* Inspect the transfer words: the KMD test renderer models only 32-bit clears. */
    mask.format=DXGI_FORMAT_A8_UNORM;
    View maskView={0};maskView.resource=&mask;
    FLOAT alpha[4]={1.f,0.f,0.5f,0.25f};
    UINT batch=published&1;
    cb.pfnRenderCb=captureDraws;
    T(buffers(&storage,wire[batch],sizeof(wire[0]),refs[batch],6));
    f->pfnClearView(d,D3D10DDI_HT_RENDERTARGETVIEW,&maskView,alpha,rects,1);
    T(!error&&wire[batch][8]==J250_RENDER_CLEAR_TEXTURE2D&&wire[batch][8+8]==64&&!mask.cleared);
    f->pfnClearView(d,D3D10DDI_HT_RENDERTARGETVIEW,&maskView,alpha,NULL,0);
    T(!error&&wire[batch^1][8+8]==64&&mask.cleared&&mask.background==64);
    cb.pfnRenderCb=render;
    T(buffers(&storage,commands[slot],sizeof(commands[slot]),lists[slot],2));

    DXGI_DDI_HRESOURCE offered=(UINT_PTR)&colorTexture;
    DXGI_DDI_ARG_OFFERRESOURCES offer={(UINT_PTR)&storage,&offered,1,D3DDDI_OFFER_PRIORITY_NORMAL};
    BOOL discarded=FALSE;
    DXGI_DDI_ARG_RECLAIMRESOURCES reclaim={(UINT_PTR)&storage,&offered,&discarded,1};
    failOffer=1;T(dxgi.table.pfnOfferResources(&offer)==E_OUTOFMEMORY&&!colorTexture.offered&&!modelOffered&&offerCalls==1);failOffer=0;
    T(!dxgi.table.pfnOfferResources(&offer)&&colorTexture.offered&&modelOffered&&offerCalls==2);
    T(dxgi.table.pfnResolveSharedResource(&shared)==E_INVALIDARG);
    saved=calls;
    f->pfnClearView(d,D3D10DDI_HT_RENDERTARGETVIEW,view.pDrvPrivate,clearColor,NULL,0);
    T(error==E_INVALIDARG&&calls==saved);error=0;
    T(dxgi.table.pfnOfferResources(&offer)==E_INVALIDARG&&offerCalls==2);
    failReclaim=1;T(dxgi.table.pfnReclaimResources(&reclaim)==E_OUTOFMEMORY&&colorTexture.offered&&!discarded);failReclaim=0;
    colorTexture.cleared=colorTexture.history=1;
    T(!dxgi.table.pfnReclaimResources(&reclaim)&&discarded&&!colorTexture.offered&&!modelOffered&&reclaimCalls==2);
    T(!colorTexture.cleared&&!colorTexture.history);
    T(!dxgi.table.pfnResolveSharedResource(&shared));
    T(f->pfnFlush(d,0)&&!error);
    f->pfnDestroyRenderTargetView(d,view);f->pfnDestroyResource(d,color);T(!error);

    resource.BindFlags=0;resource.Usage=D3D10_DDI_USAGE_STAGING;
    resource.MapFlags=D3D10_DDI_CPU_ACCESS_READ|D3D10_DDI_CPU_ACCESS_WRITE;resource.pInitialDataUP=NULL;
    f->pfnCreateResource(d,&resource,staging,(D3D10DDI_HRTRESOURCE){(HANDLE)11});T(!error);
    busyAllocation=11;
    T(f->pfnResourceIsStagingBusy(d,staging)&&!error&&!mapped);
    busyAllocation=0;
    T(!f->pfnResourceIsStagingBusy(d,staging)&&!error&&!mapped);
    f->pfnDestroyResource(d,staging);T(!error);
    {
        static EventQuery ev;D3D10DDI_HQUERY q={&ev};BOOL done=FALSE;
        D3D10DDIARG_CREATEQUERY arg={D3D10DDI_QUERY_EVENT,0};
        T(f->pfnCalcPrivateQuerySize(d,&arg)==sizeof(ev));
        f->pfnCreateQuery(d,&arg,q,(D3D10DDI_HRTQUERY){0});T(!error);
        f->pfnQueryEnd(d,q);T(!error);
        busyAllocation=12;
        f->pfnQueryGetData(d,q,&done,sizeof(done),D3D10_DDI_GET_DATA_DO_NOT_FLUSH);
        T(error==DXGI_DDI_ERR_WASSTILLDRAWING&&!done&&!mapped);error=0;
        busyAllocation=0;
        f->pfnQueryGetData(d,q,NULL,0,0);T(!error&&!mapped);
        f->pfnQueryGetData(d,q,&done,sizeof(done),0);T(!error&&done);
        f->pfnQueryEnd(d,q);T(!error);
        busyAllocation=12;f->pfnQueryGetData(d,q,NULL,0,0);
        T(error==DXGI_DDI_ERR_WASSTILLDRAWING);error=0;busyAllocation=0;
        f->pfnDestroyQuery(d,q);T(!error&&!mapped);
    }
    f->pfnDestroyDevice(d);T(!error);
    T(!ITKmdDestroyDevice());T(!af.pfnCloseAdapter(open.hAdapter));T(!ITKmdShutdown());
    return 0;
}
