/* SPDX-License-Identifier: GPL-3.0-only */
#include "J250fWifi.h"

static const UCHAR JwRates[] = {2,4,11,22,12,18,24,36,48,72,96,108};

NDIS_STATUS JwSetAttributes(JW_ADAPTER *a)
{
    NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES general;
    JW_NATIVE_ATTRIBUTES *b = &a->Attributes;
    ULONG i;
    NDIS_STATUS status;
    RtlZeroMemory(&general, sizeof(general));
    JwHeader(&general.Header, NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES,
        NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2,
        NDIS_SIZEOF_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES_REVISION_2);
    general.MediaType = NdisMediumNative802_11;
    general.PhysicalMediumType = NdisPhysicalMediumNative802_11;
    general.MtuSize = 2304;
    general.MaxXmitLinkSpeed = general.MaxRcvLinkSpeed = 54000000;
    general.XmitLinkSpeed = general.RcvLinkSpeed = NDIS_LINK_SPEED_UNKNOWN;
    /* Native Wi-Fi link management uses DOT11 association indications. */
    general.MediaConnectState = MediaConnectStateConnected;
    general.MediaDuplexState = MediaDuplexStateFull;
    general.LookaheadSize = 2304;
    general.MacOptions = NDIS_MAC_OPTION_COPY_LOOKAHEAD_DATA | NDIS_MAC_OPTION_NO_LOOPBACK;
    general.SupportedPacketFilters = JW_ACCEPTED_FILTERS;
    general.MaxMulticastListSize = JW_MULTICAST_MAX;
    general.MacAddressLength = 6;
    RtlCopyMemory(general.PermanentMacAddress, a->Mac, 6);
    RtlCopyMemory(general.CurrentMacAddress, a->Mac, 6);
    general.AccessType = NET_IF_ACCESS_BROADCAST;
    general.DirectionType = NET_IF_DIRECTION_SENDRECEIVE;
    general.ConnectionType = NET_IF_CONNECTION_DEDICATED;
    general.IfType = IF_TYPE_IEEE80211;
    general.IfConnectorPresent = TRUE;
    general.SupportedStatistics = NDIS_STATISTICS_XMIT_OK_SUPPORTED | NDIS_STATISTICS_RCV_OK_SUPPORTED |
        NDIS_STATISTICS_XMIT_ERROR_SUPPORTED | NDIS_STATISTICS_RCV_ERROR_SUPPORTED |
        NDIS_STATISTICS_RCV_NO_BUFFER_SUPPORTED | NDIS_STATISTICS_BYTES_XMIT_SUPPORTED |
        NDIS_STATISTICS_BYTES_RCV_SUPPORTED;
    general.SupportedPauseFunctions = NdisPauseFunctionsUnsupported;
    general.SupportedOidList = (PNDIS_OID)JwSupportedOids;
    general.SupportedOidListLength = JwSupportedOidsSize;
    JwHeader(&a->PowerCapabilities.Header, NDIS_OBJECT_TYPE_DEFAULT,
        NDIS_PM_CAPABILITIES_REVISION_2, NDIS_SIZEOF_NDIS_PM_CAPABILITIES_REVISION_2);
    general.PowerManagementCapabilitiesEx = &a->PowerCapabilities;
    status = NdisMSetMiniportAttributes(a->Miniport, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&general);
    if (status != NDIS_STATUS_SUCCESS) return status;

    RtlZeroMemory(b, sizeof(*b));
    JwHeader(&b->Native.Header, NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES,
        NDIS_MINIPORT_ADAPTER_802_11_ATTRIBUTES_REVISION_2,
        NDIS_SIZEOF_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES_REVISION_2);
    b->Native.OpModeCapability = DOT11_OPERATION_MODE_EXTENSIBLE_STATION;
    b->Native.NumOfTXBuffers = JW_TX_COUNT;
    b->Native.NumOfRXBuffers = 128;
    b->Native.NumSupportedPhys = 1;
    b->Native.SupportedPhyAttributes = &b->Phy;
    b->Native.ExtSTAAttributes = &b->Station;
    JwHeader(&b->Station.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_EXTSTA_ATTRIBUTES_REVISION_2,
        RTL_SIZEOF_THROUGH_FIELD(DOT11_EXTSTA_ATTRIBUTES, pAdhocSupportedMcastAlgoPairs));
    b->Station.uScanSSIDListSize = 1;
    b->Station.uDesiredBSSIDListSize = 1;
    b->Station.uDesiredSSIDListSize = 1;
    b->Station.uExcludedMacAddressListSize = JW_MULTICAST_MAX;
    b->Station.uPrivacyExemptionListSize = JW_EXEMPT_MAX;
    b->Station.uKeyMappingTableSize = 1;
    b->Station.uDefaultKeyTableSize = 4;
    b->Pairs[0].AuthAlgoId = DOT11_AUTH_ALGO_80211_OPEN;
    b->Pairs[0].CipherAlgoId = DOT11_CIPHER_ALGO_NONE;
    b->Pairs[1].AuthAlgoId = DOT11_AUTH_ALGO_RSNA_PSK;
    b->Pairs[1].CipherAlgoId = DOT11_CIPHER_ALGO_CCMP;
    b->Station.uInfraNumSupportedUcastAlgoPairs = 2;
    b->Station.uInfraNumSupportedMcastAlgoPairs = 2;
    b->Station.pInfraSupportedUcastAlgoPairs = b->Pairs;
    b->Station.pInfraSupportedMcastAlgoPairs = b->Pairs;
    JwHeader(&b->Phy.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_PHY_ATTRIBUTES_REVISION_1, sizeof(b->Phy));
    b->Phy.PhyType = dot11_phy_type_erp;
    b->Phy.bHardwarePhyState = b->Phy.bSoftwarePhyState = TRUE;
    b->Phy.uMPDUMaxLength = 2346;
    b->Phy.TempType = dot11_temp_type_unknown;
    b->Phy.DiversitySupport = dot11_diversity_support_unknown;
    b->Phy.ERPAttributes.bShortPreambleOptionImplemented = TRUE;
    b->Phy.ERPAttributes.bShortSlotTimeOptionImplemented = TRUE;
    /* The backend caps JOIN/CONFIG_BSS at 0 dBm (1 mW). This initial
     * implementation exposes only that conservative power setting. */
    b->Phy.uNumberSupportedPowerLevels = 1;
    b->Phy.TxPowerLevels[0] = 1;
    b->Phy.uNumDataRateMappingEntries = RTL_NUMBER_OF(JwRates);
    for (i = 0; i < RTL_NUMBER_OF(JwRates); ++i) {
        b->Phy.DataRateMappingEntries[i].ucDataRateIndex = JwRates[i];
        b->Phy.DataRateMappingEntries[i].usDataRateValue = JwRates[i];
        b->Phy.SupportedDataRatesValue.ucSupportedTxDataRatesValue[i] = JwRates[i];
        b->Phy.SupportedDataRatesValue.ucSupportedRxDataRatesValue[i] = JwRates[i];
    }
    return NdisMSetMiniportAttributes(a->Miniport, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&b->Native);
}

void JwIndicate(JW_ADAPTER *a, NDIS_STATUS code, PVOID buffer, ULONG length, PVOID requestId)
{
    NDIS_STATUS_INDICATION indication;
    RtlZeroMemory(&indication, sizeof(indication));
    JwHeader(&indication.Header, NDIS_OBJECT_TYPE_STATUS_INDICATION,
        NDIS_STATUS_INDICATION_REVISION_1, NDIS_SIZEOF_STATUS_INDICATION_REVISION_1);
    indication.SourceHandle = a->Miniport;
    indication.PortNumber = NDIS_DEFAULT_PORT_NUMBER;
    indication.StatusCode = code;
    indication.RequestId = requestId;
    indication.StatusBuffer = buffer;
    indication.StatusBufferSize = length;
    NdisMIndicateStatusEx(a->Miniport, &indication);
}

void JwDisassociate(JW_ADAPTER *a, DOT11_ASSOC_STATUS reason)
{
    DOT11_DISASSOCIATION_PARAMETERS p;
    if (!a->Connected) return;
    a->Report[930] = reason;
    ++a->Report[931];
    RtlZeroMemory(&p, sizeof(p));
    JwHeader(&p.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_DISASSOCIATION_PARAMETERS_REVISION_1, sizeof(p));
    RtlCopyMemory(p.MacAddr, a->Bssid, 6); p.uReason = reason;
    a->Connected = FALSE; a->PairwiseKey = FALSE;
    RtlZeroMemory(a->GroupKeys, sizeof(a->GroupKeys));
    RtlZeroMemory(a->Reassembly, sizeof(a->Reassembly));
    JwIndicate(a, NDIS_STATUS_DOT11_DISASSOCIATION, &p, sizeof(p), NULL);
}
void JwPeerDisconnected(void *context, uint16_t reason)
{ JwDisassociate(context, DOT11_ASSOC_STATUS_PEER_DISASSOCIATED | reason); }

void JwQuality(JW_ADAPTER *a)
{
    struct { DOT11_LINK_QUALITY_PARAMETERS Parameters; DOT11_LINK_QUALITY_ENTRY Entry; } q;
    ULONGLONG now = JwNowMs(a);
    if (!a->Connected || now - a->LastQualityTime < 1000) return;
    RtlZeroMemory(&q, sizeof(q));
    JwHeader(&q.Parameters.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_LINK_QUALITY_PARAMETERS_REVISION_1, sizeof(q.Parameters));
    q.Parameters.uLinkQualityListOffset = (ULONG)((PUCHAR)&q.Entry - (PUCHAR)&q);
    q.Parameters.uLinkQualityListSize = sizeof(q.Entry);
    RtlCopyMemory(q.Entry.PeerMacAddr, a->Bssid, 6);
    if (a->HaveRssi) q.Entry.ucLinkQuality = (UCHAR)(a->LastRssi <= -100 ? 0 : a->LastRssi >= -50 ? 100 : 2 * (a->LastRssi + 100));
    JwIndicate(a, NDIS_STATUS_DOT11_LINK_QUALITY, &q, sizeof(q), NULL);
    a->LastQualityTime = now;
}

static void JwSendComplete(JW_ADAPTER *a, PNET_BUFFER_LIST nbl, NDIS_STATUS status, ULONG flags)
{ NET_BUFFER_LIST_NEXT_NBL(nbl) = NULL; NET_BUFFER_LIST_STATUS(nbl) = status; NdisMSendNetBufferListsComplete(a->Miniport, nbl, flags); }

void JwSendNetBufferLists(NDIS_HANDLE context, PNET_BUFFER_LIST chain, NDIS_PORT_NUMBER port, ULONG flags)
{
    JW_ADAPTER *a = context;
    ULONG completionFlags = (flags & NDIS_SEND_FLAGS_DISPATCH_LEVEL) ? NDIS_SEND_COMPLETE_FLAGS_DISPATCH_LEVEL : 0;
    while (chain) {
        PNET_BUFFER_LIST nbl = chain;
        PDOT11_EXTSTA_SEND_CONTEXT send;
        NDIS_STATUS status = NDIS_STATUS_SUCCESS;
        ULONG i;
        chain = NET_BUFFER_LIST_NEXT_NBL(chain); NET_BUFFER_LIST_NEXT_NBL(nbl) = NULL;
        send = NET_BUFFER_LIST_INFO(nbl, MediaSpecificInformation);
        if (port != NDIS_DEFAULT_PORT_NUMBER) status = NDIS_STATUS_INVALID_PORT;
        else if (!send || send->Header.Type != NDIS_OBJECT_TYPE_DEFAULT ||
            send->Header.Revision != DOT11_EXTSTA_SEND_CONTEXT_REVISION_1 ||
            send->Header.Size < sizeof(*send) || send->usExemptionActionType > DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE ||
            (send->uPhyId != 0 && send->uPhyId != DOT11_PHY_ID_ANY)) status = NDIS_STATUS_INVALID_DATA;
        else if (!NET_BUFFER_LIST_FIRST_NB(nbl)) status = NDIS_STATUS_INVALID_DATA;
        NdisAcquireSpinLock(&a->Lock);
        if (status == NDIS_STATUS_SUCCESS) {
            if (a->Paused) status = NDIS_STATUS_PAUSED;
            else if (a->Halting || a->Shutdown) status = NDIS_STATUS_CLOSING;
            else if (a->RadioFailed || !a->NicPower || a->PowerState != NdisDeviceStateD0) status = NDIS_STATUS_ADAPTER_NOT_READY;
        }
        if (status == NDIS_STATUS_SUCCESS) {
            for (i = 0; i < JW_TX_COUNT; ++i) if (a->Sends[i].State == JwSendFree) break;
            if (i == JW_TX_COUNT) status = NDIS_STATUS_RESOURCES;
            else {
                JW_SEND *s = &a->Sends[i];
                RtlZeroMemory(s, sizeof(*s));
                s->Nbl = nbl; s->Next = NET_BUFFER_LIST_FIRST_NB(nbl);
                s->Exemption = send->usExemptionActionType; s->Status = NDIS_STATUS_SUCCESS;
                s->SubmittedMs = JwNowMs(a);
                s->State = JwSendQueued; ++a->OutstandingSends;
            }
        }
        if (status != NDIS_STATUS_SUCCESS) ++a->TxErrors;
        NdisReleaseSpinLock(&a->Lock);
        if (status != NDIS_STATUS_SUCCESS) JwSendComplete(a, nbl, status, completionFlags);
    }
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
}

void JwCancelSend(NDIS_HANDLE context, PVOID cancelId)
{
    JW_ADAPTER *a = context;
    ULONG i;
    NdisAcquireSpinLock(&a->Lock);
    for (i = 0; i < JW_TX_COUNT; ++i) {
        JW_SEND *s = &a->Sends[i];
        if (s->State != JwSendFree && NDIS_GET_NET_BUFFER_LIST_CANCEL_ID(s->Nbl) == cancelId) s->Cancelled = TRUE;
    }
    NdisReleaseSpinLock(&a->Lock);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
}

void JwTransmitComplete(void *context, uintptr_t token, int result)
{
    JW_ADAPTER *a = context;
    JW_SEND *s = (JW_SEND *)token;
    PNET_BUFFER_LIST complete = NULL;
    NDIS_STATUS status = JwRadioStatus(result);
    if (token < (uintptr_t)a->Sends || token >= (uintptr_t)(a->Sends + JW_TX_COUNT) ||
        (token - (uintptr_t)a->Sends) % sizeof(*s)) return;
    NdisAcquireSpinLock(&a->Lock);
    if (s->State == JwSendHardware) {
        if (s->Cancelled || a->Paused || a->Halting) status = NDIS_STATUS_REQUEST_ABORTED;
        if (status == NDIS_STATUS_SUCCESS) {
            ++a->TxOk; a->TxBytes += NET_BUFFER_DATA_LENGTH(s->Next);
            ++a->TxPackets[s->DestinationClass];
            s->Next = NET_BUFFER_NEXT_NB(s->Next);
        } else ++a->TxErrors;
        if (status == NDIS_STATUS_SUCCESS && s->Next) s->State = JwSendQueued;
        else {
            complete = s->Nbl; RtlZeroMemory(s, sizeof(*s)); --a->OutstandingSends;
        }
    }
    NdisReleaseSpinLock(&a->Lock);
    if (complete) JwSendComplete(a, complete, status, 0);
}

void JwCompleteAllSends(JW_ADAPTER *a, NDIS_STATUS status)
{
    ULONG i;
    for (i = 0; i < JW_TX_COUNT; ++i) {
        PNET_BUFFER_LIST nbl = NULL;
        NdisAcquireSpinLock(&a->Lock);
        if (a->Sends[i].State != JwSendFree) {
            nbl = a->Sends[i].Nbl; RtlZeroMemory(&a->Sends[i], sizeof(a->Sends[i])); --a->OutstandingSends; ++a->TxErrors;
        }
        NdisReleaseSpinLock(&a->Lock);
        if (nbl) JwSendComplete(a, nbl, status, 0);
    }
}

void JwRunSends(JW_ADAPTER *a)
{
    ULONG i;
    for (i = 0; i < JW_TX_COUNT; ++i) {
        JW_SEND *s = &a->Sends[i];
        BOOLEAN abort;
        ULONG bytes;
        PUCHAR packet;
        int rc, encrypt;
        NdisAcquireSpinLock(&a->Lock);
        if (s->State != JwSendFree && JwNowMs(a) - s->SubmittedMs > 15000) {
            NdisReleaseSpinLock(&a->Lock);
            JwFatalRadio(a, NDIS_STATUS_FAILURE);
            return;
        }
        if (s->State != JwSendQueued) { NdisReleaseSpinLock(&a->Lock); continue; }
        abort = s->Cancelled || a->Paused || a->Halting || a->Shutdown || a->RadioFailed || !a->NicPower;
        s->State = JwSendHardware;
        NdisReleaseSpinLock(&a->Lock);
        if (abort) { JwTransmitComplete(a, (uintptr_t)s, RADIO_CANCELLED); continue; }
        bytes = NET_BUFFER_DATA_LENGTH(s->Next);
        if (bytes < 24 || bytes > 2346) { JwTransmitComplete(a, (uintptr_t)s, RADIO_BAD); continue; }
        packet = NdisGetDataBuffer(s->Next, bytes, a->SendBuffer, 1, 0);
        if (!packet) { JwTransmitComplete(a, (uintptr_t)s, RADIO_NO_SPACE); continue; }
        if (packet != a->SendBuffer) RtlCopyMemory(a->SendBuffer, packet, bytes);
        packet = a->SendBuffer;
        if ((packet[0] & 3) || ((packet[0] >> 2) & 3) == 1 ||
            (((packet[0] >> 2) & 3) == 2 && !a->Connected)) {
            JwTransmitComplete(a, (uintptr_t)s, RADIO_NOT_READY); continue;
        }
        encrypt = a->UnicastCipher == DOT11_CIPHER_ALGO_CCMP && s->Exemption != DOT11_EXEMPT_ALWAYS;
        if (s->Exemption == DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE && !a->PairwiseKey) encrypt = 0;
        if (encrypt && !a->PairwiseKey) { JwTransmitComplete(a, (uintptr_t)s, RADIO_NOT_READY); continue; }
        /* The stack supplies a whole MSDU. Do not silently reinterpret an
         * already fragmented or four-address frame as an unfragmented one. */
        if ((packet[22] & 15) || (packet[1] & 4) || (packet[1] & 3) == 3) {
            JwTransmitComplete(a, (uintptr_t)s, RADIO_UNSUPPORTED); continue;
        }
        const UCHAR *destination = (packet[1] & 1) ? packet + 16 : packet + 4;
        static const UCHAR broadcast[6] = {255,255,255,255,255,255};
        s->DestinationClass = JwMacEqual(destination, broadcast) ? 2 : (destination[0] & 1) ? 1 : 0;
        packet[1] &= (UCHAR)~0x38u; /* Retry/power-management/more-data are station-owned. */
        if (encrypt) packet[1] |= 0x40; else packet[1] &= (UCHAR)~0x40u;
        ++a->Sequence;
        packet[22] = (UCHAR)(a->Sequence << 4); packet[23] = (UCHAR)(a->Sequence >> 4);
        rc = wcnss_radio_send(a->Radio, packet, bytes, (uintptr_t)s, !encrypt);
        if (rc < 0) JwTransmitComplete(a, (uintptr_t)s, rc);
    }
}

void JwReturnNetBufferLists(NDIS_HANDLE context, PNET_BUFFER_LIST lists, ULONG flags)
{
    /* Every receive is indicated with RESOURCES. NDIS never transfers its
     * ownership back asynchronously; there is no deferred buffer to free. */
    UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(lists); UNREFERENCED_PARAMETER(flags);
}

static BOOLEAN JwGroupMatch(JW_ADAPTER *a, const UCHAR *address)
{
    ULONG i;
    for (i = 0; i < a->MulticastCount; ++i) if (JwMacEqual(address, a->Multicast[i])) return TRUE;
    return FALSE;
}

static USHORT JwEtherType(const UCHAR *frame, ULONG length, ULONG headerLength)
{
    const UCHAR *llc = frame + headerLength;
    if (length < headerLength + 8 || llc[0] != 0xaa || llc[1] != 0xaa || llc[2] != 3 ||
        llc[3] || llc[4] || (llc[5] != 0 && llc[5] != 0xf8)) return 0;
    return (USHORT)((llc[6] << 8) | llc[7]);
}

void JwReceive(void *context, const uint8_t *input, size_t count, uint8_t channel, int8_t rssi,
    uint8_t rate, int decrypted)
{
    JW_ADAPTER *a = context;
    const UCHAR *frame = input, *destination, *bssid;
    ULONG length = (ULONG)count, headerLength = 24, type, i, tid = 16;
    BOOLEAN group, broadcast, encrypted, exempt = FALSE;
    USHORT sequence, fragment, etherType;
    JW_REASSEMBLY *assembly;
    PNET_BUFFER nb;
    if (a->Paused || a->Halting || a->Shutdown || count < 24 || count > sizeof(a->ReceiveBuffer)) return;
    if ((frame[0] & 3) || channel < 1 || channel > 14) goto bad;
    for (i = 0; i < RTL_NUMBER_OF(JwRates); ++i) if (rate == JwRates[i]) break;
    if (i == RTL_NUMBER_OF(JwRates)) goto bad; /* No negotiated HT/VHT receive format. */
    type = (frame[0] >> 2) & 3;
    if (type != 0 && type != 2) return;
    if ((frame[1] & 3) == 3) headerLength += 6;
    if (type == 2 && (frame[0] & 0x80)) {
        if (length < headerLength + 2) goto bad;
        tid = frame[headerLength] & 15; headerLength += 2;
        /* A-MSDU and HT-Control require negotiated HT/WMM support. */
        if ((frame[headerLength - 2] & 0x80) || (frame[1] & 0x80)) goto bad;
    }
    if (length < headerLength) goto bad;
    destination = (frame[1] & 1) ? frame + 16 : frame + 4;
    bssid = (frame[1] & 1) ? frame + 4 : (frame[1] & 2) ? frame + 10 : frame + 16;
    group = (destination[0] & 1) != 0;
    broadcast = TRUE; for (i = 0; i < 6; ++i) if (destination[i] != 0xff) broadcast = FALSE;
    if (a->Connected && !JwMacEqual(bssid, a->Bssid)) return;
    if (!group && !JwMacEqual(destination, a->Mac)) return;
    if (type == 2) {
        if (!a->Connected) return;
        if (!group && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_DIRECTED_DATA)) return;
        if (broadcast && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_BROADCAST_DATA)) return;
        if (group && !broadcast && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_ALL_MULTICAST_DATA) &&
            (!(a->PacketFilter & NDIS_PACKET_TYPE_802_11_MULTICAST_DATA) || !JwGroupMatch(a, destination))) return;
    } else {
        if (!group && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_DIRECTED_MGMT)) return;
        if (broadcast && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_BROADCAST_MGMT)) return;
        if (group && !broadcast && !(a->PacketFilter & NDIS_PACKET_TYPE_802_11_ALL_MULTICAST_MGMT) &&
            (!(a->PacketFilter & NDIS_PACKET_TYPE_802_11_MULTICAST_MGMT) || !JwGroupMatch(a, destination))) return;
    }
    encrypted = (frame[1] & 0x40) != 0;
    if (encrypted && !decrypted) goto bad;
    sequence = (USHORT)((frame[22] | (frame[23] << 8)) >> 4);
    fragment = frame[22] & 15;
    assembly = &a->Reassembly[tid];
    if (type == 2) {
        if ((frame[1] & 8) && assembly->Seen && assembly->LastSequence == sequence) return;
        if (fragment || (frame[1] & 4)) {
            ULONGLONG now = JwNowMs(a);
            if (!fragment) {
                if (assembly->Active && assembly->Sequence == sequence && (frame[1] & 8)) return;
                assembly->Active = TRUE; assembly->Sequence = sequence; assembly->NextFragment = 1;
                assembly->HeaderLength = headerLength; assembly->Length = length;
                RtlCopyMemory(assembly->Source, frame + 10, 6);
                RtlCopyMemory(assembly->Frame, frame, length);
                assembly->LastTime = now; return;
            }
            if (!assembly->Active || assembly->Sequence != sequence || assembly->NextFragment != fragment ||
                assembly->HeaderLength != headerLength || !JwMacEqual(assembly->Source, frame + 10) ||
                now - assembly->LastTime > 1000 || length - headerLength > sizeof(assembly->Frame) - assembly->Length ||
                ((assembly->Frame[1] ^ frame[1]) & 0x43)) { assembly->Active = FALSE; goto bad; }
            RtlCopyMemory(assembly->Frame + assembly->Length, frame + headerLength, length - headerLength);
            assembly->Length += length - headerLength; ++assembly->NextFragment; assembly->LastTime = now;
            if (frame[1] & 4) return;
            frame = assembly->Frame; length = assembly->Length;
            assembly->Frame[1] &= (UCHAR)~4u; assembly->Frame[22] &= 0xf0;
            assembly->Active = FALSE;
        }
        etherType = JwEtherType(frame, length, headerLength);
        for (i = 0; i < a->ExemptionCount; ++i) {
            DOT11_PRIVACY_EXEMPTION *e = &a->Exemptions[i];
            /* NDIS stores this USHORT in network byte order. */
            USHORT ruleType = (USHORT)((e->usEtherType >> 8) | (e->usEtherType << 8));
            if (ruleType == etherType && ((group && (e->usExemptionPacketType & DOT11_EXEMPT_MULTICAST)) ||
                (!group && (e->usExemptionPacketType & DOT11_EXEMPT_UNICAST)))) {
                if (e->usExemptionActionType == DOT11_EXEMPT_ALWAYS) { if (encrypted) goto bad; exempt = TRUE; }
                else if (e->usExemptionActionType == DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE) {
                    if (!encrypted && a->PairwiseKey) goto bad;
                    exempt = !a->PairwiseKey;
                }
            }
        }
        if (!encrypted && a->ExcludeUnencrypted && !exempt) goto bad;
        assembly->Seen = TRUE; assembly->LastSequence = sequence;
    }
    if (length > sizeof(a->ReceiveBuffer)) goto bad;
    RtlCopyMemory(a->ReceiveBuffer, frame, length);
    RtlZeroMemory(&a->ReceiveContext, sizeof(a->ReceiveContext));
    JwHeader(&a->ReceiveContext.Header, NDIS_OBJECT_TYPE_DEFAULT, DOT11_EXTSTA_RECV_CONTEXT_REVISION_1, sizeof(a->ReceiveContext));
    a->ReceiveContext.uPhyId = 0;
    a->ReceiveContext.ucDataRate = rate;
    /* Receive OOB uses MHz; DOT11_BSS_ENTRY uses kHz. */
    a->ReceiveContext.uChCenterFrequency = JwFrequency(channel) / 1000u;
    a->ReceiveContext.usNumberOfMPDUsReceived = fragment + 1;
    a->ReceiveContext.lRSSI = rssi;
    if (rssi < 0) { a->LastRssi = rssi; a->HaveRssi = TRUE; }
    nb = NET_BUFFER_LIST_FIRST_NB(a->ReceiveNbl);
    NET_BUFFER_DATA_OFFSET(nb) = 0;
    NET_BUFFER_CURRENT_MDL(nb) = a->ReceiveMdl;
    NET_BUFFER_CURRENT_MDL_OFFSET(nb) = 0;
    NET_BUFFER_NEXT_NB(nb) = NULL;
    NET_BUFFER_DATA_LENGTH(nb) = length;
    NET_BUFFER_LIST_INFO(a->ReceiveNbl, MediaSpecificInformation) = &a->ReceiveContext;
    NET_BUFFER_LIST_NEXT_NBL(a->ReceiveNbl) = NULL;
    NET_BUFFER_LIST_STATUS(a->ReceiveNbl) = NDIS_STATUS_SUCCESS;
    ++a->RxOk; a->RxBytes += length;
    ++a->RxPackets[broadcast ? 2 : group ? 1 : 0];
    NdisMIndicateReceiveNetBufferLists(a->Miniport, a->ReceiveNbl, NDIS_DEFAULT_PORT_NUMBER, 1, NDIS_RECEIVE_FLAGS_RESOURCES);
    return;
bad:
    ++a->RxErrors;
}
