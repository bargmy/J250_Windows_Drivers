# Run against a mounted offline J250F WP8.1 SYSTEM hive, with UFN0
# already enumerated once. Never modify the PC's active control set.
[CmdletBinding(SupportsShouldProcess)]
param(
    [Parameter(Mandatory)][ValidatePattern('^[a-zA-Z0-9_-]+$')][string]$Mount,
    [switch]$Restore
)
$ErrorActionPreference = 'Stop'
if ($Mount -eq 'SYSTEM') { throw 'Use an offline SYSTEM hive' }
$root = "Registry::HKEY_LOCAL_MACHINE\$Mount"
$current = (Get-ItemProperty -LiteralPath "$root\Select" -Name Current).Current
$device = '{0}\ControlSet{1:D3}\Enum\ACPI\QCOM01C0\0' -f $root,$current
$node = Get-ItemProperty -LiteralPath $device
if ($node.Service -ne 'usbfnchipidea' -or $node.LowerFilters) {
    throw 'Expected an unfiltered ChipIdea USB function controller'
}
$path = "$device\Device Parameters"
$name = 'SoftwareOnlyDriver'
$key = Get-Item -LiteralPath $path
if ($key.GetValueNames() -contains $name) {
    if ($key.GetValueKind($name) -ne 'DWord' -or $key.GetValue($name) -ne 1) {
        throw 'Unexpected policy; refusing to overwrite'
    }
    if ($Restore) { Remove-ItemProperty -LiteralPath $path -Name $name }
} elseif (!$Restore) {
    # UsbFnClx selects IdleCannotWakeFromS0 instead of requesting D3 wake.
    New-ItemProperty -LiteralPath $path -Name $name -PropertyType DWord -Value 1
}
