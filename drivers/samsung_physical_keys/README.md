# Samsung Physical Keys

Version 1.0.0.3 maps physical Home to the Windows key (Start), Power to keyboard Home for wake, and volume buttons to volume controls. Home and Power also request display activity once per press.

The test-signed ZIP includes the INF, catalog, driver, certificate, and installer. Windows must be running [Project Mu firmware with physical keys support](https://github.com/bargmy/kernel_samsung_msm8917_UEFI/commit/3aedb5fb918ba7f3b8b67f32e3b7060de367d1ff) and must enumerate `ACPI\SAM2501` before the installer can bind to the device.

The driver and firmware components compiled. Button behavior and wake from sleep still need validation on the phone.
