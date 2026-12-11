# Samsung Physical Keys

The HienoB Windows RT 8.1 ARM32 driver maps the Galaxy J2 Pro volume buttons to volume controls, Power to Windows power policy, and Home to the Windows key.

The test-signed ZIP includes the INF, catalog, driver, certificate, and installer. Windows must be running Project Mu firmware with the accompanying patch and must enumerate `ACPI\SAM2501` before the installer can bind to the device.

The driver and firmware components compiled. Button behavior and wake from sleep still need validation on the phone.
