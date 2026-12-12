#requires -Version 4.0
#requires -RunAsAdministrator
<#
.SYNOPSIS
Set a persistent, unique MAC address for the installed J250F Native Wi-Fi adapter.
.DESCRIPTION
Run after installing the signed INF and before the first successful driver start.
The driver rejects a missing/invalid NetworkAddress before taking firmware ownership.
An existing valid address is preserved unless -Address is explicitly provided.
This script does not restart a device, edit the INF, or change signing settings.
#>
[CmdletBinding(SupportsShouldProcess=$true)]
param(
    [Parameter(Mandatory=$false)]
    [ValidatePattern('^[0-9A-Fa-f]{12}$')]
    [string]$Address
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0

function Test-NetworkAddress([string]$Value) {
    if ($Value -notmatch '^[0-9A-Fa-f]{12}$' -or $Value -eq '000000000000') {
        return $false
    }
    return (([Convert]::ToByte($Value.Substring(0, 2), 16) -band 1) -eq 0)
}

$enumPath = 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\HNBW0001'
if (-not (Test-Path -LiteralPath $enumPath)) {
    throw 'ACPI\HNBW0001 is absent. Boot the matching patched UEFI and install the signed INF first.'
}
$candidates = @()
foreach ($instance in Get-ChildItem -LiteralPath $enumPath) {
    $properties = Get-ItemProperty -LiteralPath $instance.PSPath
    if ($null -eq $properties.PSObject.Properties['Service'] -or
        $properties.Service -ne 'J250fWifi' -or
        $null -eq $properties.PSObject.Properties['Driver']) {
        continue
    }
    # Accept only the Net class instance recorded by this exact PnP device.
    $driver = [string]$properties.Driver
    if ($driver -notmatch '^\{4d36e972-e325-11ce-bfc1-08002be10318\}\\[0-9]{4}$') {
        throw 'The installed device has an unexpected network class registry path.'
    }
    $candidates += ('HKLM:\SYSTEM\CurrentControlSet\Control\Class\' + $driver)
}
if ($candidates.Count -ne 1) {
    throw ('Expected one installed J250fWifi device; found ' + $candidates.Count + '. Install the signed INF and inspect Device Manager.')
}
$classPath = $candidates[0]
$settings = Get-ItemProperty -LiteralPath $classPath
$existing = $null
if ($null -ne $settings.PSObject.Properties['NetworkAddress']) {
    $existing = [string]$settings.NetworkAddress
}
if (-not $PSBoundParameters.ContainsKey('Address')) {
    if ($existing) {
        if (-not (Test-NetworkAddress $existing)) {
            throw 'The existing NetworkAddress is invalid. Supply a valid 12-hex-digit unicast address with -Address.'
        }
        Write-Output ('Preserved existing NetworkAddress: ' + $existing.ToUpperInvariant())
        return
    }
    $bytes = New-Object byte[] 6
    $rng = [System.Security.Cryptography.RandomNumberGenerator]::Create()
    try { $rng.GetBytes($bytes) } finally { $rng.Dispose() }
    $bytes[0] = [byte](($bytes[0] -band 252) -bor 2)
    $Address = ([BitConverter]::ToString($bytes)).Replace('-', '')
}
if (-not (Test-NetworkAddress $Address)) {
    throw 'NetworkAddress must be nonzero and unicast. The first octet must have its low bit clear.'
}
$Address = $Address.ToUpperInvariant()
if ($PSCmdlet.ShouldProcess('Installed ACPI\HNBW0001 adapter', ('Set persistent NetworkAddress to ' + $Address))) {
    New-ItemProperty -LiteralPath $classPath -Name NetworkAddress -PropertyType String -Value $Address -Force | Out-Null
    $readback = (Get-ItemProperty -LiteralPath $classPath -Name NetworkAddress).NetworkAddress
    if ($readback -ne $Address) { throw 'NetworkAddress readback did not match.' }
    Write-Output ('Saved NetworkAddress: ' + $Address)
    Write-Output 'Cold power off and boot the matching UEFI before testing Wi-Fi. Do not run an older Wi-Fi diagnostic in that boot.'
}
