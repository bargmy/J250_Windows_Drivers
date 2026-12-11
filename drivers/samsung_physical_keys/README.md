# Samsung Physical Keys

The HienoB Windows RT 8.1 ARM32 driver maps the Galaxy J2 Pro volume buttons to volume controls, Power to Windows power policy, and Home to the Windows key.

The test-signed ZIP includes the INF, catalog, driver, certificate, and installer. Windows must be running [Project Mu firmware with physical keys support](https://github.com/bargmy/kernel_samsung_msm8917_UEFI/commit/3aedb5fb918ba7f3b8b67f32e3b7060de367d1ff) and must enumerate `ACPI\SAM2501` before the installer can bind to the device.

The driver and firmware components compiled. Button behavior and wake from sleep still need validation on the phone.
