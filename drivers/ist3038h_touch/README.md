# Imagis IST3038H Standalone Touch Driver (`ACPI\IST3038`)

Standalone Windows RT 8.1 ARM32 WDM HID minidriver (`HidRegisterMinidriver`) for the Samsung Galaxy J2 Pro (`SM-J250F`).
It accesses MSM8917 TLMM MMIO (`0x01000000`) directly so no separate `tlmm_gpio` or `qup_i2c` driver is required.

## Hardware Mapping
- **I²C3 (bit-banged):** TLMM GPIO 10 (SDA), GPIO 11 (SCL), 7-bit address `0x50`
- **Interrupt:** TLMM GPIO 65 (active-low)
- **Power:** TLMM GPIO 91 (active-high)
- **Panel resolution:** 540 × 960

## Building (Windows Driver Kit 8.1 / 10, ARM)
Compile `ist3038h_touch.c` for `ARM` (`NTarm`) linking against `hidclass.lib` and `ntoskrnl.lib`, then test-sign `ist3038h_touch.sys` and `ist3038h_touch.cat`.

## Installing
Enable test-signing (`bcdedit /set testsigning on`) and inject into the WIM/image with:
```bat
dism /Image:<mount_or_wim> /Add-Driver /Driver:ist3038h_touch.inf /ForceUnsigned
```
