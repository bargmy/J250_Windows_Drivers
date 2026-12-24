/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* EA8061S 43 02 00 on J250F. Only the local, calibrated build enables this.
 * The display remains in inherited video mode. No PHY, rail or PLL changes. */
#include "panel-local.h"

static NTSTATUS PanelTransfer(volatile ULONG *r,const ULONG *words,ULONG count)
{
    LARGE_INTEGER delay;
    delay.QuadPart=-10000;
    r[0x110/4]=1; /* W1C only CMD_DMA_DONE; poll with IRQ masks off. */
    r[0x15c/4]=0x30006;
    J250MemoryBarrier();
    for(ULONG i=0;i<count;i++){
        r[0x17c/4]=words[i];
        J250MemoryBarrier();
    }
    r[0x4c/4]=count*4;
    J250MemoryBarrier();
    r[0x90/4]=1;
    J250MemoryBarrier();
    ULONGLONG start=KeQueryInterruptTime();
    NTSTATUS status=STATUS_IO_TIMEOUT;
    do{
        ULONG irq=r[0x110/4];
        if(irq&(1u<<24)){status=STATUS_IO_DEVICE_ERROR;break;}
        if((irq&1)&&!(r[2]&2)){status=STATUS_SUCCESS;break;}
        (void)KeDelayExecutionThread(KernelMode,FALSE,&delay);
    }while(KeQueryInterruptTime()-start<800000ULL);
    r[0x1ec/4]=1;J250MemoryBarrier();
    r[0x1ec/4]=0;J250MemoryBarrier();
    r[0x15c/4]=0;
    r[0x110/4]=1;
    J250MemoryBarrier();
    return status;
}

/* PresentMutex held at APC_LEVEL. Only use the two fixed packet groups;
 * neither the application nor the brightness API provides raw commands. */
static NTSTATUS PanelApply(J250_DEVICE *d,UCHAR level)
{
    volatile ULONG *r=d->PanelDsi;
    if(!r||level>100||d->PanelFault||!d->Owned||!d->Started||d->SystemDisplay||
       !d->Timing||!(d->Timing[0]&1)||r[0]!=0x10040002||
       (r[1]&0x1f3)!=0x133||r[0x2c/4]!=0x03cf02c5||
       (r[2]&6)||(r[0x15c/4]&3))
        return STATUS_DEVICE_NOT_READY;
    ULONG ctrl=r[1],dma=r[0x3c/4],len=r[0x4c/4],trigger=r[0x84/4],
          mask=r[0x10c/4],irq=r[0x110/4]&0xa222aa02u,tpg=r[0x15c/4];
    if(r[0x110/4]&(1u<<24)){
        /* Inherited video can have sticky status from the bootloader.
         * Acknowledge only observed W1C bits, then check a full frame. */
        ULONG f=r[3]&0xcccc4409u,a=r[0x68/4],t=r[0xc0/4]&0x111,
              phy=r[0xb4/4]&0x11111,clk=r[0x120/4]&0x10000;
        if(f)r[3]=f;
        if(a){r[0x68/4]=a;J250MemoryBarrier();r[0x68/4]=0;}
        if(t)r[0xc0/4]=t;
        if(phy)r[0xb4/4]=phy;
        if(clk)r[0x120/4]=clk;
        if(r[2]&0x80000000u)r[2]=0x80000000u;
        J250MemoryBarrier();
        r[0x110/4]=irq|(1u<<24);
        J250MemoryBarrier();
        LARGE_INTEGER delay;
        delay.QuadPart=-200000;
        (void)KeDelayExecutionThread(KernelMode,FALSE,&delay);
        if((r[0x110/4]&(1u<<24))||(r[2]&6)||d->SystemDisplay)
            return STATUS_DEVICE_NOT_READY;
    }
    r[0x110/4]=0;
    r[0x10c/4]=mask|0xf0000u;
    r[1]=ctrl|4;
    r[0x3c/4]=0x14000000;
    r[0x84/4]=(trigger&~7u)|4;
    J250MemoryBarrier();
    NTSTATUS status=PanelTransfer(r,PanelCommands[level][0],14);
    if(NT_SUCCESS(status))status=PanelTransfer(r,PanelCommands[level][1],16);
    r[0x15c/4]=tpg;
    r[0x4c/4]=len;
    r[0x84/4]=trigger;
    r[0x3c/4]=dma;
    r[1]=ctrl;
    r[0x10c/4]=mask;
    r[0x110/4]=irq;
    J250MemoryBarrier();
    if(!NT_SUCCESS(status))d->PanelFault=TRUE;
    return status;
}
