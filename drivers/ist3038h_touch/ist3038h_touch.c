/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Standalone Windows RT 8.1 ARM32 WDM HID minidriver for Imagis IST3038H
 * (ACPI\IST3038) on Samsung Galaxy J2 Pro (SM-J250F, MSM8917).
 *
 * Talks directly to MSM8917 TLMM MMIO (0x01000000):
 *   - GPIO 10: I2C3 SDA (bit-banged)
 *   - GPIO 11: I2C3 SCL (bit-banged)
 *   - GPIO 65: IST3038H INT (active-low input)
 *   - GPIO 91: IST3038H power enable (active-high output)
 */
#include <wdm.h>
#include <hidport.h>

static inline ULONG ArmReadReg32(volatile ULONG *Reg)
{
    ULONG v = *Reg;
    __asm__ volatile("dsb sy" ::: "memory");
    return v;
}

static inline VOID ArmWriteReg32(volatile ULONG *Reg, ULONG Val)
{
    __asm__ volatile("dsb sy" ::: "memory");
    *Reg = Val;
}

#undef READ_REGISTER_ULONG
#undef WRITE_REGISTER_ULONG
#define READ_REGISTER_ULONG(r)     ArmReadReg32((volatile ULONG *)(r))
#define WRITE_REGISTER_ULONG(r, v) ArmWriteReg32((volatile ULONG *)(r), (v))

#define TLMM_PHYS_BASE     0x01000000ULL
#define TLMM_SPAN          0x00100000U
#define GPIO_CFG(b, p)     ((PULONG)((PUCHAR)(b) + ((ULONG)(p) * 0x1000U)))
#define GPIO_IN_OUT(b, p)  ((PULONG)((PUCHAR)(b) + ((ULONG)(p) * 0x1000U) + 4U))

#define GPIO_I2C_SDA       10U
#define GPIO_I2C_SCL       11U
#define GPIO_TOUCH_INT     65U
#define GPIO_TOUCH_PWR     91U

#define IST3038_I2C_ADDR   0x50U
#define IST30XX_HIB_INTR   0x30000004U
#define IST30XX_HIB_COORD  0x30000008U

#define TOUCH_MAX_X        539
#define TOUCH_MAX_Y        959

typedef struct _IST3038_EXT {
    PDEVICE_OBJECT  LowerDevice;
    PUCHAR          TlmmBase;
    KSPIN_LOCK      Lock;
    PIRP            PendingReadIrp;
    PKTHREAD        PollThread;
    KEVENT          StopEvent;
    BOOLEAN         Started;
    UCHAR           LastButtons;
    USHORT          LastX;
    USHORT          LastY;
} IST3038_EXT, *PIST3038_EXT;

/* 5-byte HID absolute pointer report: [buttons(1), X(2), Y(2)] */
static const UCHAR g_ReportDescriptor[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x02,        /* Usage (Mouse) */
    0xA1, 0x01,        /* Collection (Application) */
    0x09, 0x01,        /*   Usage (Pointer) */
    0xA1, 0x00,        /*   Collection (Physical) */
    0x05, 0x09,        /*     Usage Page (Button) */
    0x19, 0x01,        /*     Usage Minimum (Button 1) */
    0x29, 0x01,        /*     Usage Maximum (Button 1) */
    0x15, 0x00,        /*     Logical Minimum (0) */
    0x25, 0x01,        /*     Logical Maximum (1) */
    0x95, 0x01,        /*     Report Count (1) */
    0x75, 0x01,        /*     Report Size (1) */
    0x81, 0x02,        /*     Input (Data, Variable, Absolute) */
    0x95, 0x01,        /*     Report Count (1) */
    0x75, 0x07,        /*     Report Size (7) */
    0x81, 0x03,        /*     Input (Constant) */
    0x05, 0x01,        /*     Usage Page (Generic Desktop) */
    0x09, 0x30,        /*     Usage (X) */
    0x09, 0x31,        /*     Usage (Y) */
    0x15, 0x00,        /*     Logical Minimum (0) */
    0x26, 0xBF, 0x03,  /*     Logical Maximum (959) - matches max axis */
    0x75, 0x10,        /*     Report Size (16) */
    0x95, 0x02,        /*     Report Count (2) */
    0x81, 0x02,        /*     Input (Data, Variable, Absolute) */
    0xC0,              /*   End Collection */
    0xC0               /* End Collection */
};

static const HID_DESCRIPTOR g_HidDescriptor = {
    sizeof(HID_DESCRIPTOR),
    HID_HID_DESCRIPTOR_TYPE,
    0x0100,
    0x00,
    0x01,
    { { HID_REPORT_DESCRIPTOR_TYPE, sizeof(g_ReportDescriptor) } }
};

static void I2cSetLine(PUCHAR Tlmm, ULONG Pin, BOOLEAN High)
{
    ULONG cfg = READ_REGISTER_ULONG(GPIO_CFG(Tlmm, Pin));
    if (High) {
        WRITE_REGISTER_ULONG(GPIO_CFG(Tlmm, Pin), cfg & ~(1UL << 9));
    } else {
        ULONG io = READ_REGISTER_ULONG(GPIO_IN_OUT(Tlmm, Pin));
        WRITE_REGISTER_ULONG(GPIO_IN_OUT(Tlmm, Pin), io & ~2UL);
        WRITE_REGISTER_ULONG(GPIO_CFG(Tlmm, Pin), cfg | (1UL << 9));
    }
}

static BOOLEAN I2cReadPin(PUCHAR Tlmm, ULONG Pin)
{
    return (READ_REGISTER_ULONG(GPIO_IN_OUT(Tlmm, Pin)) & 1UL) != 0UL;
}

static void I2cDelay(void) { KeStallExecutionProcessor(5); }

static void I2cStart(PUCHAR Tlmm)
{
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    I2cSetLine(Tlmm, GPIO_I2C_SCL, TRUE);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SDA, FALSE);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    I2cDelay();
}

static void I2cStop(PUCHAR Tlmm)
{
    I2cSetLine(Tlmm, GPIO_I2C_SDA, FALSE);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SCL, TRUE);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    I2cDelay();
}

static BOOLEAN I2cWriteByte(PUCHAR Tlmm, UCHAR Byte)
{
    BOOLEAN ack;
    for (ULONG i = 0; i < 8; i++) {
        I2cSetLine(Tlmm, GPIO_I2C_SDA, (Byte & (0x80U >> i)) != 0U);
        I2cDelay();
        I2cSetLine(Tlmm, GPIO_I2C_SCL, TRUE);
        I2cDelay();
        I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
        I2cDelay();
    }
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SCL, TRUE);
    I2cDelay();
    ack = !I2cReadPin(Tlmm, GPIO_I2C_SDA);
    I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    I2cDelay();
    return ack;
}

static UCHAR I2cReadByte(PUCHAR Tlmm, BOOLEAN Ack)
{
    UCHAR val = 0;
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    for (ULONG i = 0; i < 8; i++) {
        I2cDelay();
        I2cSetLine(Tlmm, GPIO_I2C_SCL, TRUE);
        I2cDelay();
        if (I2cReadPin(Tlmm, GPIO_I2C_SDA)) {
            val |= (UCHAR)(0x80U >> i);
        }
        I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    }
    I2cSetLine(Tlmm, GPIO_I2C_SDA, !Ack);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SCL, TRUE);
    I2cDelay();
    I2cSetLine(Tlmm, GPIO_I2C_SCL, FALSE);
    I2cSetLine(Tlmm, GPIO_I2C_SDA, TRUE);
    I2cDelay();
    return val;
}

static BOOLEAN IstReadReg32(PUCHAR Tlmm, ULONG RegAddr, PULONG OutVal)
{
    UCHAR buf[4];
    BOOLEAN ok;

    /* Function 0 (GPIO), pull-up (3), input (OE=0) */
    WRITE_REGISTER_ULONG(GPIO_CFG(Tlmm, GPIO_I2C_SDA), 0x3UL);
    WRITE_REGISTER_ULONG(GPIO_CFG(Tlmm, GPIO_I2C_SCL), 0x3UL);

    I2cStart(Tlmm);
    ok  = I2cWriteByte(Tlmm, (UCHAR)(IST3038_I2C_ADDR << 1));
    ok &= I2cWriteByte(Tlmm, (UCHAR)(RegAddr >> 24));
    ok &= I2cWriteByte(Tlmm, (UCHAR)(RegAddr >> 16));
    ok &= I2cWriteByte(Tlmm, (UCHAR)(RegAddr >> 8));
    ok &= I2cWriteByte(Tlmm, (UCHAR)(RegAddr));
    if (ok) {
        I2cStart(Tlmm);
        ok = I2cWriteByte(Tlmm, (UCHAR)((IST3038_I2C_ADDR << 1) | 1U));
        if (ok) {
            for (ULONG i = 0; i < 4; i++) {
                buf[i] = I2cReadByte(Tlmm, i < 3);
            }
            *OutVal = ((ULONG)buf[0]) | ((ULONG)buf[1] << 8) |
                      ((ULONG)buf[2] << 16) | ((ULONG)buf[3] << 24);
        }
    }
    I2cStop(Tlmm);
    return ok;
}

static VOID CompletePendingRead(PIST3038_EXT Ext, UCHAR Buttons, USHORT X, USHORT Y)
{
    KIRQL irql;
    PIRP irp;

    KeAcquireSpinLock(&Ext->Lock, &irql);
    irp = Ext->PendingReadIrp;
    Ext->PendingReadIrp = NULL;
    KeReleaseSpinLock(&Ext->Lock, irql);

    if (irp != NULL) {
        PUCHAR out = (PUCHAR)irp->UserBuffer;
        out[0] = Buttons;
        out[1] = (UCHAR)(X & 0xFF);
        out[2] = (UCHAR)(X >> 8);
        out[3] = (UCHAR)(Y & 0xFF);
        out[4] = (UCHAR)(Y >> 8);
        irp->IoStatus.Status = STATUS_SUCCESS;
        irp->IoStatus.Information = 5;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
    }
}

static VOID PollThreadProc(PVOID Context)
{
    PIST3038_EXT Ext = (PIST3038_EXT)Context;
    LARGE_INTEGER interval;
    interval.QuadPart = -100000LL; /* 10 ms */

    while (KeWaitForSingleObject(&Ext->StopEvent, Executive, KernelMode, FALSE, &interval) == STATUS_TIMEOUT) {
        if (!Ext->Started || Ext->TlmmBase == NULL) {
            continue;
        }
        /* INT is active-low on GPIO 65 */
        if (!I2cReadPin(Ext->TlmmBase, GPIO_TOUCH_INT)) {
            ULONG intr = 0, coord = 0;
            if (IstReadReg32(Ext->TlmmBase, IST30XX_HIB_INTR, &intr) &&
                IstReadReg32(Ext->TlmmBase, IST30XX_HIB_COORD, &coord)) {
                ULONG fingers = intr & 0xFU;
                USHORT y = (USHORT)(coord & 0xFFFU);
                USHORT x = (USHORT)((coord >> 12) & 0xFFFU);
                UCHAR btn = (fingers > 0) ? 1 : 0;

                if (x > TOUCH_MAX_X) x = TOUCH_MAX_X;
                if (y > TOUCH_MAX_Y) y = TOUCH_MAX_Y;

                /* Map X/Y into 0..959 logical range for Windows pointer */
                USHORT scaledX = (USHORT)(((ULONG)x * 959U) / TOUCH_MAX_X);
                if (btn != Ext->LastButtons || scaledX != Ext->LastX || y != Ext->LastY) {
                    Ext->LastButtons = btn;
                    Ext->LastX = scaledX;
                    Ext->LastY = y;
                    CompletePendingRead(Ext, btn, scaledX, y);
                }
            }
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS DispatchInternalIoctl(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    PIST3038_EXT Ext = (PIST3038_EXT)((PHID_DEVICE_EXTENSION)DevObj->DeviceExtension)->MiniDeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS status = STATUS_NOT_SUPPORTED;
    ULONG_PTR info = 0;

    switch (sp->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR:
        if (sp->Parameters.DeviceIoControl.OutputBufferLength >= sizeof(g_HidDescriptor)) {
            RtlCopyMemory(Irp->UserBuffer, &g_HidDescriptor, sizeof(g_HidDescriptor));
            info = sizeof(g_HidDescriptor);
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_BUFFER_TOO_SMALL;
        }
        break;
    case IOCTL_HID_GET_REPORT_DESCRIPTOR:
        if (sp->Parameters.DeviceIoControl.OutputBufferLength >= sizeof(g_ReportDescriptor)) {
            RtlCopyMemory(Irp->UserBuffer, g_ReportDescriptor, sizeof(g_ReportDescriptor));
            info = sizeof(g_ReportDescriptor);
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_BUFFER_TOO_SMALL;
        }
        break;
    case IOCTL_HID_GET_DEVICE_ATTRIBUTES:
        if (sp->Parameters.DeviceIoControl.OutputBufferLength >= sizeof(HID_DEVICE_ATTRIBUTES)) {
            PHID_DEVICE_ATTRIBUTES attr = (PHID_DEVICE_ATTRIBUTES)Irp->UserBuffer;
            attr->Size = sizeof(HID_DEVICE_ATTRIBUTES);
            attr->VendorID = 0x1B96;  /* Imagis */
            attr->ProductID = 0x3038; /* IST3038H */
            attr->VersionNumber = 0x0100;
            info = sizeof(HID_DEVICE_ATTRIBUTES);
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_BUFFER_TOO_SMALL;
        }
        break;
    case IOCTL_HID_READ_REPORT: {
        KIRQL irql;
        if (sp->Parameters.DeviceIoControl.OutputBufferLength < 5) {
            status = STATUS_BUFFER_TOO_SMALL;
            break;
        }
        KeAcquireSpinLock(&Ext->Lock, &irql);
        if (Ext->PendingReadIrp != NULL) {
            KeReleaseSpinLock(&Ext->Lock, irql);
            status = STATUS_DEVICE_BUSY;
            break;
        }
        IoMarkIrpPending(Irp);
        Ext->PendingReadIrp = Irp;
        KeReleaseSpinLock(&Ext->Lock, irql);
        return STATUS_PENDING;
    }
    }

    Irp->IoStatus.Status = status;
    Irp->IoStatus.Information = info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS DispatchPnp(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    PIST3038_EXT Ext = (PIST3038_EXT)((PHID_DEVICE_EXTENSION)DevObj->DeviceExtension)->MiniDeviceExtension;
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS status;

    if (sp->MinorFunction == IRP_MN_START_DEVICE) {
        PHYSICAL_ADDRESS pa;
        pa.QuadPart = TLMM_PHYS_BASE;
        Ext->TlmmBase = (PUCHAR)MmMapIoSpace(pa, TLMM_SPAN, MmNonCached);
        if (Ext->TlmmBase != NULL) {
            /* Power on touch (GPIO 91 high), configure INT (GPIO 65 pull-up input) */
            WRITE_REGISTER_ULONG(GPIO_CFG(Ext->TlmmBase, GPIO_TOUCH_PWR), 0x200UL);
            WRITE_REGISTER_ULONG(GPIO_IN_OUT(Ext->TlmmBase, GPIO_TOUCH_PWR), 0x2UL);
            WRITE_REGISTER_ULONG(GPIO_CFG(Ext->TlmmBase, GPIO_TOUCH_INT), 0x3UL);
            Ext->Started = TRUE;
        }
    } else if (sp->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        Ext->Started = FALSE;
        KeSetEvent(&Ext->StopEvent, IO_NO_INCREMENT, FALSE);
        if (Ext->PollThread != NULL) {
            KeWaitForSingleObject(Ext->PollThread, Executive, KernelMode, FALSE, NULL);
            ObDereferenceObject(Ext->PollThread);
            Ext->PollThread = NULL;
        }
        if (Ext->TlmmBase != NULL) {
            MmUnmapIoSpace(Ext->TlmmBase, TLMM_SPAN);
            Ext->TlmmBase = NULL;
        }
    }

    IoSkipCurrentIrpStackLocation(Irp);
    status = IoCallDriver(Ext->LowerDevice, Irp);
    return status;
}

static NTSTATUS AddDevice(PDRIVER_OBJECT DrvObj, PDEVICE_OBJECT DevObj)
{
    PHID_DEVICE_EXTENSION hidExt = (PHID_DEVICE_EXTENSION)DevObj->DeviceExtension;
    PIST3038_EXT Ext = (PIST3038_EXT)hidExt->MiniDeviceExtension;
    HANDLE hThread = NULL;
    NTSTATUS status;

    RtlZeroMemory(Ext, sizeof(*Ext));
    Ext->LowerDevice = hidExt->NextDeviceObject;
    KeInitializeSpinLock(&Ext->Lock);
    KeInitializeEvent(&Ext->StopEvent, NotificationEvent, FALSE);

    status = PsCreateSystemThread(&hThread, THREAD_ALL_ACCESS, NULL, NULL, NULL, PollThreadProc, Ext);
    if (NT_SUCCESS(status)) {
        ObReferenceObjectByHandle(hThread, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&Ext->PollThread, NULL);
        ZwClose(hThread);
    }

    DevObj->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID Unload(PDRIVER_OBJECT DrvObj) { UNREFERENCED_PARAMETER(DrvObj); }

NTSTATUS DriverEntry(PDRIVER_OBJECT DrvObj, PUNICODE_STRING RegPath)
{
    HID_MINIDRIVER_REGISTRATION reg;
    DrvObj->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = DispatchInternalIoctl;
    DrvObj->MajorFunction[IRP_MJ_PNP] = DispatchPnp;
    DrvObj->DriverExtension->AddDevice = AddDevice;
    DrvObj->DriverUnload = Unload;

    RtlZeroMemory(&reg, sizeof(reg));
    reg.Revision = HID_REVISION;
    reg.DriverObject = DrvObj;
    reg.RegistryPath = RegPath;
    reg.DeviceExtensionSize = sizeof(IST3038_EXT);
    reg.DevicesArePolled = FALSE;
    return HidRegisterMinidriver(&reg);
}
