param([string]$Output = "Build/WpPeripherals")

$ErrorActionPreference = 'Stop'
$source = $PSScriptRoot
$clang = (Get-Command clang -CommandType Application).Source
$llvm = Split-Path -Parent (Split-Path -Parent $clang)
$linker = Join-Path (Split-Path -Parent $clang) 'ld.lld.exe'
$ddk = Join-Path $llvm 'include/ddk'
$kernel = Join-Path $llvm 'armv7-w64-mingw32/lib/libntoskrnl.a'
$null = New-Item -ItemType Directory -Force $Output
$target = (Resolve-Path $Output).Path
$headerDirectory = Join-Path $target 'arm32-headers'
$null = New-Item -ItemType Directory -Force $headerDirectory
$wdm = Get-Content -Raw (Join-Path $ddk 'wdm.h')
# Keep the ARM IO stack layout consistent with the Windows RT 8.1 ABI.
$wdm = $wdm -replace '(?m)^#include <pshpack4\.h>(?=\r?\n#endif\r?\ntypedef struct _IO_STACK_LOCATION)', '#include <pshpack8.h>'
[IO.File]::WriteAllText((Join-Path $headerDirectory 'wdm.h'), $wdm)
foreach ($lib in 'hidclass') {
    & llvm-dlltool -m arm -d "$source/$lib.def" -l "$target/$lib.lib"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
$flags = @(
    '--target=armv7-w64-windows-gnu', '-std=c11', '-ffreestanding', '-fno-builtin',
    '-fno-stack-protector', '-Oz', '-Wall', '-Wextra', '-Werror',
    '-D_WIN32_WINNT=0x0603', '-DNTDDI_VERSION=0x06030000', '-D_ARM_',
    '-I', $source, '-isystem', $headerDirectory, '-isystem', $ddk
)
& $clang @flags -c (Join-Path $source 'J250Keys.c') -o (Join-Path $target 'keys.obj')
if ($LASTEXITCODE) { exit $LASTEXITCODE }

$linkArgs = @(
    '-flavor', 'link', '/machine:arm', '/driver', '/subsystem:native,6.03',
    '/entry:DriverEntry', '/nodefaultlib', '/merge:.rdata=.text', "/out:$target/J250Keys.sys",
    "$target/keys.obj", "$target/hidclass.lib", $kernel
)
& $linker @linkArgs
if ($LASTEXITCODE) { exit $LASTEXITCODE }
Write-Output "$target/J250Keys.sys"
