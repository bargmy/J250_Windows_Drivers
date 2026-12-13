param(
    [Parameter(Mandatory=$true)][string]$Wdk,
    [string]$Sdk='',
    [string]$Clang='clang',
    [string]$Linker='lld-link',
    [string]$Python='python',
    [string]$Out=''
)
$ErrorActionPreference='Stop'
if (!$Out) { $Out=Join-Path $PSScriptRoot 'build-vsync' }
$buildArgs=@((Join-Path $PSScriptRoot 'tools/build_umd11.py'),
    '--wdk',$Wdk,'--clang',$Clang,'--lld',$Linker,'--out',$Out,'--vsync-only')
if ($Sdk) { $buildArgs+=@('--sdk',$Sdk) }
& $Python @buildArgs
if ($LASTEXITCODE) { throw 'ARM vsync diagnostic build failed.' }
