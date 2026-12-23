/* SPDX-License-Identifier: MIT
 * Executes the real compiled KMD bridge. Only kernel services and hardware
 * synchronization are modeled by the ARM harness / explicit VM callbacks.
 */
#include "j250_kmd_objects.h"

static ULONG Checks;
static BOOLEAN CopyFail;
/* Model only: the real protected ARM copy is supplied by the platform module
 * and has its own unwind/handler tests. This fixture injects capture failures. */
NTSTATUS J250SafeCopyCommand(PVOID destination,CONST VOID *source,SIZE_T bytes)
{
    if(CopyFail||!source||!destination||KeGetCurrentIrql()!=PASSIVE_LEVEL)
        return STATUS_ACCESS_VIOLATION;
    RtlCopyMemory(destination,source,bytes);return STATUS_SUCCESS;
}
#define T(x) do { ++Checks; if (!(x)) return __LINE__; } while (0)
static HANDLE Objects[4];
static VOID *APIENTRY GetHandleData(CONST DXGKARGCB_GETHANDLEDATA *q)
{
    if(!q||q->Type!=DXGK_HANDLE_ALLOCATION||q->Flags.Value||q->hObject<100u||q->hObject>=104u)return NULL;
    return Objects[q->hObject-100u];
}
static VOID make_interface(DXGKRNL_INTERFACE *x)
{
    RtlZeroMemory(x,sizeof(*x));x->Version=DXGKDDI_INTERFACE_VERSION;
    x->Size=sizeof(*x);x->DxgkCbGetHandleData=GetHandleData;
}
static VOID buffer_desc(struct j250_render_resource_desc *d,ULONG bytes)
{
    RtlZeroMemory(d,sizeof(*d));d->size=sizeof(*d);d->version=J250_RENDER_ABI_VERSION;
    d->kind=J250_RENDER_BUFFER;d->byte_length=bytes;d->bind_flags=3u;
}
ULONG J250KmdTestAssertions(VOID){return Checks;}

ULONG J250KmdTestObjects(VOID)
{
    DXGKRNL_INTERFACE x;
    J250_RENDER_KMD_ADAPTER *a;
    DXGKARG_CREATEDEVICE dev1,dev2;
    DXGKARG_CREATECONTEXT ctx1,ctx2;
    DXGKARG_CREATEALLOCATION create;
    DXGK_ALLOCATIONINFO info;
    struct j250_render_resource_desc desc;
    DXGKARG_OPENALLOCATION open;
    DXGK_OPENALLOCATIONINFO oi;
    DXGKARG_CLOSEALLOCATION close;
    DXGKARG_DESTROYALLOCATION destroy;
    DXGKARG_DESCRIBEALLOCATION describe;
    HANDLE first,second,allocation,duplicate[2];
    uint32_t token;
    make_interface(&x);T(NT_SUCCESS(J250RenderKmdCreateAdapter(&x,NULL,&a)));
    RtlZeroMemory(&dev1,sizeof(dev1));dev1.hDevice=(HANDLE)0x111u;
    RtlZeroMemory(&dev2,sizeof(dev2));dev2.hDevice=(HANDLE)0x222u;
    T(NT_SUCCESS(J250RenderCreateDevice(a,&dev1)));T(NT_SUCCESS(J250RenderCreateDevice(a,&dev2)));
    RtlZeroMemory(&ctx1,sizeof(ctx1));ctx1.EngineAffinity=1u;ctx1.hContext=(HANDLE)0x333u;
    RtlZeroMemory(&ctx2,sizeof(ctx2));ctx2.EngineAffinity=1u;ctx2.hContext=(HANDLE)0x444u;
    T(NT_SUCCESS(J250RenderCreateContext(dev1.hDevice,&ctx1)));
    T(NT_SUCCESS(J250RenderCreateContext(dev2.hDevice,&ctx2)));
    T(ctx1.ContextInfo.DmaBufferSegmentSet==0u&&ctx1.ContextInfo.DmaBufferSize>=4096u);
    T(J250RenderDestroyDevice(dev1.hDevice)==STATUS_DEVICE_BUSY);
    /* Calendar opens a shared 32x32 alpha mask on a second device. */
    RtlZeroMemory(&desc,sizeof(desc));
    desc.size=sizeof(desc);desc.version=J250_RENDER_ABI_VERSION;
    desc.kind=J250_RENDER_TEXTURE2D;desc.format=J250_RENDER_FORMAT_A8;
    desc.width=desc.height=32;desc.levels=desc.array_size=1;
    desc.bind_flags=J250_RENDER_BIND_SHADER_RESOURCE|J250_RENDER_BIND_COPY_SOURCE|J250_RENDER_BIND_COPY_DESTINATION;
    RtlZeroMemory(&info,sizeof(info));info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=sizeof(desc);
    RtlZeroMemory(&create,sizeof(create));create.NumAllocations=1;create.pAllocationInfo=&info;
    T(NT_SUCCESS(J250RenderCreateAllocation(a,&create)));Objects[0]=allocation=info.hAllocation;
    T(info.Size==4096&&info.pAllocationUsageHint->v1.Pitch==128);
    RtlZeroMemory(&describe,sizeof(describe));describe.hAllocation=allocation;
    T(NT_SUCCESS(J250RenderDescribeAllocation(a,&describe)));
    T(describe.Format==D3DDDIFMT_A8&&describe.Width==32&&describe.Height==32);
    RtlZeroMemory(&oi,sizeof(oi));oi.hAllocation=100;
    RtlZeroMemory(&open,sizeof(open));open.NumAllocations=1;open.pOpenAllocation=&oi;
    T(NT_SUCCESS(J250RenderOpenAllocation(dev1.hDevice,&open)));first=oi.hDeviceSpecificAllocation;
    open.Flags.ReadOnly=1;
    T(NT_SUCCESS(J250RenderOpenAllocation(dev2.hDevice,&open)));second=oi.hDeviceSpecificAllocation;
    RtlZeroMemory(&close,sizeof(close));close.NumAllocations=1;close.pOpenHandleList=&second;
    T(NT_SUCCESS(J250RenderCloseAllocation(dev2.hDevice,&close)));
    close.pOpenHandleList=&first;T(NT_SUCCESS(J250RenderCloseAllocation(dev1.hDevice,&close)));
    RtlZeroMemory(&destroy,sizeof(destroy));destroy.NumAllocations=1;destroy.pAllocationList=&allocation;
    T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
    buffer_desc(&desc,8192u);RtlZeroMemory(&info,sizeof(info));
    info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=sizeof(desc);info.Flags.Value=0x80000000u;
    RtlZeroMemory(&create,sizeof(create));create.NumAllocations=1u;create.pAllocationInfo=&info;
    T(NT_SUCCESS(J250RenderCreateAllocation(a,&create)));allocation=info.hAllocation;Objects[0]=allocation;
    T(info.Size==8192u&&info.Alignment==4096u&&info.SupportedReadSegmentSet==1u);
    T(info.Flags.CpuVisible&&info.Flags.SynchronousPaging&&(info.Flags.Value&0x80000000u));
    RtlZeroMemory(&describe,sizeof(describe));describe.hAllocation=allocation;
    T(NT_SUCCESS(J250RenderDescribeAllocation(a,&describe)));
    T(describe.Width==8192u&&describe.Height==1u&&describe.Format==D3DDDIFMT_UNKNOWN);
    RtlZeroMemory(&oi,sizeof(oi));oi.hAllocation=100u;
    RtlZeroMemory(&open,sizeof(open));open.NumAllocations=1u;open.pOpenAllocation=&oi;
    T(NT_SUCCESS(J250RenderOpenAllocation(dev1.hDevice,&open)));first=oi.hDeviceSpecificAllocation;
    open.Flags.ReadOnly=1u;
    T(NT_SUCCESS(J250RenderOpenAllocation(dev2.hDevice,&open)));second=oi.hDeviceSpecificAllocation;
    T(first!=second&&first!=allocation&&second!=allocation);
    T(J250RenderKmdPinAllocation(ctx1.hContext,second,FALSE,&token)==STATUS_INVALID_PARAMETER);
    T(J250RenderKmdPinAllocation(ctx2.hContext,second,TRUE,&token)==STATUS_ACCESS_DENIED);
    T(NT_SUCCESS(J250RenderKmdPinAllocation(ctx2.hContext,second,FALSE,&token)));
    T(NT_SUCCESS(J250RenderKmdReleaseAllocation(a,token)));
    T(NT_SUCCESS(J250RenderKmdPinAllocation(ctx1.hContext,first,TRUE,&token)));
    RtlZeroMemory(&destroy,sizeof(destroy));destroy.NumAllocations=1u;destroy.pAllocationList=&allocation;
    T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
    T(J250RenderDescribeAllocation(a,&describe)==STATUS_INVALID_PARAMETER);
    T(J250RenderOpenAllocation(dev1.hDevice,&open)==STATUS_INVALID_PARAMETER);
    RtlZeroMemory(&close,sizeof(close));duplicate[0]=first;duplicate[1]=first;
    close.NumAllocations=2u;close.pOpenHandleList=duplicate;
    T(J250RenderCloseAllocation(dev1.hDevice,&close)==STATUS_INVALID_PARAMETER);
    close.NumAllocations=1u;close.pOpenHandleList=&first;
    T(J250RenderCloseAllocation(dev2.hDevice,&close)==STATUS_INVALID_PARAMETER);
    T(NT_SUCCESS(J250RenderCloseAllocation(dev1.hDevice,&close)));
    close.pOpenHandleList=&second;T(NT_SUCCESS(J250RenderCloseAllocation(dev2.hDevice,&close)));
    T(J250RenderKmdDestroyAdapter(a)==STATUS_DEVICE_BUSY);
    T(NT_SUCCESS(J250RenderDestroyContext(ctx1.hContext)));
    T(NT_SUCCESS(J250RenderDestroyContext(ctx2.hContext)));
    T(NT_SUCCESS(J250RenderDestroyDevice(dev1.hDevice)));
    T(NT_SUCCESS(J250RenderDestroyDevice(dev2.hDevice)));
    T(J250RenderKmdDestroyAdapter(a)==STATUS_DEVICE_BUSY); /* pinned render reference */
    T(NT_SUCCESS(J250RenderKmdReleaseAllocation(a,token)));
    T(NT_SUCCESS(J250RenderKmdDestroyAdapter(a)));
    return 0u;
}

ULONG J250KmdTestAllocationRollback(VOID)
{
    DXGKRNL_INTERFACE x;
    J250_RENDER_KMD_ADAPTER *a;
    struct j250_render_resource_desc desc;
    DXGK_ALLOCATIONINFO info[2];
    DXGKARG_CREATEALLOCATION create;
    make_interface(&x);T(NT_SUCCESS(J250RenderKmdCreateAdapter(&x,NULL,&a)));
    buffer_desc(&desc,4096u);RtlZeroMemory(info,sizeof(info));
    info[0].pPrivateDriverData=&desc;info[0].PrivateDriverDataSize=sizeof(desc);
    info[1]=info[0];RtlZeroMemory(&create,sizeof(create));create.NumAllocations=2u;create.pAllocationInfo=info;
    /* Harness injects allocation failure at the second metadata object. */
    T(J250RenderCreateAllocation(a,&create)==STATUS_INSUFFICIENT_RESOURCES);
    T(info[0].hAllocation==NULL&&info[1].hAllocation==NULL);
    T(NT_SUCCESS(J250RenderKmdDestroyAdapter(a)));
    return 0u;
}
ULONG J250KmdTestAdapterFailure(VOID)
{
    DXGKRNL_INTERFACE x;
    J250_RENDER_KMD_ADAPTER *a=(VOID *)1u;
    make_interface(&x);
    T(J250RenderKmdCreateAdapter(&x,NULL,&a)==STATUS_INSUFFICIENT_RESOURCES);
    T(a==NULL);return 0u;
}
ULONG J250KmdTestDescriptors(VOID)
{
    DXGKRNL_INTERFACE x;
    J250_RENDER_KMD_ADAPTER *a;
    struct j250_render_resource_desc desc;
    DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA standard;
    D3DKMDT_STAGINGSURFACEDATA stage;
    D3DKMDT_GDISURFACEDATA gdi;
    DXGKARG_CREATEALLOCATION create;
    DXGK_ALLOCATIONINFO info[2];
    DXGKARG_QUERYADAPTERINFO query;
    DXGK_QUERYSEGMENTOUT3 segments;
    make_interface(&x);T(NT_SUCCESS(J250RenderKmdCreateAdapter(&x,NULL,&a)));
    RtlZeroMemory(&standard,sizeof(standard));stage.Width=17u;stage.Height=19u;
    standard.StandardAllocationType=D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE;
    standard.pCreateStagingSurfaceData=&stage;
    T(NT_SUCCESS(J250RenderStandardAllocation(a,&standard)));
    T(standard.AllocationPrivateDriverDataSize==64u&&standard.ResourcePrivateDriverDataSize==0u&&stage.Pitch==128u);
    standard.pAllocationPrivateDriverData=&desc;standard.AllocationPrivateDriverDataSize=63u;
    T(J250RenderStandardAllocation(a,&standard)==STATUS_BUFFER_TOO_SMALL);
    standard.AllocationPrivateDriverDataSize=64u;T(NT_SUCCESS(J250RenderStandardAllocation(a,&standard)));
    T(desc.kind==J250_RENDER_TEXTURE2D&&desc.width==17u&&desc.height==19u&&desc.format==J250_RENDER_FORMAT_BGRX8);
    RtlZeroMemory(&gdi,sizeof(gdi));gdi.Width=32u;gdi.Height=32u;gdi.Format=D3DDDIFMT_A8R8G8B8;
    gdi.Type=D3DKMDT_GDISURFACE_LOOKUPTABLE;standard.StandardAllocationType=D3DKMDT_STANDARDALLOCATION_GDISURFACE;
    standard.pCreateGdiSurfaceData=&gdi;T(J250RenderStandardAllocation(a,&standard)==STATUS_NOT_SUPPORTED);
    gdi.Type=D3DKMDT_GDISURFACE_TEXTURE;T(NT_SUCCESS(J250RenderStandardAllocation(a,&standard)));
    T(gdi.Pitch==128u&&desc.format==J250_RENDER_FORMAT_BGRA8);
    standard.StandardAllocationType=D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE;
    {
        D3DKMDT_SHAREDPRIMARYSURFACEDATA m={0};
        DXGKARG_DESCRIBEALLOCATION describe={0};
        DXGKARG_DESTROYALLOCATION destroy={0};
        ULONG data[18]={0};
        standard.pCreateSharedPrimarySurfaceData=&m;
        T(J250RenderStandardAllocation(a,&standard)==STATUS_NOT_SUPPORTED);
        m.Width=540;m.Height=960;m.Format=D3DDDIFMT_X8R8G8B8;
        m.RefreshRate.Numerator=60;m.RefreshRate.Denominator=1;
        standard.pAllocationPrivateDriverData=NULL;
        T(NT_SUCCESS(J250RenderStandardAllocation(a,&standard)));
        T(standard.AllocationPrivateDriverDataSize==sizeof(data));
        standard.pAllocationPrivateDriverData=data;standard.AllocationPrivateDriverDataSize=64;
        T(J250RenderStandardAllocation(a,&standard)==STATUS_BUFFER_TOO_SMALL);
        T(NT_SUCCESS(J250RenderStandardAllocation(a,&standard)));
        RtlZeroMemory(info,sizeof(info));RtlZeroMemory(&create,sizeof(create));
        create.NumAllocations=1;create.pAllocationInfo=info;
        info[0].pPrivateDriverData=data;info[0].PrivateDriverDataSize=sizeof(data);
        data[16]^=1;
        T(J250RenderCreateAllocation(a,&create)==STATUS_INVALID_PARAMETER);
        data[16]^=1;
        T(NT_SUCCESS(J250RenderCreateAllocation(a,&create)));
        describe.hAllocation=info[0].hAllocation;
        T(NT_SUCCESS(J250RenderDescribeAllocation(a,&describe)));
        T(describe.Width==540&&describe.Height==960&&describe.RefreshRate.Numerator==60);
        T(describe.Rotation==D3DDDI_ROTATION_IDENTITY);
        destroy.NumAllocations=1;destroy.pAllocationList=&describe.hAllocation;
        T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
        data[17]=5;
        T(J250RenderCreateAllocation(a,&create)==STATUS_INVALID_PARAMETER);
        data[17]=D3DDDI_ROTATION_270;
        T(NT_SUCCESS(J250RenderCreateAllocation(a,&create)));
        describe.hAllocation=info[0].hAllocation;
        describe.Flags.CheckDisplayMode=1;
        T(NT_SUCCESS(J250RenderDescribeAllocation(a,&describe)));
        T(describe.Rotation==D3DDDI_ROTATION_270&&describe.Width==540&&describe.Height==960);
        T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
        m.Width=768;m.Height=1024;
        T(NT_SUCCESS(J250RenderStandardAllocation(a,&standard)));
        T(NT_SUCCESS(J250RenderCreateAllocation(a,&create)));
        describe.hAllocation=info[0].hAllocation;
        T(NT_SUCCESS(J250RenderDescribeAllocation(a,&describe)));
        T(describe.Width==768&&describe.Height==1024);
        T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
        m.Width=1536;m.Height=864;
        T(NT_SUCCESS(J250RenderStandardAllocation(a,&standard)));
        m.Width=1537;
        T(J250RenderStandardAllocation(a,&standard)==STATUS_NOT_SUPPORTED);
        m.VidPnSourceId=1;
        T(J250RenderStandardAllocation(a,&standard)==STATUS_INVALID_PARAMETER);
    }
    buffer_desc(&desc,4096u);RtlZeroMemory(info,sizeof(info));
    info[0].pPrivateDriverData=&desc;info[0].PrivateDriverDataSize=64u;
    info[1]=info[0];info[1].PrivateDriverDataSize=63u;
    RtlZeroMemory(&create,sizeof(create));create.NumAllocations=2u;create.pAllocationInfo=info;
    T(J250RenderCreateAllocation(a,&create)==STATUS_INVALID_PARAMETER);
    T(info[0].hAllocation==NULL&&info[1].hAllocation==NULL);
    RtlZeroMemory(&query,sizeof(query));RtlZeroMemory(&segments,sizeof(segments));
    query.Type=DXGKQAITYPE_QUERYSEGMENT3;query.pOutputData=&segments;query.OutputDataSize=sizeof(segments);
    T(J250RenderQuerySegments(a,&query)==STATUS_DEVICE_NOT_READY);
    T(NT_SUCCESS(J250RenderKmdDestroyAdapter(a)));return 0u;
}

static __declspec(align(4096)) UCHAR Tables[J250_VM_TABLE_BYTES];
static uint32_t Owners[J250_VM_PAGES];
static struct j250_vm Vm;
static uint32_t AuthorizeToken,AllowedPages[4],AllowedCount;
static ULONG EnterCount,LeaveCount,PublishCount;
static BOOLEAN Ready,Quiet,PublishFail,LeaveFail;
static ULONG LastMdlOffset;
static int vm_quiet(void *p){UNREFERENCED_PARAMETER(p);return Quiet;}
static int vm_authorize(void *p,uint32_t token,uint32_t page,uint32_t access)
{
    ULONG i;UNREFERENCED_PARAMETER(p);
    if(token!=AuthorizeToken||access!=(J250_VM_READ|J250_VM_WRITE))return 0;
    for(i=0;i<AllowedCount;++i)if(page==AllowedPages[i])return 1;
    return 0;
}
static int vm_dummy(void *p,uint32_t page){UNREFERENCED_PARAMETER(p);return page==0xa2000000u;}
static int vm_publish(void *p,const void *tables,size_t bytes,uint32_t root)
{
    UNREFERENCED_PARAMETER(p);UNREFERENCED_PARAMETER(root);
    if(!Quiet||tables!=Tables||bytes!=sizeof(Tables))return -1;
    ++PublishCount;return PublishFail?-1:0;
}
static BOOLEAN paging_ready(PVOID p){UNREFERENCED_PARAMETER(p);return Ready;}
static NTSTATUS paging_enter(PVOID p,HANDLE device,ULONG token,PMDL mdl,ULONG mdlOffset,const uint32_t *pages,
    ULONG count,BOOLEAN unmapping,PHYSICAL_ADDRESS dummy,struct j250_vm **vm)
{
    ULONG i;UNREFERENCED_PARAMETER(p);UNREFERENCED_PARAMETER(device);UNREFERENCED_PARAMETER(dummy);
    if(count>4u||(!unmapping&&!mdl)||!pages)return STATUS_INVALID_PARAMETER;
    AuthorizeToken=token;AllowedCount=count;LastMdlOffset=mdlOffset;
    for(i=0;i<count;++i)AllowedPages[i]=pages[i];
    ++EnterCount;*vm=&Vm;return STATUS_SUCCESS;
}
static NTSTATUS paging_leave(PVOID p,struct j250_vm *vm,int result)
{
    UNREFERENCED_PARAMETER(p);UNREFERENCED_PARAMETER(vm);UNREFERENCED_PARAMETER(result);++LeaveCount;
    return LeaveFail?STATUS_DEVICE_HARDWARE_ERROR:STATUS_SUCCESS;
}
static ULONG setup_vm(VOID)
{
    struct j250_vm_ops ops;
    struct j250_vm_config config;
    RtlZeroMemory(&ops,sizeof(ops));RtlZeroMemory(&config,sizeof(config));
    ops.quiesced=vm_quiet;ops.authorize_page=vm_authorize;ops.authorize_dummy=vm_dummy;ops.publish_root=vm_publish;
    config.tables_cpu=Tables;config.tables_physical=0x90000000u;config.tables_bytes=sizeof(Tables);
    config.owners_cpu=Owners;config.owner_entries=J250_VM_PAGES;
    Quiet=TRUE;Ready=TRUE;PublishFail=FALSE;LeaveFail=FALSE;
    T(j250_vm_build(&Vm,&ops,&config)==J250_VM_OK);
    T(j250_vm_activate(&Vm)==J250_VM_OK);return 0u;
}
ULONG J250KmdTestPaging(ULONG poison)
{
    DXGKRNL_INTERFACE x;
    J250_KMD_PAGING_OPS ops;
    J250_RENDER_KMD_ADAPTER *a;
    struct j250_render_resource_desc desc;
    DXGKARG_CREATEALLOCATION create;
    DXGK_ALLOCATIONINFO info;
    DXGKARG_QUERYADAPTERINFO query;
    DXGK_QUERYSEGMENTOUT3 segments;
    DXGK_SEGMENTDESCRIPTOR3 segment;
    DXGKARG_BUILDPAGINGBUFFER paging;
    DXGKARG_DESTROYALLOCATION destroy;
    struct { MDL Mdl; PFN_NUMBER Pfns[4]; } mdl;
    HANDLE allocation;
    uint32_t physical,access;
    ULONG result=setup_vm();T(result==0u);
    make_interface(&x);RtlZeroMemory(&ops,sizeof(ops));
    ops.Ready=paging_ready;ops.Enter=paging_enter;ops.Leave=paging_leave;
    T(NT_SUCCESS(J250RenderKmdCreateAdapter(&x,&ops,&a)));
    RtlZeroMemory(&query,sizeof(query));RtlZeroMemory(&segments,sizeof(segments));
    query.Type=DXGKQAITYPE_QUERYSEGMENT3;query.pOutputData=&segments;query.OutputDataSize=sizeof(segments);
    T(NT_SUCCESS(J250RenderQuerySegments(a,&query)));T(segments.NbSegment==1u&&segments.PagingBufferSegmentId==0u);
    segments.pSegmentDescriptor=&segment;T(NT_SUCCESS(J250RenderQuerySegments(a,&query)));
    T(segment.BaseAddress.QuadPart==J250_VM_BASE&&segment.Size==J250_VM_BYTES&&segment.Flags.Aperture&&!segment.Flags.CpuVisible);
    buffer_desc(&desc,8192u);RtlZeroMemory(&info,sizeof(info));info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=64u;
    RtlZeroMemory(&create,sizeof(create));create.NumAllocations=1u;create.pAllocationInfo=&info;
    T(NT_SUCCESS(J250RenderCreateAllocation(a,&create)));allocation=info.hAllocation;
    RtlZeroMemory(&mdl,sizeof(mdl));mdl.Mdl.Size=sizeof(mdl);mdl.Mdl.MdlFlags=MDL_PAGES_LOCKED;
    mdl.Mdl.ByteCount=4u*PAGE_SIZE;mdl.Pfns[0]=0xa1000u;mdl.Pfns[1]=0xa1001u;
    mdl.Pfns[2]=0xa1002u;mdl.Pfns[3]=0xa1003u;
    RtlZeroMemory(&paging,sizeof(paging));paging.Operation=DXGK_OPERATION_MAP_APERTURE_SEGMENT;
    paging.MapApertureSegment.hAllocation=allocation;paging.MapApertureSegment.SegmentId=1u;
    paging.MapApertureSegment.OffsetInPages=17u;paging.MapApertureSegment.NumberOfPages=2u;
    paging.MapApertureSegment.pMdl=&mdl.Mdl;paging.MapApertureSegment.MdlOffset=1u;
    paging.pDmaBuffer=(VOID *)0x12340000u;paging.DmaSize=4096u;
    Quiet=FALSE;T(J250RenderBuildPagingBuffer(a,&paging)==STATUS_DEVICE_CONFIGURATION_ERROR);
    T(Vm.mapped_pages==0u&&EnterCount==LeaveCount);Quiet=TRUE;
    paging.MapApertureSegment.MdlOffset=3u;T(J250RenderBuildPagingBuffer(a,&paging)==STATUS_INVALID_PARAMETER);
    paging.MapApertureSegment.MdlOffset=1u;
    if(poison){PublishFail=poison==1u;LeaveFail=poison==2u;
        T(J250RenderBuildPagingBuffer(a,&paging)==STATUS_DEVICE_HARDWARE_ERROR);
        T(Vm.state==J250_VM_POISONED);T(J250RenderKmdDestroyAdapter(a)==STATUS_DEVICE_BUSY);return 0u;}
    T(NT_SUCCESS(J250RenderBuildPagingBuffer(a,&paging)));
    T(paging.pDmaBuffer==(VOID *)0x12340000u&&paging.DmaSize==4096u&&Vm.mapped_pages==2u);
    T(j250_vm_lookup(&Vm,J250_VM_BASE+17u*PAGE_SIZE,&physical,&access)==J250_VM_OK);
    T(physical==0xa1001000u&&access==(J250_VM_READ|J250_VM_WRITE)&&LastMdlOffset==1u);
    T(J250RenderBuildPagingBuffer(a,&paging)==STATUS_DEVICE_BUSY);
    RtlZeroMemory(&destroy,sizeof(destroy));destroy.NumAllocations=1u;destroy.pAllocationList=&allocation;
    T(J250RenderDestroyAllocation(a,&destroy)==STATUS_DEVICE_BUSY);
    RtlZeroMemory(&paging,sizeof(paging));paging.Operation=DXGK_OPERATION_UNMAP_APERTURE_SEGMENT;
    paging.UnmapApertureSegment.hAllocation=allocation;paging.UnmapApertureSegment.SegmentId=1u;
    paging.UnmapApertureSegment.OffsetInPages=17u;paging.UnmapApertureSegment.NumberOfPages=2u;
    paging.UnmapApertureSegment.DummyPage.QuadPart=0xa2000000u;
    T(NT_SUCCESS(J250RenderBuildPagingBuffer(a,&paging)));
    T(Vm.mapped_pages==0u&&Owners[17u]==J250_VM_DUMMY_OWNER);
    T(j250_vm_lookup(&Vm,J250_VM_BASE+17u*PAGE_SIZE,&physical,&access)==J250_VM_OK&&physical==0xa2000000u);
    T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
    T(EnterCount==LeaveCount&&PublishCount>=2u);
    T(NT_SUCCESS(J250RenderKmdDestroyAdapter(a)));return 0u;
}

static ULONG CallbackErrors,Kicks,CompletedNotifications,PreemptNotifications,FaultNotifications,DpcNotifications;
static ULONG LastNotifiedFence,LastPreemption,LastPreemptCompleted;
static BOOLEAN HaltFail,RestartFail,SyncFail;
static ULONG SubmitExtraFlags;
static VOID kick_worker(PVOID p)
{
    UNREFERENCED_PARAMETER(p);if(KeGetCurrentIrql()>DISPATCH_LEVEL)++CallbackErrors;++Kicks;
}
static NTSTATUS stop_and_halt(PVOID p)
{
    UNREFERENCED_PARAMETER(p);if(KeGetCurrentIrql()!=PASSIVE_LEVEL)++CallbackErrors;
    return HaltFail?STATUS_IO_TIMEOUT:STATUS_SUCCESS;
}
static NTSTATUS restart_backend(PVOID p)
{
    UNREFERENCED_PARAMETER(p);if(KeGetCurrentIrql()!=PASSIVE_LEVEL)++CallbackErrors;
    return RestartFail?STATUS_DEVICE_HARDWARE_ERROR:STATUS_SUCCESS;
}
static NTSTATUS APIENTRY synchronize_callback(HANDLE device,PKSYNCHRONIZE_ROUTINE routine,
    PVOID context,ULONG message,PBOOLEAN returned)
{
    KIRQL old;UNREFERENCED_PARAMETER(device);
    if(KeGetCurrentIrql()>DISPATCH_LEVEL||message)++CallbackErrors;
    if(SyncFail)return STATUS_IO_TIMEOUT;
    KeRaiseIrql(3u,&old);*returned=routine(context);KeLowerIrql(old);return STATUS_SUCCESS;
}
static VOID APIENTRY interrupt_callback(CONST HANDLE device,DXGKARGCB_NOTIFY_INTERRUPT_DATA *data)
{
    UNREFERENCED_PARAMETER(device);if(KeGetCurrentIrql()!=3u)++CallbackErrors;
    if(data->InterruptType==DXGK_INTERRUPT_DMA_COMPLETED){
        ++CompletedNotifications;LastNotifiedFence=data->DmaCompleted.SubmissionFenceId;
        if(data->DmaCompleted.NodeOrdinal||data->DmaCompleted.EngineOrdinal)++CallbackErrors;
    }else if(data->InterruptType==DXGK_INTERRUPT_DMA_PREEMPTED){
        ++PreemptNotifications;LastPreemption=data->DmaPreempted.PreemptionFenceId;
        LastPreemptCompleted=data->DmaPreempted.LastCompletedFenceId;
    }else if(data->InterruptType==DXGK_INTERRUPT_DMA_FAULTED){
        ++FaultNotifications;if(NT_SUCCESS(data->DmaFaulted.Status))++CallbackErrors;
    }else ++CallbackErrors;
}
static BOOLEAN APIENTRY queue_dpc_callback(HANDLE device)
{ UNREFERENCED_PARAMETER(device);if(KeGetCurrentIrql()!=3u)++CallbackErrors;return TRUE; }
static VOID APIENTRY notify_dpc_callback(CONST HANDLE device)
{ UNREFERENCED_PARAMETER(device);if(KeGetCurrentIrql()!=DISPATCH_LEVEL)++CallbackErrors;++DpcNotifications; }

static ULONG RenderDma[3][256],RenderPrivate[3][16],PatchCount[3];
static D3DDDI_PATCHLOCATIONLIST RenderPatches[3][J250_RENDER_MAX_ALLOCATION_LIST];
static struct {
    struct j250_render_batch_header Header;
    struct j250_render_command Command;
} RenderWire;
static J250_KMD_ALLOCATION_SNAPSHOT Snapshot;
#ifdef J250_PAIR_FIXTURE
void ModelTileDraw(J250_RENDER_KMD_ADAPTER *,ULONG);
#endif

static NTSTATUS render_packet(HANDLE context,ULONG index,DXGK_ALLOCATIONLIST *list)
{
    DXGKARG_RENDER render={.pCommand=&RenderWire,.CommandLength=sizeof(RenderWire)};
    NTSTATUS status;
    render.pDmaBuffer=RenderDma[index];render.DmaSize=sizeof(RenderDma[index]);
    render.pDmaBufferPrivateData=RenderPrivate[index];render.DmaBufferPrivateDataSize=sizeof(RenderPrivate[index]);
    render.pAllocationList=list;render.AllocationListSize=1u;
    render.pPatchLocationListOut=RenderPatches[index];render.PatchLocationListOutSize=J250_RENDER_MAX_ALLOCATION_LIST;
    status=J250RenderCommands(context,&render);
    if(NT_SUCCESS(status)){
        PatchCount[index]=(ULONG)(render.pPatchLocationListOut-RenderPatches[index]);
        if(render.pDmaBuffer!=RenderDma[index]+256u||render.pDmaBufferPrivateData!=RenderPrivate[index]+16u)
            ++CallbackErrors;
    }
    return status;
}
static NTSTATUS patch_packet(J250_RENDER_KMD_ADAPTER *a,HANDLE context,ULONG index,
                            ULONG fence,DXGK_ALLOCATIONLIST *list)
{
    DXGKARG_PATCH patch;
    RtlZeroMemory(&patch,sizeof(patch));patch.hContext=context;
    patch.pDmaBuffer=RenderDma[index];patch.DmaBufferSize=sizeof(RenderDma[index]);
    patch.DmaBufferSubmissionEndOffset=sizeof(RenderDma[index]);
    patch.pDmaBufferPrivateData=RenderPrivate[index];patch.DmaBufferPrivateDataSize=sizeof(RenderPrivate[index]);
    patch.DmaBufferPrivateDataSubmissionEndOffset=sizeof(RenderPrivate[index]);
    patch.pAllocationList=list;patch.AllocationListSize=1u;
    patch.pPatchLocationList=RenderPatches[index];patch.PatchLocationListSize=PatchCount[index];
    patch.PatchLocationListSubmissionLength=PatchCount[index];patch.SubmissionFenceId=fence;
    return J250RenderPatch(a,&patch);
}
static NTSTATUS submit_packet(J250_RENDER_KMD_ADAPTER *a,HANDLE context,ULONG index,ULONG fence,BOOLEAN dispatch)
{
    DXGKARG_SUBMITCOMMAND submit;
    KIRQL old=PASSIVE_LEVEL;
    NTSTATUS status;
    RtlZeroMemory(&submit,sizeof(submit));submit.hContext=context;
    submit.DmaBufferSize=sizeof(RenderDma[index]);submit.DmaBufferSubmissionEndOffset=sizeof(RenderDma[index]);
    submit.pDmaBufferPrivateData=RenderPrivate[index];submit.DmaBufferPrivateDataSize=sizeof(RenderPrivate[index]);
    submit.DmaBufferPrivateDataSubmissionEndOffset=sizeof(RenderPrivate[index]);submit.SubmissionFenceId=fence;
    submit.Flags.Value=SubmitExtraFlags;
    if(dispatch)KeRaiseIrql(DISPATCH_LEVEL,&old);
    status=J250RenderSubmitCommand(a,&submit);
    if(dispatch)KeLowerIrql(old);
    return status;
}
static NTSTATUS cancel_packet(J250_RENDER_KMD_ADAPTER *a,HANDLE context,ULONG index)
{
    DXGKARG_CANCELCOMMAND cancel;
    RtlZeroMemory(&cancel,sizeof(cancel));cancel.hContext=context;
    cancel.pDmaBuffer=RenderDma[index];cancel.DmaBufferSize=sizeof(RenderDma[index]);
    cancel.DmaBufferSubmissionEndOffset=sizeof(RenderDma[index]);
    cancel.pDmaBufferPrivateData=RenderPrivate[index];cancel.DmaBufferPrivateDataSize=sizeof(RenderPrivate[index]);
    cancel.DmaBufferPrivateDataSubmissionEndOffset=sizeof(RenderPrivate[index]);
    return J250RenderCancelCommand(a,&cancel);
}
static NTSTATUS context_switch(J250_RENDER_KMD_ADAPTER *a,ULONG fence,BOOLEAN paging)
{
    DXGKARG_SUBMITCOMMAND submit;
    KIRQL old;
    NTSTATUS status;
    RtlZeroMemory(&submit,sizeof(submit));submit.Flags.ContextSwitch=1u;
    submit.Flags.Paging=paging?1u:0u;submit.SubmissionFenceId=fence;
    KeRaiseIrql(DISPATCH_LEVEL,&old);status=J250RenderSubmitCommand(a,&submit);
    KeLowerIrql(old);return status;
}

ULONG J250KmdTestRendering(ULONG mode)
{
    DXGKRNL_INTERFACE x;
    J250_RENDER_KMD_ADAPTER *a;
    J250_KMD_PAGING_OPS pagingOps;
    J250_KMD_RENDER_OPS renderOps;
    DXGKARG_CREATEDEVICE dev;
    DXGKARG_CREATECONTEXT ctx;
    struct j250_render_resource_desc desc;
    DXGKARG_CREATEALLOCATION create;
    DXGK_ALLOCATIONINFO info;
    DXGKARG_OPENALLOCATION open;
    DXGK_OPENALLOCATIONINFO oi;
    DXGKARG_BUILDPAGINGBUFFER paging;
    DXGK_ALLOCATIONLIST list;
    DXGKARG_CLOSEALLOCATION close;
    DXGKARG_DESTROYALLOCATION destroy;
    DXGKARG_QUERYADAPTERINFO query;
    struct j250_render_adapter_info adapterInfo;
    DXGKARG_QUERYCURRENTFENCE current;
    DXGKARG_PREEMPTCOMMAND preempt;
    J250_KMD_RENDER_WORK work;
    struct { MDL Mdl; PFN_NUMBER Pfns[2]; } mdl;
    HANDLE allocation,opened;
    KIRQL old;
    ULONG token,epoch,i,initialFence=mode==6u?0xfffffffeu:11u;
    NTSTATUS status;
    T(setup_vm()==0u);make_interface(&x);
    x.DxgkCbSynchronizeExecution=synchronize_callback;x.DxgkCbNotifyInterrupt=interrupt_callback;
    x.DxgkCbQueueDpc=queue_dpc_callback;x.DxgkCbNotifyDpc=notify_dpc_callback;
    RtlZeroMemory(&pagingOps,sizeof(pagingOps));pagingOps.Ready=paging_ready;
    pagingOps.Enter=paging_enter;pagingOps.Leave=paging_leave;
    T(NT_SUCCESS(J250RenderKmdCreateAdapter(&x,&pagingOps,&a)));
    RtlZeroMemory(&renderOps,sizeof(renderOps));renderOps.Ready=paging_ready;
    renderOps.KickWorker=kick_worker;renderOps.StopAndHalt=stop_and_halt;renderOps.Restart=restart_backend;
    T(NT_SUCCESS(J250RenderKmdConfigureRendering(a,&renderOps)));
    RtlZeroMemory(&query,sizeof(query));query.Type=DXGKQAITYPE_UMDRIVERPRIVATE;
    query.pOutputData=&adapterInfo;query.OutputDataSize=sizeof(adapterInfo);
    T(NT_SUCCESS(J250RenderQuerySegments(a,&query)));
    T(adapterInfo.magic==J250_RENDER_ADAPTER_MAGIC&&adapterInfo.version==J250_RENDER_USER_ABI_VERSION&&
      adapterInfo.command_mask==J250_RENDER_USER_COMMAND_MASK&&adapterInfo.max_allocations==128u);
    RtlZeroMemory(&dev,sizeof(dev));dev.hDevice=(HANDLE)0x111u;T(NT_SUCCESS(J250RenderCreateDevice(a,&dev)));
    RtlZeroMemory(&ctx,sizeof(ctx));ctx.hContext=(HANDLE)0x222u;ctx.EngineAffinity=1u;
    T(NT_SUCCESS(J250RenderCreateContext(dev.hDevice,&ctx)));
    buffer_desc(&desc,8192u);RtlZeroMemory(&info,sizeof(info));
    info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=sizeof(desc);
    RtlZeroMemory(&create,sizeof(create));create.NumAllocations=1u;create.pAllocationInfo=&info;
    T(NT_SUCCESS(J250RenderCreateAllocation(a,&create)));allocation=info.hAllocation;Objects[0]=allocation;
    RtlZeroMemory(&open,sizeof(open));RtlZeroMemory(&oi,sizeof(oi));
    oi.hAllocation=100u;open.pOpenAllocation=&oi;open.NumAllocations=1u;
    T(NT_SUCCESS(J250RenderOpenAllocation(dev.hDevice,&open)));opened=oi.hDeviceSpecificAllocation;
    RtlZeroMemory(&list,sizeof(list));list.hDeviceSpecificAllocation=opened;list.WriteOperation=1u;
    RtlZeroMemory(&RenderWire,sizeof(RenderWire));RenderWire.Header.magic=J250_RENDER_USER_BATCH_MAGIC;
    RenderWire.Header.version=J250_RENDER_USER_ABI_VERSION;RenderWire.Header.total_bytes=sizeof(RenderWire);
    RenderWire.Header.command_count=1u;RenderWire.Command.word[0]=J250_RENDER_FILL_BUFFER;
    RenderWire.Command.word[1]=64u;RenderWire.Command.word[3]=4u;RenderWire.Command.word[4]=16u;
    RenderWire.Command.word[5]=0x11223344u;
    CopyFail=TRUE;T(render_packet(ctx.hContext,0u,&list)==STATUS_INVALID_USER_BUFFER);CopyFail=FALSE;
    RenderWire.Header.context_id=9u;T(render_packet(ctx.hContext,0u,&list)==STATUS_INVALID_PARAMETER);
    RenderWire.Header.context_id=0u;
    list.WriteOperation=0u;T(render_packet(ctx.hContext,0u,&list)==STATUS_ACCESS_DENIED);list.WriteOperation=1u;
    RenderWire.Command.word[2]=1u;T(render_packet(ctx.hContext,0u,&list)==STATUS_INVALID_PARAMETER);
    RenderWire.Command.word[2]=0u;
    RtlZeroMemory(&destroy,sizeof(destroy));destroy.NumAllocations=1u;destroy.pAllocationList=&allocation;
    RtlZeroMemory(&close,sizeof(close));close.NumAllocations=1u;close.pOpenHandleList=&opened;
    if(mode==2u){
        T(NT_SUCCESS(render_packet(ctx.hContext,0u,&list)));
        T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
        T(NT_SUCCESS(J250RenderCloseAllocation(dev.hDevice,&close)));
        T(J250RenderDestroyContext(ctx.hContext)==STATUS_DEVICE_BUSY);
        T(NT_SUCCESS(cancel_packet(a,ctx.hContext,0u)));
        T(NT_SUCCESS(J250RenderDestroyContext(ctx.hContext)));
        T(NT_SUCCESS(J250RenderDestroyDevice(dev.hDevice)));
        T(NT_SUCCESS(J250RenderKmdDestroyAdapter(a)));T(CallbackErrors==0u);return 0u;
    }
    if(mode==3u){
        /* One active barrier plus 128 distinct user jobs and 129 queued
         * barrier groups consumes every preallocated system entry. The last
         * extra barrier must coalesce without allocation or capacity failure. */
        list.SegmentId=1u;list.PhysicalAddress.QuadPart=0u;
        T(NT_SUCCESS(context_switch(a,1u,FALSE)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work))&&work.ContextSwitch&&!work.Job);
        token=work.PacketToken;epoch=work.Epoch;
        T(NT_SUCCESS(context_switch(a,2u,TRUE)));
        for(i=0;i<128u;++i){
            T(NT_SUCCESS(render_packet(ctx.hContext,0u,&list)));
            T(NT_SUCCESS(submit_packet(a,ctx.hContext,0u,3u+2u*i,TRUE)));
            T(NT_SUCCESS(context_switch(a,4u+2u*i,FALSE)));
        }
        T(NT_SUCCESS(context_switch(a,259u,TRUE)));
        T(render_packet(ctx.hContext,0u,&list)==STATUS_NO_MEMORY);
        T(NT_SUCCESS(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work))&&work.ContextSwitch&&work.SubmissionFenceId==2u);
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(NT_SUCCESS(J250RenderResetFromTimeout(a)));
        T(CompletedNotifications==2u&&LastNotifiedFence==2u);
        T(NT_SUCCESS(J250RenderCloseAllocation(dev.hDevice,&close)));
        T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
        T(NT_SUCCESS(J250RenderDestroyContext(ctx.hContext)));
        T(NT_SUCCESS(J250RenderDestroyDevice(dev.hDevice)));
        T(NT_SUCCESS(J250RenderKmdDestroyAdapter(a)));T(CallbackErrors==0u);return 0u;
    }
    RtlZeroMemory(&mdl,sizeof(mdl));mdl.Mdl.Size=sizeof(mdl);mdl.Mdl.MdlFlags=MDL_PAGES_LOCKED;
    mdl.Mdl.ByteCount=8192u;mdl.Pfns[0]=0xa1000u;mdl.Pfns[1]=0xa1001u;
    RtlZeroMemory(&paging,sizeof(paging));paging.Operation=DXGK_OPERATION_MAP_APERTURE_SEGMENT;
    paging.MapApertureSegment.hDevice=dev.hDevice;paging.MapApertureSegment.hAllocation=allocation;
    paging.MapApertureSegment.SegmentId=1u;paging.MapApertureSegment.OffsetInPages=17u;
    paging.MapApertureSegment.NumberOfPages=2u;paging.MapApertureSegment.pMdl=&mdl.Mdl;
    T(NT_SUCCESS(J250RenderBuildPagingBuffer(a,&paging)));
    list.SegmentId=1u;list.PhysicalAddress.QuadPart=17u*PAGE_SIZE;
    T(NT_SUCCESS(render_packet(ctx.hContext,0u,&list)));
    T(RenderDma[0][4]==J250_VM_BASE+17u*PAGE_SIZE&&PatchCount[0]==1u);
    if(mode==6u)SubmitExtraFlags=8u;
    T(submit_packet(a,ctx.hContext,0u,initialFence,FALSE)==STATUS_INVALID_PARAMETER);
    T(NT_SUCCESS(submit_packet(a,ctx.hContext,0u,initialFence,TRUE))); /* mandatory prepatch: no Patch call */
    RtlZeroMemory(&current,sizeof(current));T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current)));
    T(current.CurrentFence==0u&&CompletedNotifications==0u&&Kicks==1u);
    T(NT_SUCCESS(J250RenderKmdDequeue(a,&work)));token=work.PacketToken;epoch=work.Epoch;
    T(work.SubmissionFenceId==initialFence&&work.Job->command[0].word[0]==J250_RENDER_FILL_BUFFER);
    T(NT_SUCCESS(J250RenderKmdGetAllocationSnapshot(a,token,work.Job->command[0].word[2],&Snapshot)));
    T(Snapshot.GpuAddress==J250_VM_BASE+17u*PAGE_SIZE&&Snapshot.ByteLength==8192u&&
      Snapshot.WriteCombined&&Snapshot.Description.kind==J250_RENDER_BUFFER&&Snapshot.PhysicalPages[0]==0xa1000000u);
    T(J250RenderDestroyContext(ctx.hContext)==STATUS_DEVICE_BUSY);
    if(mode==7u){
        T(NT_SUCCESS(render_packet(ctx.hContext,1u,&list)));
        T(NT_SUCCESS(submit_packet(a,ctx.hContext,1u,12u,TRUE)));
        RtlZeroMemory(&preempt,sizeof(preempt));preempt.PreemptionFenceId=90u;
        KeRaiseIrql(DISPATCH_LEVEL,&old);status=J250RenderPreemptCommand(a,&preempt);KeLowerIrql(old);
        T(NT_SUCCESS(status));T(NT_SUCCESS(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)));
        T(J250RenderKmdDequeue(a,&work)==STATUS_NO_MORE_ENTRIES);
        T(LastPreemptCompleted==11u&&CompletedNotifications==1u);
        T(NT_SUCCESS(J250RenderResetFromTimeout(a)));
        T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current))&&current.CurrentFence==12u);
        T(CompletedNotifications==1u&&LastNotifiedFence==11u);
        T(NT_SUCCESS(J250RenderRestartFromTimeout(a)));
    }else if(mode==6u){
        T(work.NullRendering&&!work.ContextSwitch);
        T(NT_SUCCESS(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==1u&&LastNotifiedFence==0xfffffffeu);
        SubmitExtraFlags=0u;
        T(NT_SUCCESS(render_packet(ctx.hContext,0u,&list)));
        T(submit_packet(a,ctx.hContext,0u,0xfffffffeu,TRUE)==STATUS_INVALID_PARAMETER);
        RenderPrivate[0][15]=1u;T(submit_packet(a,ctx.hContext,0u,0u,TRUE)==STATUS_INVALID_PARAMETER);
        RenderPrivate[0][15]=0u;T(NT_SUCCESS(submit_packet(a,ctx.hContext,0u,0u,TRUE)));
        T(submit_packet(a,ctx.hContext,0u,0u,TRUE)==STATUS_INVALID_PARAMETER);
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work))&&!work.NullRendering);
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current))&&current.CurrentFence==0u);
        T(CompletedNotifications==2u&&LastNotifiedFence==0u);
        T(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)==STATUS_INVALID_PARAMETER);
        T(NT_SUCCESS(render_packet(ctx.hContext,0u,&list)));
        T(NT_SUCCESS(submit_packet(a,ctx.hContext,0u,1u,TRUE)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work)));
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==3u&&LastNotifiedFence==1u);
    }else if(mode==5u){
        SyncFail=TRUE;T(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)==STATUS_IO_TIMEOUT);
        T(CompletedNotifications==0u);
        T(J250RenderQueryCurrentFence(a,&current)==STATUS_IO_TIMEOUT&&current.CurrentFence==11u);
        SyncFail=FALSE;T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current))&&current.CurrentFence==11u);
        T(CompletedNotifications==1u&&LastNotifiedFence==11u);
        T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current))&&CompletedNotifications==1u);
        T(render_packet(ctx.hContext,0u,&list)==STATUS_DEVICE_NOT_READY);
        T(NT_SUCCESS(J250RenderResetFromTimeout(a)));
        T(NT_SUCCESS(J250RenderRestartFromTimeout(a)));
        T(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)==STATUS_INVALID_PARAMETER);
    }else if(mode==4u){
        T(NT_SUCCESS(context_switch(a,12u,FALSE)));
        T(NT_SUCCESS(context_switch(a,13u,TRUE)));
        T(CompletedNotifications==0u);
        T(NT_SUCCESS(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work)));
        T(work.ContextSwitch&&!work.Job&&!work.RuntimeDevice&&!work.ContextId&&work.SubmissionFenceId==13u);
        T(CompletedNotifications==1u&&LastNotifiedFence==11u);
        T(J250RenderKmdGetAllocationSnapshot(a,work.PacketToken,1u,&Snapshot)==STATUS_INVALID_HANDLE);
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==2u&&LastNotifiedFence==13u);
        T(NT_SUCCESS(context_switch(a,14u,FALSE)));
        RtlZeroMemory(&preempt,sizeof(preempt));preempt.PreemptionFenceId=90u;
        KeRaiseIrql(DISPATCH_LEVEL,&old);status=J250RenderPreemptCommand(a,&preempt);KeLowerIrql(old);
        T(NT_SUCCESS(status));T(J250RenderKmdDequeue(a,&work)==STATUS_NO_MORE_ENTRIES);
        T(PreemptNotifications==1u&&LastPreemptCompleted==13u);
        T(NT_SUCCESS(context_switch(a,14u,TRUE)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work))&&work.ContextSwitch);
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(NT_SUCCESS(context_switch(a,15u,FALSE)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work))&&work.ContextSwitch);
        T(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_IO_TIMEOUT)==STATUS_IO_TIMEOUT);
        T(CompletedNotifications==3u&&LastNotifiedFence==14u&&FaultNotifications==1u);
        T(NT_SUCCESS(J250RenderResetFromTimeout(a)));
        T(NT_SUCCESS(J250RenderRestartFromTimeout(a)));
        T(NT_SUCCESS(context_switch(a,16u,FALSE)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work))&&work.ContextSwitch);
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==4u&&LastNotifiedFence==16u);
#ifdef J250_PAIR_FIXTURE
        for(ULONG i=0;i<2;++i){
            T(NT_SUCCESS(render_packet(ctx.hContext,i,&list)));
            ModelTileDraw(a,RenderPrivate[i][2]);
            T(NT_SUCCESS(submit_packet(a,ctx.hContext,i,17u+i,TRUE)));
        }
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work)));
        T(work.ExtraCount==1&&work.ExtraToken[0]==RenderPrivate[1][2]);
        T(NT_SUCCESS(J250RenderKmdGetAllocationSnapshot(a,work.ExtraToken[0],work.ExtraJob[0]->references[0],&Snapshot)));
        T(J250RenderKmdComplete(a,work.ExtraToken[0],work.Epoch,STATUS_SUCCESS)==STATUS_INVALID_PARAMETER);
        T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current))&&current.CurrentFence==16u);
        preempt.PreemptionFenceId=91u;
        KeRaiseIrql(DISPATCH_LEVEL,&old);status=J250RenderPreemptCommand(a,&preempt);KeLowerIrql(old);
        T(NT_SUCCESS(status));
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==5u&&LastNotifiedFence==18u);
        T(J250RenderKmdDequeue(a,&work)==STATUS_NO_MORE_ENTRIES);
        T(PreemptNotifications==2u&&LastPreemptCompleted==18u);
        for(ULONG i=0;i<3;++i){
            T(NT_SUCCESS(render_packet(ctx.hContext,i,&list)));
            ModelTileDraw(a,RenderPrivate[i][2]);
            T(NT_SUCCESS(submit_packet(a,ctx.hContext,i,19u+i,TRUE)));
        }
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work))&&work.ExtraCount==2);
        T(work.ExtraToken[1]==RenderPrivate[2][2]);
        T(NT_SUCCESS(J250RenderKmdGetAllocationSnapshot(a,work.ExtraToken[1],work.ExtraJob[1]->references[0],&Snapshot)));
        T(J250RenderKmdComplete(a,work.ExtraToken[1],work.Epoch,STATUS_SUCCESS)==STATUS_INVALID_PARAMETER);
        T(CompletedNotifications==5u);
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==6u&&LastNotifiedFence==21u);
        T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current))&&current.CurrentFence==21u);
        T(CompletedNotifications==6u);
#endif
    }else if(mode==1u){
        T(J250RenderKmdComplete(a,token,epoch,STATUS_IO_TIMEOUT)==STATUS_IO_TIMEOUT);
        T(FaultNotifications==1u&&CompletedNotifications==0u);
        HaltFail=TRUE;T(J250RenderResetFromTimeout(a)==STATUS_IO_TIMEOUT);
        T(J250RenderDestroyContext(ctx.hContext)==STATUS_DEVICE_BUSY);
        HaltFail=FALSE;T(NT_SUCCESS(J250RenderResetFromTimeout(a)));
        T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current))&&current.CurrentFence==11u);
        T(CompletedNotifications==0u); /* TDR retirement is not GPU completion. */
        T(NT_SUCCESS(cancel_packet(a,ctx.hContext,0u))); /* cancelled after reset retired token */
        T(NT_SUCCESS(J250RenderRestartFromTimeout(a)));
        T(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)==STATUS_INVALID_PARAMETER);
    }else{
        T(NT_SUCCESS(J250RenderKmdComplete(a,token,epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==1u&&LastNotifiedFence==11u);
        T(NT_SUCCESS(J250RenderQueryCurrentFence(a,&current))&&current.CurrentFence==11u);
        KeRaiseIrql(DISPATCH_LEVEL,&old);J250RenderKmdDpc(a);KeLowerIrql(old);T(DpcNotifications==1u);
        T(NT_SUCCESS(render_packet(ctx.hContext,0u,&list)));
        RenderPatches[0][0].AllocationIndex=1u;
        T(patch_packet(a,ctx.hContext,0u,12u,&list)==STATUS_INVALID_PARAMETER);
        RenderPatches[0][0].AllocationIndex=0u;
        T(NT_SUCCESS(patch_packet(a,ctx.hContext,0u,12u,&list)));
        T(NT_SUCCESS(submit_packet(a,ctx.hContext,0u,12u,TRUE)));
        T(NT_SUCCESS(render_packet(ctx.hContext,1u,&list)));
        T(NT_SUCCESS(submit_packet(a,ctx.hContext,1u,13u,TRUE)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work)));
        RtlZeroMemory(&preempt,sizeof(preempt));preempt.PreemptionFenceId=90u;
        KeRaiseIrql(DISPATCH_LEVEL,&old);status=J250RenderPreemptCommand(a,&preempt);KeLowerIrql(old);
        T(NT_SUCCESS(status)&&PreemptNotifications==0u);
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(J250RenderKmdDequeue(a,&work)==STATUS_NO_MORE_ENTRIES);
        T(PreemptNotifications==1u&&LastPreemption==90u&&LastPreemptCompleted==12u);
        T(NT_SUCCESS(patch_packet(a,ctx.hContext,1u,14u,&list)));
        T(NT_SUCCESS(submit_packet(a,ctx.hContext,1u,14u,TRUE)));
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work)));
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==3u&&LastNotifiedFence==14u);
        for(ULONG i=0;i<2;++i){
            T(NT_SUCCESS(render_packet(ctx.hContext,i,&list)));
            T(NT_SUCCESS(submit_packet(a,ctx.hContext,i,15u+i,TRUE)));
        }
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work)));
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==3u&&LastNotifiedFence==14u);
        T(NT_SUCCESS(J250RenderKmdDequeue(a,&work)));
        T(NT_SUCCESS(J250RenderKmdComplete(a,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(CompletedNotifications==4u&&LastNotifiedFence==16u);
        T(NT_SUCCESS(render_packet(ctx.hContext,2u,&list)));
        T(NT_SUCCESS(cancel_packet(a,ctx.hContext,2u)));
    }
    RtlZeroMemory(&paging,sizeof(paging));paging.Operation=DXGK_OPERATION_UNMAP_APERTURE_SEGMENT;
    paging.UnmapApertureSegment.hAllocation=allocation;paging.UnmapApertureSegment.SegmentId=1u;
    paging.UnmapApertureSegment.OffsetInPages=17u;paging.UnmapApertureSegment.NumberOfPages=2u;
    paging.UnmapApertureSegment.DummyPage.QuadPart=0xa2000000u;
    T(NT_SUCCESS(J250RenderBuildPagingBuffer(a,&paging)));
    T(NT_SUCCESS(J250RenderCloseAllocation(dev.hDevice,&close)));
    T(NT_SUCCESS(J250RenderDestroyAllocation(a,&destroy)));
    T(NT_SUCCESS(J250RenderDestroyContext(ctx.hContext)));
    T(NT_SUCCESS(J250RenderDestroyDevice(dev.hDevice)));
    T(NT_SUCCESS(J250RenderKmdDestroyAdapter(a)));T(CallbackErrors==0u);
    return 0u;
}
