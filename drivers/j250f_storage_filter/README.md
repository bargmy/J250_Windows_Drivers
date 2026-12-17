# Samsung J250F eMMC storage filter

Windows RT 8.1 ARM32 boot storage driver for the J250F Project Mu port. This is the writable overlay-esp-write revision. A rebuild matched the archived driver's .text, .rdata and .reloc sections byte for byte.

**Device-specific boot component.** This filter expects a 30,777,344-sector eMMC with 512-byte sectors and matching partition identities. A mismatched driver or firmware layout can prevent Windows from booting. Writes within the mapped volumes change real data on the phone.

## Disk mapping

| Windows volume | Physical partition | Physical start LBA | Virtual start LBA | Sectors |
| --- | --- | ---: | ---: | ---: |
| EFI system | p46 cache | 7503872 | 2048 | 409600 |
| Microsoft basic data | p48 userdata | 8036352 | 411648 | 22740952 |

The core validates both GPT copies and synthesizes the Windows partition table in memory. It rejects writes to synthetic metadata and requests that cross a partition boundary. The filter uses j250f_view_translate_write for volume writes and forwards cache flushes. The legacy j250f_view_write function reports the metadata view as read-only.

The boot firmware and Windows must present matching disk and partition identities. The filter runs below disk.sys and also handles the SDHost and SCSIAdapter stacks. It rejects device usage notifications for paging, hibernation and crash dumps. This source package does not change boot settings or install a driver.

## Build

Run in this directory with PowerShell and LLVM-MinGW on PATH. The toolchain must include clang, ld.lld, MinGW DDK headers and the ARMv7 ntoskrnl import library.

```powershell
.\build.ps1
```

The unsigned output is build/J250fStorageFilter.sys. The script adjusts a local copy of wdm.h for the 0x28-byte ARM32 IO_STACK_LOCATION. The filter checks the expected IRP and stack offsets at compile time. The default build leaves firmware-specific tracing disabled.

For **WP8.1 UpdateOS only**, use `.\build.ps1 -UpdateOS -Output build/update`.
This variant requires the WP signatures on p46, p45 and p48, rejects RT
fallback, and leaves Data free of open DPP/MMOS image handles for ResetApp.
Keep the regular image-enabled filter in MainOS. The WP view maps EFIESP,
MainOS and Data at virtual LBAs 131072, 442368 and 5373952 respectively,
with lengths 131072, 4925792 and 16777216 sectors. The two-volume table
above describes the RT view only.

Compile `tests/update_os.c` with `core/j250f_storage_view.c`, `-I core`
and `-DJ250F_UPDATE_OS=1`. Pass a local 69-sector fixture as described
in the test header. The test only reads the fixture.

## Host regression test

```powershell
clang -std=c11 -Wall -Wextra -Werror -I core tests/j250f_storage_view_test.c core/j250f_storage_view.c -o build/storage-test.exe
.\build\storage-test.exe <gpt-directory> <sample-directory>
```

Replace the placeholders with local paths. The first directory holds primary-header.before.bin, primary-entries.before.bin, backup-header.before.bin and backup-entries.before.bin. The second holds the six 4096-byte cache and userdata reference files listed in the test. These private device fixtures are excluded. The test reads files only and checks mirrored GPT validation, read mapping and write boundaries.

## License

The filter and storage core use GPL-2.0-only. See COPYING.
