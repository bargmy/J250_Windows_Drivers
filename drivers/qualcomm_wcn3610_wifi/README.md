# Qualcomm WCN3610 Wi-Fi for Samsung J250F

Build 243 is an experimental NDIS 6.40 Native Wi-Fi miniport for Windows RT 8.1 ARM32. Wi-Fi connectivity and an SSH login were verified on one J250F running version 0.0.0.243. The adapter's saved disabled flag was cleared separately before installation.

## Connection changes

Build 243 uses the [Linux wcn36xx JOIN power field](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/ath/wcn36xx/smd.c) and passes the firmware JOIN response power into the pre-association and post-association configurations. This remains experimental on the J250F. Before association completes, report words 251 and 252 hold the returned power bytes. Later they hold configuration status. An unexpected firmware reply now records its message number.

The current source tracks each access point by BSSID across channel changes and ignores scan results older than five seconds when choosing a network. If three authentication requests receive no response, the driver waits one second after the last transmission, then requests teardown. Only confirmed cleanup permits a fresh scan and one retry for the same BSSID within the existing connection deadline. Explicit rejections and missing firmware replies do not trigger this retry.

The host tests simulate a channel change, a successful reconnect after lost replies, and an unanswered DELETE_BSS command.

## Requirements

Use a matching [Project Mu build](https://github.com/bargmy/kernel_samsung_msm8917_UEFI) with the HNBW0001 ACPI device, revision 7 live WCNSS handoff and calibrated radio. The driver supports 2.4 GHz channels 1 through 11 and open or WPA2-Personal CCMP networks.

## Installation

The [tested ZIP](Qualcomm-WCN3610-WiFi-243.zip) contains the test-signed SYS, catalog, INF and upgrade script. The target must already accept the development signature.

- For an existing J250F installation with adapter instance 0000 and a configured NetworkAddress, extract the ZIP, run Install-WiFi-243.cmd as administrator and restart Windows.
- For a first installation, install J250fWifi.inf through Device Manager, then run [Set-J250fWifiAddress.ps1](windows/ndis/Set-J250fWifiAddress.ps1) as administrator before restarting. The driver requires a unique unicast address. A missing address can produce Code 10.

## Development

Run from this directory with Python 3, Clang, LLD, the Windows 8.1 WDK and your own ARM32 RT 8.1 reference binaries.

```powershell
python tools/build_native.py --wdk "<Windows Kits/8.1>" --reference "<RT 8.1 ARM binaries>" --lld lld-link
python tools/test_host.py
```

The build produces an unsigned build/native/J250fWifi.sys and verifies imports against the reference binaries. The packaging inputs are in windows/ndis. The host suite runs 13 self-contained tests. Two additional tests require local stock/WCNSS_cfg.dat and stock/stock_mac_tlv.bin. The radio integration test uses emulated hardware.
