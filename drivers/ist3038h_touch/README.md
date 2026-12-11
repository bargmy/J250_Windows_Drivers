# Imagis IST3038H Touchscreen

HienoB Windows RT 8.1 ARM32 HID driver for the Samsung Galaxy J2 Pro. The device binds to ACPI\IST3038 and reports native touch input. Version 1.5 adds an interrupt latch for quick taps and preserves contact through hold and drag.

## Install

Extract Imagis-IST3038H-Touchscreen-1.5.zip and run Install-Touchscreen.cmd as administrator with Windows test signing enabled. The ZIP contains the test-signed SYS, INF, catalog, and test certificate.

## Hardware

The driver uses the IST3038H at I2C address 0x50, with GPIO 10 for SDA, GPIO 11 for SCL, GPIO 65 for interrupt, and GPIO 91 for power. The panel resolution is 540 x 960.
