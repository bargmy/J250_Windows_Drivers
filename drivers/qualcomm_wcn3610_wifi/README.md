# Qualcomm WCN3610 Wi-Fi for Samsung J250F

Build 241 is an experimental NDIS 6.40 Native Wi-Fi miniport for Windows RT 8.1 ARM32. On the J250F it scanned, joined a WPA2-Personal network and passed an internet ping. This tests one device and network. Reconnection after restart still needs testing.

## Requirements

Use a matching [Project Mu build](https://github.com/bargmy/kernel_samsung_msm8917_UEFI) with the HNBW0001 ACPI device, revision 7 live WCNSS handoff and calibrated radio. The driver supports 2.4 GHz channels 1 through 11 and open or WPA2-Personal CCMP networks.

## Installation

The [tested ZIP](Qualcomm-WCN3610-WiFi-241.zip) contains the test-signed SYS, catalog, INF and upgrade script. The target must already accept the development signature.

- For an existing J250F installation with adapter instance 0000 and a configured NetworkAddress, extract the ZIP, run Install-WiFi-241.cmd as administrator and restart Windows.
- For a first installation, install J250fWifi.inf through Device Manager, then run [Set-J250fWifiAddress.ps1](windows/ndis/Set-J250fWifiAddress.ps1) as administrator before restarting. The driver requires a unique unicast address. A missing address can produce Code 10.

## Development

The signed package and radio diagnostics identify build 241. The miniport initialization log and NDIS minor version still show 240 in this build. Use the installed INF version 0.0.0.241 to identify it.

Build 241 sends a null data frame after 20 seconds without outgoing traffic and clears stale scan results after peer loss. It updates the BSS and local station separately. It allows up to three requests per authentication or association step when a reply goes missing. Explicit rejections end the attempt.

Run from this directory with Python 3, Clang, LLD, the Windows 8.1 WDK and your own ARM32 RT 8.1 reference binaries.

```powershell
python tools/build_native.py --wdk "<Windows Kits/8.1>" --reference "<RT 8.1 ARM binaries>" --lld lld-link
python tools/test_host.py
```

The build produces an unsigned build/native/J250fWifi.sys and verifies imports against the reference binaries. The packaging inputs are in windows/ndis. The host suite runs 13 self-contained tests. Two additional tests require local stock/WCNSS_cfg.dat and stock/stock_mac_tlv.bin. The radio integration test uses emulated hardware.
