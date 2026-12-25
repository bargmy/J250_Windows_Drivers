/* SPDX-License-Identifier: MIT
 * The actual KMD/VM execute here. Reuse the explicit NT/VM callback fixture.
 * The final worker is a CPU reference model, not an Adreno execution claim. */
#include "test_kmd_arm.c"
#include "integration_bridge.h"
#include "../windows/j250_panel_damage.h"

#define IT_CAPACITY 32u
typedef struct IT_ALLOCATION {
    HANDLE Allocation,Opened;
    ULONG Bytes,ResidentPage;
    UCHAR *Data;
} IT_ALLOCATION;
static IT_ALLOCATION ItAllocation[IT_CAPACITY];
static J250_RENDER_KMD_ADAPTER *ItAdapter;
static HANDLE ItDevice,ItContext;
static DRIVER_INITIALIZATION_DATA ItDdi;
static ULONG ItChecks,ItError,ItFence,ItExecuted;
static ULONG ItDma[16384],ItPrivate[16];
static D3DDDI_PATCHLOCATIONLIST ItPatch[128];
static DXGK_ALLOCATIONLIST ItList[256];
static J250_KMD_ALLOCATION_SNAPSHOT ItSource,ItDestination;
#define I(x) do { ++ItChecks; if(!(x)){ItError=__LINE__;return 0x80004005u;} } while(0)
uint32_t ITKmdAssertions(void){return ItChecks+Checks;}
uint32_t ITKmdError(void){return ItError;}
uint32_t ITKmdExecuted(void){return ItExecuted;}
static PVOID APIENTRY it_handle_data(CONST DXGKARGCB_GETHANDLEDATA *q)
{
    if(!q||q->Type!=DXGK_HANDLE_ALLOCATION||q->Flags.Value||q->hObject<10u||q->hObject>=10u+IT_CAPACITY)return NULL;
    return ItAllocation[q->hObject-10u].Allocation;
}
uint32_t ITKmdInitialize(void)
{
    DXGKRNL_INTERFACE x;
    J250_KMD_PAGING_OPS pagingOps;
    J250_KMD_RENDER_OPS renderOps;
    J250RenderBindDdis(&ItDdi);
    I(!ItAdapter&&setup_vm()==0u);make_interface(&x);x.DxgkCbGetHandleData=it_handle_data;
    x.DxgkCbSynchronizeExecution=synchronize_callback;x.DxgkCbNotifyInterrupt=interrupt_callback;
    x.DxgkCbQueueDpc=queue_dpc_callback;x.DxgkCbNotifyDpc=notify_dpc_callback;
    RtlZeroMemory(&pagingOps,sizeof(pagingOps));pagingOps.Ready=paging_ready;
    pagingOps.Enter=paging_enter;pagingOps.Leave=paging_leave;
    I(NT_SUCCESS(J250RenderKmdCreateAdapter(&x,&pagingOps,&ItAdapter)));
    RtlZeroMemory(&renderOps,sizeof(renderOps));renderOps.Ready=paging_ready;
    renderOps.KickWorker=kick_worker;renderOps.StopAndHalt=stop_and_halt;renderOps.Restart=restart_backend;
    I(NT_SUCCESS(J250RenderKmdConfigureRendering(ItAdapter,&renderOps)));return 0u;
}
uint32_t ITKmdQuery(void *data,uint32_t bytes)
{
    DXGKARG_QUERYADAPTERINFO query;
    RtlZeroMemory(&query,sizeof(query));query.Type=DXGKQAITYPE_UMDRIVERPRIVATE;
    query.pOutputData=data;query.OutputDataSize=bytes;return (uint32_t)ItDdi.DxgkDdiQueryAdapterInfo(ItAdapter,&query);
}
uint32_t ITKmdCreateDevice(void)
{
    DXGKARG_CREATEDEVICE device;
    I(ItAdapter&&!ItDevice);RtlZeroMemory(&device,sizeof(device));device.hDevice=(HANDLE)0x2222u;
    I(NT_SUCCESS(ItDdi.DxgkDdiCreateDevice(ItAdapter,&device)));ItDevice=device.hDevice;return 0u;
}
uint32_t ITKmdDestroyDevice(void)
{
    I(ItDevice&&!ItContext);I(NT_SUCCESS(ItDdi.DxgkDdiDestroyDevice(ItDevice)));ItDevice=NULL;return 0u;
}
uint32_t ITKmdCreateContext(void)
{
    DXGKARG_CREATECONTEXT context;
    I(ItDevice&&!ItContext);RtlZeroMemory(&context,sizeof(context));context.hContext=(HANDLE)0x3333u;
    context.EngineAffinity=1u;I(NT_SUCCESS(ItDdi.DxgkDdiCreateContext(ItDevice,&context)));
    ItContext=context.hContext;return 0u;
}
uint32_t ITKmdDestroyContext(void)
{
    I(ItContext);I(NT_SUCCESS(ItDdi.DxgkDdiDestroyContext(ItContext)));ItContext=NULL;return 0u;
}
uint32_t ITKmdShutdown(void)
{
    ULONG i;
    I(!ItContext&&!ItDevice&&ItAdapter);
    for(i=0;i<IT_CAPACITY;++i)I(!ItAllocation[i].Allocation);
    I(NT_SUCCESS(ItDdi.DxgkDdiResetFromTimeout(ItAdapter)));
    I(NT_SUCCESS(J250RenderKmdDestroyAdapter(ItAdapter)));ItAdapter=NULL;
    I(CallbackErrors==0u);return 0u;
}
uint32_t ITKmdAllocate(uint32_t token,const void *description,uint32_t descriptionBytes,
                       void *backing,uint32_t backingBytes)
{
    IT_ALLOCATION *slot;
    DXGK_ALLOCATIONINFO info;
    DXGKARG_CREATEALLOCATION create;
    DXGK_OPENALLOCATIONINFO oi;
    DXGKARG_OPENALLOCATION open;
    DXGKARG_BUILDPAGINGBUFFER paging;
    struct {MDL Mdl;PFN_NUMBER Pfns[4];} mdl;
    ULONG i,pages,index=token-10u;
    I(index<IT_CAPACITY&&ItContext&&description&&backing);
    slot=&ItAllocation[index];I(!slot->Allocation);
    RtlZeroMemory(&info,sizeof(info));info.pPrivateDriverData=(PVOID)description;
    info.PrivateDriverDataSize=descriptionBytes;RtlZeroMemory(&create,sizeof(create));
    create.NumAllocations=1u;create.pAllocationInfo=&info;
    I(NT_SUCCESS(ItDdi.DxgkDdiCreateAllocation(ItAdapter,&create)));
    slot->Allocation=info.hAllocation;slot->Bytes=(ULONG)info.Size;slot->Data=backing;
    I(slot->Bytes==backingBytes&&slot->Bytes&&slot->Bytes<=4u*PAGE_SIZE);
    RtlZeroMemory(&oi,sizeof(oi));oi.hAllocation=token;RtlZeroMemory(&open,sizeof(open));
    open.NumAllocations=1u;open.pOpenAllocation=&oi;
    I(NT_SUCCESS(ItDdi.DxgkDdiOpenAllocation(ItDevice,&open)));slot->Opened=oi.hDeviceSpecificAllocation;
    pages=slot->Bytes/PAGE_SIZE;RtlZeroMemory(&mdl,sizeof(mdl));mdl.Mdl.Size=sizeof(mdl);
    mdl.Mdl.MdlFlags=MDL_PAGES_LOCKED;mdl.Mdl.ByteCount=slot->Bytes;
    for(i=0;i<pages;++i)mdl.Pfns[i]=0xa1000u+index*16u+i;
    slot->ResidentPage=17u+index*32u;
    RtlZeroMemory(&paging,sizeof(paging));paging.Operation=DXGK_OPERATION_MAP_APERTURE_SEGMENT;
    paging.MapApertureSegment.hAllocation=slot->Allocation;paging.MapApertureSegment.hDevice=ItDevice;
    paging.MapApertureSegment.SegmentId=1u;paging.MapApertureSegment.OffsetInPages=slot->ResidentPage;
    paging.MapApertureSegment.NumberOfPages=pages;paging.MapApertureSegment.pMdl=&mdl.Mdl;
    I(NT_SUCCESS(ItDdi.DxgkDdiBuildPagingBuffer(ItAdapter,&paging)));return 0u;
}
uint32_t ITKmdDestroyAllocation(uint32_t token)
{
    IT_ALLOCATION *slot;
    DXGKARG_BUILDPAGINGBUFFER paging;
    DXGKARG_CLOSEALLOCATION close;
    DXGKARG_DESTROYALLOCATION destroy;
    I(token>=10u&&token<10u+IT_CAPACITY);slot=&ItAllocation[token-10u];I(slot->Allocation);
    RtlZeroMemory(&paging,sizeof(paging));paging.Operation=DXGK_OPERATION_UNMAP_APERTURE_SEGMENT;
    paging.UnmapApertureSegment.hAllocation=slot->Allocation;paging.UnmapApertureSegment.hDevice=ItDevice;
    paging.UnmapApertureSegment.SegmentId=1u;paging.UnmapApertureSegment.OffsetInPages=slot->ResidentPage;
    paging.UnmapApertureSegment.NumberOfPages=slot->Bytes/PAGE_SIZE;
    paging.UnmapApertureSegment.DummyPage.QuadPart=0xa2000000u;
    I(NT_SUCCESS(ItDdi.DxgkDdiBuildPagingBuffer(ItAdapter,&paging)));
    RtlZeroMemory(&close,sizeof(close));close.NumAllocations=1u;close.pOpenHandleList=&slot->Opened;
    I(NT_SUCCESS(ItDdi.DxgkDdiCloseAllocation(ItDevice,&close)));
    RtlZeroMemory(&destroy,sizeof(destroy));destroy.NumAllocations=1u;destroy.pAllocationList=&slot->Allocation;
    I(NT_SUCCESS(ItDdi.DxgkDdiDestroyAllocation(ItAdapter,&destroy)));RtlZeroMemory(slot,sizeof(*slot));return 0u;
}
static UCHAR *it_cpu_address(const J250_KMD_ALLOCATION_SNAPSHOT *snapshot)
{
    ULONG i;
    for(i=0;i<IT_CAPACITY;++i)if(ItAllocation[i].Allocation&&
        snapshot->GpuAddress==J250_VM_BASE+ItAllocation[i].ResidentPage*PAGE_SIZE&&
        snapshot->PhysicalPages[0]==0xa1000000u+i*16u*PAGE_SIZE&&
        snapshot->ByteLength==ItAllocation[i].Bytes)return ItAllocation[i].Data;
    return NULL;
}
static uint32_t it_execute_reference(J250_KMD_RENDER_WORK *work)
{
    ULONG i,row,column;
    UCHAR *source,*destination;
    I(work->Job&&!work->ContextSwitch&&!work->NullRendering);
    for(i=0;i<work->Job->command_count;++i){
        const uint32_t *c=work->Job->command[i].word;
        if(c[0]==J250_RENDER_COPY_BUFFER||c[0]==J250_RENDER_COPY_TEXTURE2D){
            I(NT_SUCCESS(J250RenderKmdGetAllocationSnapshot(ItAdapter,work->PacketToken,c[2],&ItSource)));
            I(NT_SUCCESS(J250RenderKmdGetAllocationSnapshot(ItAdapter,work->PacketToken,c[3],&ItDestination)));
            source=it_cpu_address(&ItSource);destination=it_cpu_address(&ItDestination);I(source&&destination);
            if(c[0]==J250_RENDER_COPY_BUFFER)RtlMoveMemory(destination+c[5],source+c[4],c[6]);
            else for(row=0;row<c[11];++row)
                RtlMoveMemory(destination+ItDestination.Subresource[c[5]].offset+
                    (c[9]+row)*ItDestination.Subresource[c[5]].row_pitch+c[8]*4u,
                    source+ItSource.Subresource[c[4]].offset+
                    (c[7]+row)*ItSource.Subresource[c[4]].row_pitch+c[6]*4u,c[10]*4u);
        }else{
            I(NT_SUCCESS(J250RenderKmdGetAllocationSnapshot(ItAdapter,work->PacketToken,c[2],&ItDestination)));
            destination=it_cpu_address(&ItDestination);I(destination);
            if(c[0]==J250_RENDER_TEXTURE_VERTEX){
                I(NT_SUCCESS(J250RenderKmdGetAllocationSnapshot(ItAdapter,work->PacketToken,c[11],&ItSource)));
                I(c[11]!=c[2]&&c[14]==(39|(6<<8)|(2<<18))&&c[15]==(49|(27<<8)|(11<<18))&&it_cpu_address(&ItSource)!=destination);
                I(c[3]==(i==0?0xbf400000u:i==1?0:0x3f400000u));
                I(c[12]==(i==0?0:i==1?0x3f000000:0x3f800000)&&c[13]==(i==1?0:0x3f800000));
            }else if(c[0]==J250_RENDER_COLOR_VERTEX){
                /* Transport only. The separate backend model checks DMA. */
                I(ItDestination.Description.format==J250_RENDER_FORMAT_BGRA8);
                I(ItDestination.Description.width==32&&ItDestination.Description.height==16);
                I(c[6]==0x3f800000&&c[7]==0x3f800000&&c[10]==0x3f800000);
            }else if(c[0]==J250_RENDER_FILL_BUFFER)
                for(column=0;column<c[4];column+=4u)RtlCopyMemory(destination+c[3]+column,&c[5],4u);
            else{
                I(c[0]==J250_RENDER_CLEAR_TEXTURE2D);
                for(row=0;row<c[7];++row)for(column=0;column<c[6];++column)
                    RtlCopyMemory(destination+ItDestination.Subresource[c[3]].offset+
                        (c[5]+row)*ItDestination.Subresource[c[3]].row_pitch+(c[4]+column)*4u,&c[8],4u);
            }
        }
        ++ItExecuted;
    }
    return 0u;
}
uint32_t ITKmdRender(const void *wire,uint32_t bytes,const void *allocationList,uint32_t count)
{
    const uint32_t *userList=allocationList;
    DXGKARG_RENDER render={.pCommand=wire,.CommandLength=bytes};
    DXGKARG_PATCH patch;
    DXGKARG_SUBMITCOMMAND submit;
    DXGKARG_QUERYCURRENTFENCE current;
    J250_KMD_RENDER_WORK work;
    ULONG i,patchCount;
    KIRQL old;
    NTSTATUS status;
    I(ItContext&&count&&count<=128u);RtlZeroMemory(ItList,sizeof(ItList));
    for(i=0;i<count;++i){
        ULONG token=userList[2u*i],flags=userList[2u*i+1u];
        IT_ALLOCATION *slot;
        I(token>=10u&&token<10u+IT_CAPACITY&&!(flags&~1u));slot=&ItAllocation[token-10u];
        I(slot->Allocation&&slot->Opened);
        ItList[i].hDeviceSpecificAllocation=slot->Opened;ItList[i].WriteOperation=flags&1u;
        ItList[i].SegmentId=1u;ItList[i].PhysicalAddress.QuadPart=slot->ResidentPage*PAGE_SIZE;
    }
    render.pAllocationList=ItList;render.AllocationListSize=count;
    render.pDmaBuffer=ItDma;render.DmaSize=sizeof(ItDma);render.pDmaBufferPrivateData=ItPrivate;
    render.DmaBufferPrivateDataSize=sizeof(ItPrivate);render.pPatchLocationListOut=ItPatch;
    render.PatchLocationListOutSize=128u;
    status=ItDdi.DxgkDdiRender(ItContext,&render);if(!NT_SUCCESS(status))return (uint32_t)status;
    patchCount=(ULONG)(render.pPatchLocationListOut-ItPatch);
    RtlZeroMemory(&patch,sizeof(patch));patch.hContext=ItContext;patch.pDmaBuffer=ItDma;
    patch.DmaBufferSize=sizeof(ItDma);patch.DmaBufferSubmissionEndOffset=sizeof(ItDma);
    patch.pDmaBufferPrivateData=ItPrivate;patch.DmaBufferPrivateDataSize=sizeof(ItPrivate);
    patch.DmaBufferPrivateDataSubmissionEndOffset=sizeof(ItPrivate);
    patch.pAllocationList=ItList;patch.AllocationListSize=count;patch.pPatchLocationList=ItPatch;
    patch.PatchLocationListSize=patch.PatchLocationListSubmissionLength=patchCount;
    patch.SubmissionFenceId=++ItFence;I(NT_SUCCESS(ItDdi.DxgkDdiPatch(ItAdapter,&patch)));
    RtlZeroMemory(&submit,sizeof(submit));submit.hContext=ItContext;submit.DmaBufferSize=sizeof(ItDma);
    submit.DmaBufferSubmissionEndOffset=sizeof(ItDma);submit.pDmaBufferPrivateData=ItPrivate;
    submit.DmaBufferPrivateDataSize=sizeof(ItPrivate);submit.DmaBufferPrivateDataSubmissionEndOffset=sizeof(ItPrivate);
    submit.SubmissionFenceId=ItFence;
    KeRaiseIrql(DISPATCH_LEVEL,&old);status=ItDdi.DxgkDdiSubmitCommand(ItAdapter,&submit);KeLowerIrql(old);
    I(NT_SUCCESS(status));RtlZeroMemory(&current,sizeof(current));
    I(NT_SUCCESS(ItDdi.DxgkDdiQueryCurrentFence(ItAdapter,&current))&&current.CurrentFence==ItFence-1u);
    I(NT_SUCCESS(J250RenderKmdDequeue(ItAdapter,&work))&&work.SubmissionFenceId==ItFence);
    I(it_execute_reference(&work)==0u);
    I(NT_SUCCESS(J250RenderKmdComplete(ItAdapter,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
    I(NT_SUCCESS(ItDdi.DxgkDdiQueryCurrentFence(ItAdapter,&current))&&current.CurrentFence==ItFence);
    I(LastNotifiedFence==ItFence&&CompletedNotifications==ItFence);
    KeRaiseIrql(DISPATCH_LEVEL,&old);ItDdi.DxgkDdiDpcRoutine(ItAdapter);KeLowerIrql(old);return 0u;
}

/* Exercise Present with the same resident opens used for the preceding draw.
 * A color fill initializes the target, then two windows are copied into it. */
uint32_t ITKmdPresentTest(void)
{
    DXGKARG_PRESENT a;
    DXGKARG_SUBMITCOMMAND sub;
    J250_KMD_RENDER_WORK work;
    RECT clips[2]={{3,4,6,7},{9,8,13,10}};
    RECT panel={0,0,540,960},damage={300,20,900,70};
    I(panel_damage(&damage,panel,D3DKMDT_VPPR_ROTATE270));
    I(damage.left==470&&damage.right==520&&damage.top==300&&damage.bottom==900);
    damage=(RECT){959,539,960,540};
    I(panel_damage(&damage,panel,D3DKMDT_VPPR_ROTATE90));
    I(damage.left==539&&damage.right==540&&damage.top==0&&damage.bottom==1);
    damage=(RECT){0,0,961,540};
    I(!panel_damage(&damage,panel,D3DKMDT_VPPR_ROTATE270));
    ULONG i,j;
    KIRQL old;
    NTSTATUS status;
    I(ItList[0].hDeviceSpecificAllocation&&ItList[1].hDeviceSpecificAllocation);
    ItList[2]=ItList[1];ItList[1]=ItList[0];RtlZeroMemory(ItList,sizeof(ItList[0]));
    for(i=0;i<2u;i++){
        RtlZeroMemory(&a,sizeof(a));
        a.pAllocationList=ItList;
        a.pDmaBuffer=ItDma;a.DmaSize=sizeof(ItDma);
        a.pDmaBufferPrivateData=ItPrivate;a.DmaBufferPrivateDataSize=sizeof(ItPrivate);
        a.Flags.Flip=1u;I(ItDdi.DxgkDdiPresent(ItContext,&a)==STATUS_NOT_SUPPORTED);
        a.Flags.Value=2u;a.Color=0x12345678u;
        a.DstRect=(RECT){0,0,16,16};
        if(i){
            a.Flags.Value=1u;
            a.DstRect=(RECT){2,3,14,13};a.SrcRect=(RECT){0,0,11,10};
            I(ItDdi.DxgkDdiPresent(ItContext,&a)==STATUS_NOT_SUPPORTED);
            a.SrcRect.right=12;a.SubRectCnt=2u;a.pDstSubRects=clips;
            clips[1].right=15;I(ItDdi.DxgkDdiPresent(ItContext,&a)==STATUS_INVALID_PARAMETER);
            clips[1].right=13;
        }
        ItList[2].WriteOperation=0;
        I(ItDdi.DxgkDdiPresent(ItContext,&a)==STATUS_ACCESS_DENIED);
        ItList[2].WriteOperation=1;
        I(a.pDmaBuffer==ItDma&&a.pDmaBufferPrivateData==ItPrivate);
        DXGK_ALLOCATIONLIST source=ItList[1];
        if(i){
            ItList[1].SegmentId=0;
            ItList[1].PhysicalAddress.QuadPart=PAGE_SIZE;
            I(ItDdi.DxgkDdiPresent(ItContext,&a)==STATUS_INVALID_PARAMETER);
            ItList[1].PhysicalAddress.QuadPart=0;
        }
        I(NT_SUCCESS(ItDdi.DxgkDdiPresent(ItContext,&a)));
        if(i){
            I(ItList[1].SegmentId==0&&ItList[1].PhysicalAddress.QuadPart==0);
            I(ItDma[4]==J250_VM_BASE+source.PhysicalAddress.LowPart||
              ItDma[5]==J250_VM_BASE+source.PhysicalAddress.LowPart);
            ItList[1]=source;
        }
        I(a.pDmaBuffer==ItDma+RTL_NUMBER_OF(ItDma)&&a.pDmaBufferPrivateData==ItPrivate+RTL_NUMBER_OF(ItPrivate));
        RtlZeroMemory(&sub,sizeof(sub));sub.hContext=ItContext;
        sub.DmaBufferSize=sub.DmaBufferSubmissionEndOffset=sizeof(ItDma);
        sub.DmaBufferPrivateDataSize=sub.DmaBufferPrivateDataSubmissionEndOffset=sizeof(ItPrivate);
        sub.pDmaBufferPrivateData=ItPrivate;sub.SubmissionFenceId=++ItFence;
        KeRaiseIrql(DISPATCH_LEVEL,&old);
        status=ItDdi.DxgkDdiSubmitCommand(ItAdapter,&sub);KeLowerIrql(old);
        I(status==STATUS_INVALID_PARAMETER);
        sub.Flags.Present=1;sub.Flags.RedirectedPresent=i;
        KeRaiseIrql(DISPATCH_LEVEL,&old);
        status=ItDdi.DxgkDdiSubmitCommand(ItAdapter,&sub);KeLowerIrql(old);
        I(NT_SUCCESS(status));
        I(NT_SUCCESS(J250RenderKmdDequeue(ItAdapter,&work))&&work.SubmissionFenceId==ItFence);
        I(work.Job&&work.Job->command_count==i+1u);
        if(i)for(j=0;j<2;j++){
            const uint32_t *w=work.Job->command[j].word;
            I(w[6]==(ULONG)clips[j].left-2u&&w[7]==(ULONG)clips[j].top-3u);
        }
        I(it_execute_reference(&work)==0u);
        I(NT_SUCCESS(J250RenderKmdComplete(ItAdapter,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        I(LastNotifiedFence==ItFence&&CompletedNotifications==ItFence);
        KeRaiseIrql(DISPATCH_LEVEL,&old);ItDdi.DxgkDdiDpcRoutine(ItAdapter);KeLowerIrql(old);
    }
    return 0;
}

uint32_t ITKmdGdiTest(void)
{
    struct {
        DXGK_RENDERKM_COMMAND fill;
        DXGK_RENDERKM_COMMAND copy;
        RECT clips[2];
    } stream;
    DXGKARG_RENDER render={.pCommand=&stream,.CommandLength=sizeof(stream)};
    DXGKARG_CREATECONTEXT ctx;
    DXGKARG_PATCH patch;
    DXGKARG_SUBMITCOMMAND submit;
    DXGKARG_QUERYCURRENTFENCE current;
    J250_KMD_RENDER_WORK work;
    ULONG count=256,patchCount;
    KIRQL old;
    NTSTATUS status;
    DXGK_GDIARG_COLORFILL *f=&stream.fill.Command.ColorFill;
    DXGK_GDIARG_BITBLT *b=&stream.copy.Command.BitBlt;
    RtlZeroMemory(&stream,sizeof(stream));
    stream.fill.OpCode=DXGK_GDIOP_COLORFILL;stream.fill.CommandSize=sizeof(stream.fill);
    f->DstRect=(RECT){0,0,16,16};f->Rop=DXGK_GDIROPCF_PATCOPY;
    f->DstAllocationIndex=255;f->Color=0x76543210;
    stream.copy.OpCode=DXGK_GDIOP_BITBLT;stream.copy.CommandSize=sizeof(stream)-sizeof(stream.fill);
    b->DstRect=(RECT){2,2,16,16};b->SrcRect=(RECT){0,0,14,14};
    b->SrcAllocationIndex=1;b->DstAllocationIndex=255;b->Rop=DXGK_GDIROP_SRCCOPY;
    b->NumSubRects=2;b->pSubRects=stream.clips;b->SrcPitch=b->DstPitch=J250_RENDER_ROW_ALIGNMENT;
    stream.clips[0]=(RECT){2,3,4,5};stream.clips[1]=(RECT){10,11,16,16};
    ItList[255]=ItList[2];
    render.pAllocationList=ItList;render.AllocationListSize=count;
    render.pDmaBuffer=ItDma;render.DmaSize=sizeof(ItDma);render.pDmaBufferPrivateData=ItPrivate;
    render.DmaBufferPrivateDataSize=sizeof(ItPrivate);render.pPatchLocationListOut=ItPatch;
    render.PatchLocationListOutSize=128u;
    I(ItDdi.DxgkDdiRenderKm(ItContext,&render)==STATUS_INVALID_PARAMETER);
    RtlZeroMemory(&ctx,sizeof(ctx));ctx.Flags.GdiContext=1;ctx.EngineAffinity=1;
    ctx.hContext=(HANDLE)0x4444u;
    I(NT_SUCCESS(ItDdi.DxgkDdiCreateContext(ItDevice,&ctx)));
    I(ctx.ContextInfo.AllocationListSize==count);
    b->NumSubRects=3;
    I(ItDdi.DxgkDdiRenderKm(ctx.hContext,&render)==STATUS_INVALID_PARAMETER);
    b->NumSubRects=2;stream.clips[1].right=17;
    I(ItDdi.DxgkDdiRenderKm(ctx.hContext,&render)==STATUS_INVALID_PARAMETER);
    stream.clips[1].right=16;b->Rop=DXGK_GDIROP_SRCAND;
    I(ItDdi.DxgkDdiRenderKm(ctx.hContext,&render)==STATUS_NOT_SUPPORTED);
    b->Rop=DXGK_GDIROP_SRCCOPY;b->SrcPitch=J250_RENDER_ROW_ALIGNMENT*2u;
    I(ItDdi.DxgkDdiRenderKm(ctx.hContext,&render)==STATUS_NOT_SUPPORTED);
    b->SrcPitch=J250_RENDER_ROW_ALIGNMENT;ItList[255].WriteOperation=0;
    I(ItDdi.DxgkDdiRenderKm(ctx.hContext,&render)==STATUS_ACCESS_DENIED);
    ItList[255].WriteOperation=1;render.PatchLocationListOutSize=1;
    I(ItDdi.DxgkDdiRenderKm(ctx.hContext,&render)==STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER);
    I(render.pPatchLocationListOut==ItPatch&&render.pDmaBuffer==ItDma&&!render.MultipassOffset);
    render.PatchLocationListOutSize=128;
    I(NT_SUCCESS(ItDdi.DxgkDdiRenderKm(ctx.hContext,&render)));
    I(render.MultipassOffset==sizeof(stream)&&render.pPatchLocationListOut==ItPatch+2);
    patchCount=(ULONG)(render.pPatchLocationListOut-ItPatch);
    RtlZeroMemory(&patch,sizeof(patch));patch.hContext=ctx.hContext;patch.pDmaBuffer=ItDma;
    patch.DmaBufferSize=sizeof(ItDma);patch.DmaBufferSubmissionEndOffset=sizeof(ItDma);
    patch.pDmaBufferPrivateData=ItPrivate;patch.DmaBufferPrivateDataSize=sizeof(ItPrivate);
    patch.DmaBufferPrivateDataSubmissionEndOffset=sizeof(ItPrivate);
    patch.pAllocationList=ItList;patch.AllocationListSize=count;patch.pPatchLocationList=ItPatch;
    patch.PatchLocationListSize=patch.PatchLocationListSubmissionLength=patchCount;
    patch.SubmissionFenceId=++ItFence;I(NT_SUCCESS(ItDdi.DxgkDdiPatch(ItAdapter,&patch)));
    RtlZeroMemory(&submit,sizeof(submit));submit.hContext=ctx.hContext;submit.DmaBufferSize=sizeof(ItDma);
    submit.DmaBufferSubmissionEndOffset=sizeof(ItDma);submit.pDmaBufferPrivateData=ItPrivate;
    submit.DmaBufferPrivateDataSize=sizeof(ItPrivate);submit.DmaBufferPrivateDataSubmissionEndOffset=sizeof(ItPrivate);
    submit.SubmissionFenceId=ItFence;
    KeRaiseIrql(DISPATCH_LEVEL,&old);status=ItDdi.DxgkDdiSubmitCommand(ItAdapter,&submit);KeLowerIrql(old);
    I(NT_SUCCESS(status));RtlZeroMemory(&current,sizeof(current));
    I(NT_SUCCESS(ItDdi.DxgkDdiQueryCurrentFence(ItAdapter,&current))&&current.CurrentFence==ItFence-1u);
    I(NT_SUCCESS(J250RenderKmdDequeue(ItAdapter,&work))&&work.SubmissionFenceId==ItFence);
    I(it_execute_reference(&work)==0u);
    I(NT_SUCCESS(J250RenderKmdComplete(ItAdapter,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
    I(NT_SUCCESS(ItDdi.DxgkDdiQueryCurrentFence(ItAdapter,&current))&&current.CurrentFence==ItFence);
    I(LastNotifiedFence==ItFence&&CompletedNotifications==ItFence);
    KeRaiseIrql(DISPATCH_LEVEL,&old);ItDdi.DxgkDdiDpcRoutine(ItAdapter);KeLowerIrql(old);
    I(NT_SUCCESS(ItDdi.DxgkDdiDestroyContext(ctx.hContext)));return 0u;
}
