# Run in a clean PowerShell process. No device access.
$ErrorActionPreference = "Stop"
Add-Type -Path "$PSScriptRoot/../windows/Nvme.cs"
$data = [byte[]]::new(512)
$data[200] = 79
$data[201] = 1
if ([Nvme]::Celsius($data,200) -ne 61.85 -or $null -ne [Nvme]::Celsius($data,1)) {
    throw 'Invalid temperature decoding'
}
function Get-Disk { }
$result = & "$PSScriptRoot/../windows/Monitor.ps1" -Once | ConvertFrom-Json
if ($null -ne $result.'NVMe Maximum Temperature' -or $result.Drives.Count) {
    throw 'Expected no sensors'
}
