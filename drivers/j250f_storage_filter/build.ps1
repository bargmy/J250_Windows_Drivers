param([string]$Output = "build", [switch]$Trace, [switch]$UpdateOS)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$source = $root
$core = Join-Path $source 'core'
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
# Windows RT 8.1 IofCallDriver uses a 0x28-byte IO_STACK_LOCATION. MinGW
# applies x86 packing here on ARM too, which produces a 0x24-byte struct.
$wdm = $wdm -replace '(?m)^#include <pshpack4\.h>(?=\r?\n#endif\r?\ntypedef struct _IO_STACK_LOCATION)', '#include <pshpack8.h>'
[IO.File]::WriteAllText((Join-Path $headerDirectory 'wdm.h'), $wdm)
$flags = @(
    '--target=armv7-w64-windows-gnu', '-std=c11', '-ffreestanding', '-fno-builtin',
    '-fno-stack-protector', '-O2', '-Wall', '-Wextra', '-Werror',
    '-D_WIN32_WINNT=0x0603', '-DNTDDI_VERSION=0x06030000', '-D_ARM_',
    '-isystem', $headerDirectory, '-isystem', $ddk, '-I', $source
)
if ($Trace) { $flags += '-DJ250F_FILTER_TRACE=1' }
if ($UpdateOS) { $flags += '-DJ250F_UPDATE_OS=1' }
& $clang @flags -c "$source/J250fStorageFilter.c" -o "$target/storage-filter.obj"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $clang @flags -c "$core/j250f_storage_view.c" -o "$target/storage-view.obj"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$linkArgs = @(
    '-flavor', 'link', '/machine:arm', '/driver', '/subsystem:native,6.03',
    '/entry:DriverEntry', '/nodefaultlib', "/out:$target/J250fStorageFilter.sys",
    "$target/storage-filter.obj", "$target/storage-view.obj", $kernel
)
& $linker @linkArgs
if ($LASTEXITCODE) { exit $LASTEXITCODE }
Write-Output "$target/J250fStorageFilter.sys"
