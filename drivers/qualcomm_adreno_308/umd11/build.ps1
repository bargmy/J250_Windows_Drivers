param(
    [Parameter(Mandatory=$true)][string]$Wdk,
    [string]$Sdk='',
    [string]$Clang='clang',
    [string]$Linker='lld-link',
    [string]$Python='python',
    [string]$Out='',
    [switch]$DriverOnly,
    [switch]$ScratchFixture
)
$ErrorActionPreference='Stop'
if (!$Out) { $Out=Join-Path $PSScriptRoot 'build' }
$buildArgs=@((Join-Path $PSScriptRoot 'tools/build_umd11.py'),
    '--wdk',$Wdk,'--clang',$Clang,'--lld',$Linker,'--out',$Out)
if ($Sdk) { $buildArgs+=@('--sdk',$Sdk) }
if (!$DriverOnly) { $buildArgs+='--fixtures' }
if ($ScratchFixture) { $buildArgs+='--scratch-fixture' }
& $Python @buildArgs
if ($LASTEXITCODE) { throw 'ARM UMD build failed; see compiler/linker output above.' }
