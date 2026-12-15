# J250F Windows Phone 8.1 driver sources

Use the matching wp8.1 UEFI branch. The Windows RT packages and binaries inherited from main are historical. Rebuild from source for WP. The instructions below assume PowerShell from the repository root, LLVM-MinGW on PATH and an ARM Windows 8.1 WDK for display and battery.

* [Adreno 308 graphics](drivers/qualcomm_adreno_308/wp81/README.md) uses native 540x960 with experimental hardware-accelerated Direct3D. Use matching native UI resources and touch coordinates. The display-only command below does not build the rendering driver.
* The SAM2501 keypad maps Home to Windows, plus power and volume. The IST3038H driver handles Recents as Search and Back as Back. Verify capacitive key order on hardware.
* The storage filter requires this port's partition layout and Data volume GUID. DPP and MMOS seed images are separate device files. Review J250fImages.h before deployment.
* Wi-Fi uses the existing WCN3610 build 243. Boot 142 reached firmware stage 56 with the battery driver disabled. Windows scanning remains unconfirmed.
* **Keep J250Battery disabled.** Boots 139 and 140 hit PANIC_STACK_SWITCH. Boot 141 reached MobileUI after disabling this driver. The exact cause is unresolved. The battery build is for investigation only.

~~~powershell
./drivers/j250f_storage_filter/build.ps1 -Output Build/Storage
./drivers/ist3038h_touch/build-wp81.ps1 -Output Build/Touch
./drivers/samsung_physical_keys/wp81/build-wp81.ps1 -Output Build/Keys
python drivers/qualcomm_adreno_308/project/windows/tools/build_arm.py --wdk "$env:WDK81" --clang clang --lld lld-link.exe --out Build/Display
./drivers/j250f_battery/build.ps1 -Wdk $env:WDK81
~~~

## Original Windows RT notes

# J250_Windows_Drivers
ARM32 based Windows drivers for Samsung Galaxy J2 Pro 2018 ( Booted windows through Project Mu )

# Status

- WIFI = WORKING
- Touchscreen = WORKING
- Audio = WORKING, **GLITCHY**
- EMMC FILTERER = WORKING
- PHYSICAL BUTTONS = WORKING
- [Qualcomm Adreno 308 GPU](drivers/qualcomm_adreno_308/) = **INCOMPLETE. Hardware acceleration does not work yet.**
- other drivers are not implemented yet
