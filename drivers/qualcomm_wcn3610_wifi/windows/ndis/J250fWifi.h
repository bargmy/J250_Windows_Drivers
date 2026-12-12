/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef J250F_NATIVE_WIFI_H
#define J250F_NATIVE_WIFI_H

/* These are WDK headers. Do not substitute the diagnostic j250f_ntabi.h. */
#include <ntifs.h>
#include <ndis.h>
#include "../drivers/qualcomm_wcnss/wcnss_radio.h"

#define JW_TAG 'fW2J'
#define JW_TX_COUNT 64u
#define JW_MULTICAST_MAX 32u
#define JW_EXEMPT_MAX 8u
#define JW_ASSOC_IE_MAX 512u
#define JW_SUPPORTED_FILTERS (NDIS_PACKET_TYPE_802_11_DIRECTED_DATA | \
    NDIS_PACKET_TYPE_802_11_BROADCAST_DATA | NDIS_PACKET_TYPE_802_11_MULTICAST_DATA | \
    NDIS_PACKET_TYPE_802_11_ALL_MULTICAST_DATA | NDIS_PACKET_TYPE_802_11_DIRECTED_MGMT | \
    NDIS_PACKET_TYPE_802_11_BROADCAST_MGMT | NDIS_PACKET_TYPE_802_11_MULTICAST_MGMT | \
    NDIS_PACKET_TYPE_802_11_ALL_MULTICAST_MGMT)
#define JW_IGNORED_FILTERS (NDIS_PACKET_TYPE_PROMISCUOUS | \
    NDIS_PACKET_TYPE_802_11_RAW_DATA | NDIS_PACKET_TYPE_802_11_PROMISCUOUS_MGMT | \
    NDIS_PACKET_TYPE_802_11_RAW_MGMT | NDIS_PACKET_TYPE_802_11_PROMISCUOUS_CTRL)
#define JW_ACCEPTED_FILTERS (JW_SUPPORTED_FILTERS | JW_IGNORED_FILTERS)

typedef enum _JW_SEND_STATE { JwSendFree, JwSendQueued, JwSendHardware } JW_SEND_STATE;
typedef struct _JW_SEND {
    JW_SEND_STATE State;
    PNET_BUFFER_LIST Nbl;
    PNET_BUFFER Next;
    BOOLEAN Cancelled;
    USHORT Exemption;
    UCHAR DestinationClass;
    NDIS_STATUS Status;
    ULONGLONG SubmittedMs;
} JW_SEND;

typedef struct _JW_NATIVE_ATTRIBUTES {
    NDIS_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES Native;
    DOT11_EXTSTA_ATTRIBUTES Station;
    DOT11_PHY_ATTRIBUTES Phy;
    DOT11_AUTH_CIPHER_PAIR Pairs[2];
} JW_NATIVE_ATTRIBUTES;

typedef struct _JW_REASSEMBLY {
    BOOLEAN Active, Seen;
    USHORT Sequence, LastSequence;
    UCHAR NextFragment, Source[6];
    ULONG Length, HeaderLength;
    ULONGLONG LastTime;
    UCHAR Frame[WCNSS_RADIO_MAX_FRAME];
} JW_REASSEMBLY;

typedef struct _JW_ADAPTER {
    NDIS_HANDLE Miniport;
    NDIS_SPIN_LOCK Lock;
    KEVENT WorkEvent;
    HANDLE WorkerHandle;
    volatile LONG Halting, Shutdown, Paused, PauseRequested, CancelOperation;
    volatile LONG RadioFailed;
    BOOLEAN RetainDma, RadioInitialized, RadioStarted, Stopping;
    PNDIS_OID_REQUEST PendingOid, ActiveOid;
    BOOLEAN PendingCancelled;
    BOOLEAN ScanPending, ScanActive;
    BOOLEAN ConnectPending, ConnectActive;
    UCHAR ScanChannels[14];
    ULONG ScanChannelCount, ScanDwell;
    PVOID ScanRequestId;
    PVOID ConnectRequestId;
    ULONGLONG PauseStartedMs;
    JW_SEND Sends[JW_TX_COUNT];
    ULONG OutstandingSends;

    PDEVICE_OBJECT Pdo;
    PDMA_ADAPTER DmaAdapter;
    PVOID DmaCpu;
    PHYSICAL_ADDRESS DmaLogical;
    PUCHAR Wlan, Smem, Doorbell;
    volatile ULONG *Report;
    struct wcnss_radio *Radio;
    struct wcnss_radio_services Services;
    JW_NATIVE_ATTRIBUTES Attributes;
    NDIS_PM_CAPABILITIES PowerCapabilities;
    NDIS_HANDLE ReceivePool;
    PNET_BUFFER_LIST ReceiveNbl;
    PMDL ReceiveMdl;
    DOT11_EXTSTA_RECV_CONTEXT ReceiveContext;
    UCHAR ReceiveBuffer[WCNSS_RADIO_MAX_FRAME];
    UCHAR SendBuffer[WCNSS_RADIO_MAX_FRAME];
    JW_REASSEMBLY Reassembly[17];

    UCHAR Mac[6], Bssid[6];
    BOOLEAN Connected, Operational, NicPower, ExcludeUnencrypted;
    BOOLEAN HiddenNetwork, MediaStreaming, PairwiseKey;
    BOOLEAN GroupKeys[4];
    ULONG DefaultKey, PacketFilter, Lookahead, AutoConfig;
    ULONG UnreachableThreshold;
    NDIS_DEVICE_POWER_STATE PowerState;
    DOT11_SSID DesiredSsid;
    UCHAR DesiredBssid[6];
    DOT11_AUTH_ALGORITHM Authentication;
    DOT11_CIPHER_ALGORITHM UnicastCipher, MulticastCipher;
    ULONG MulticastCount, ExcludedCount, ExemptionCount;
    UCHAR Multicast[JW_MULTICAST_MAX][6], Excluded[JW_MULTICAST_MAX][6];
    DOT11_PRIVACY_EXEMPTION Exemptions[JW_EXEMPT_MAX];
    ULONG AssociationIeLength;
    UCHAR AssociationIes[JW_ASSOC_IE_MAX];
    UCHAR AssociationIeBssid[6];
    struct wcnss_radio_association Association;
    DECLSPEC_ALIGN(8) UCHAR AssociationIndication[5120];
    struct wcnss_bss_entry CurrentBss;
    ULONGLONG AssociationTime, LastQualityTime;
    LONG LastRssi;
    BOOLEAN HaveRssi;
    USHORT Sequence;
    ULONGLONG TxOk, TxErrors, RxOk, RxErrors, RxNoBuffer, TxBytes, RxBytes;
    ULONGLONG TxPackets[3], RxPackets[3]; /* Unicast, multicast, broadcast. */
} JW_ADAPTER;

extern NDIS_HANDLE JwDriverHandle;
extern const NDIS_OID JwSupportedOids[];
extern const ULONG JwSupportedOidsSize;

DRIVER_INITIALIZE DriverEntry;
MINIPORT_INITIALIZE JwInitialize;
MINIPORT_HALT JwHalt;
MINIPORT_UNLOAD JwUnload;
MINIPORT_PAUSE JwPause;
MINIPORT_RESTART JwRestart;
MINIPORT_OID_REQUEST JwOidRequest;
MINIPORT_CANCEL_OID_REQUEST JwCancelOid;
MINIPORT_DIRECT_OID_REQUEST JwDirectOid;
MINIPORT_CANCEL_DIRECT_OID_REQUEST JwCancelDirectOid;
MINIPORT_SEND_NET_BUFFER_LISTS JwSendNetBufferLists;
MINIPORT_CANCEL_SEND JwCancelSend;
MINIPORT_RETURN_NET_BUFFER_LISTS JwReturnNetBufferLists;
MINIPORT_DEVICE_PNP_EVENT_NOTIFY JwPnpEvent;
MINIPORT_SHUTDOWN JwShutdown;

NDIS_STATUS JwSetAttributes(JW_ADAPTER *);
NDIS_STATUS JwProcessOid(JW_ADAPTER *, PNDIS_OID_REQUEST);
NDIS_STATUS JwQueueScan(JW_ADAPTER *, PNDIS_OID_REQUEST);
void JwRunScan(JW_ADAPTER *);
void JwRunConnect(JW_ADAPTER *);
void JwRunSends(JW_ADAPTER *);
void JwCompleteAllSends(JW_ADAPTER *, NDIS_STATUS);
void JwReceive(void *, const uint8_t *, size_t, uint8_t, int8_t, uint8_t, int);
void JwTransmitComplete(void *, uintptr_t, int);
void JwPeerDisconnected(void *, uint16_t);
void JwIndicate(JW_ADAPTER *, NDIS_STATUS, PVOID, ULONG, PVOID);
void JwDisassociate(JW_ADAPTER *, DOT11_ASSOC_STATUS);
void JwQuality(JW_ADAPTER *);
void JwResetMib(JW_ADAPTER *);
void JwFatalRadio(JW_ADAPTER *, NDIS_STATUS);
NDIS_STATUS JwRadioStatus(int);
BOOLEAN JwMacEqual(const UCHAR *, const UCHAR *);
BOOLEAN JwValidMac(const UCHAR *);
ULONG JwFrequency(UCHAR);
ULONGLONG JwNowMs(void *);
BOOLEAN JwRange(ULONG, ULONG, ULONG);
void JwHeader(NDIS_OBJECT_HEADER *, UCHAR, UCHAR, USHORT);

#endif
