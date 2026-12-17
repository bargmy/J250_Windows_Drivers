param([Parameter(Mandatory=$true)][string]$Wdk, [string]$Linker='lld-link.exe', [string]$Output='Build/J250Battery')
$ErrorActionPreference='Stop'
$out=$Output
$null=New-Item -ItemType Directory -Force $out
$lib="$wdk\Lib\winv6.3\km\arm"
New-Item -ItemType Directory -Force "$out\compat" | Out-Null
(Get-Content "$wdk\Include\km\crt\intrin.h") | Where-Object {$_ -notmatch "arm_neon.h|__ldrexd\("} | Set-Content -Encoding Ascii "$out\compat\intrin.h"
clang --target=armv7-pc-windows-msvc -mfpu=none -isystem "$out\compat" -fms-compatibility-version=18 -std=c11 -ffreestanding -funwind-tables -fstack-protector-strong -Oz -Wall -Werror -Wno-pragma-pack -D_ARM_ -DNTDDI_VERSION=0x06030000 -D_WIN32_WINNT=0x0603 -isystem "$wdk\Include\km" -isystem "$wdk\Include\shared" -isystem "$wdk\Include\km\crt" -c "$PSScriptRoot\J250Battery.c" -o "$out\battery.obj"
if($LASTEXITCODE){exit 1}
& $Linker /machine:arm /driver /merge:INIT=.text /subsystem:native,6.3 /osversion:6.3 /entry:GsDriverEntry /nodefaultlib /dynamicbase /nxcompat /release "/out:$out\J250Battery.sys" "$out\battery.obj" "$lib\ntoskrnl.lib" "$lib\hal.lib" "$lib\battc.lib" "$lib\bufferoverflowfastfailk.lib"
exit $LASTEXITCODE
