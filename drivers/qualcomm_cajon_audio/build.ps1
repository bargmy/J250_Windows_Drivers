param([string]$Output = (Join-Path $PSScriptRoot '../../Build/QualcommAudio'))

$ErrorActionPreference = 'Stop'
$clang = (Get-Command clang -CommandType Application).Source
$bin = Split-Path $clang
$toolchain = Split-Path $bin
$ddk = Join-Path $toolchain 'include/ddk'
$kernel = Join-Path $toolchain 'armv7-w64-mingw32/lib/libntoskrnl.a'
$target = (New-Item -ItemType Directory -Force $Output).FullName
$headers = (New-Item -ItemType Directory -Force (Join-Path $target 'headers')).FullName
$wdm = Get-Content -Raw (Join-Path $ddk 'wdm.h')
# Windows RT 8.1 uses the 0x28-byte ARM32 I/O stack layout.
$wdm = $wdm -replace '(?m)^#include <pshpack4\.h>(?=\r?\n#endif\r?\ntypedef struct _IO_STACK_LOCATION)', '#include <pshpack8.h>'
[IO.File]::WriteAllText((Join-Path $headers 'wdm.h'), $wdm)
$flags = @(
    '--target=armv7-w64-windows-gnu', '-std=c11', '-ffreestanding', '-fno-builtin',
    '-fno-stack-protector', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-missing-braces',
    '-D_WIN32_WINNT=0x0603', '-DNTDDI_VERSION=0x06030000', '-D_ARM_',
    '-isystem', $headers, '-isystem', $ddk, '-I', (Join-Path $PSScriptRoot '../samsung_physical_keys')
)
foreach ($source in 'J250fAudioTransport', 'q6_pcm', 'cajon_speaker', 'J250fWaveRt') {
    & $clang @flags -c "$PSScriptRoot/$source.c" -o "$target/$source.obj"
    if ($LASTEXITCODE) { throw "Compile failed for $source" }
}
& "$bin/llvm-dlltool.exe" -m arm -d "$PSScriptRoot/portcls.def" -l "$target/portcls.lib"
if ($LASTEXITCODE) { throw 'PortCls import library generation failed' }
& "$bin/ld.lld.exe" -flavor link /machine:arm /driver /subsystem:native,6.03 /entry:DriverEntry /nodefaultlib "/out:$target/J250fAudioTransport.sys" "$target/J250fAudioTransport.obj" "$target/q6_pcm.obj" "$target/cajon_speaker.obj" "$target/J250fWaveRt.obj" "$target/portcls.lib" $kernel
if ($LASTEXITCODE) { throw 'Driver link failed' }
Copy-Item "$PSScriptRoot/J250fAudioTransport.inf", "$PSScriptRoot/Install-J250fAudioTransport.cmd" $target
Write-Output "$target/J250fAudioTransport.sys"
