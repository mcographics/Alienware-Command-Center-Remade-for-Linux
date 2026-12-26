# SPDX-License-Identifier: GPL-2.0-only
param([switch]$Once, [switch]$Inventory)
$ErrorActionPreference = 'Stop'
if ($Inventory) {
    Get-CimInstance Win32_BaseBoard | Select-Object Manufacturer,Product
    Get-CimInstance Win32_BIOS | Select-Object SMBIOSBIOSVersion
    Get-AppxPackage '*Alienware*' | Select-Object Name,Version
    Get-ItemProperty 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*' -ErrorAction SilentlyContinue |
        Where-Object DisplayName -match 'Alienware|AWCC' | Select-Object DisplayName,DisplayVersion
    Get-Service | Where-Object DisplayName -match 'Alienware|AWCC|Thermal|Fan'
    Get-CimInstance Win32_Fan | Select-Object Name,Status
    return
}
if (-not ('Nvme' -as [type])) { Add-Type -Path "$PSScriptRoot/Nvme.cs" }

function Read-Drive($disk) {
    $row = [ordered]@{
        Disk=$disk.Number; Manufacturer=$disk.Manufacturer; Model=$disk.FriendlyName
        CompositeC=$null; ControllerC=$null; NandC=$null; SensorsC=[ordered]@{}
        WarningC=$null; CriticalC=$null; CriticalWarning=$null; PercentUsed=$null
        Throttling=$null; Health=[string]$disk.HealthStatus; Available=$false
        IdentifyError=$null; SmartError=$null
    }
    try {
        $id = [Nvme]::Query($disk.Number,$true)
        if ([Nvme]::Model($id)) { $row.Model = [Nvme]::Model($id) }
        $row.WarningC = [Nvme]::Celsius($id,266)
        $row.CriticalC = [Nvme]::Celsius($id,268)
    } catch { $row.IdentifyError = $_.Exception.Message }
    try {
        $log = [Nvme]::Query($disk.Number,$false)
        $row.CompositeC = [Nvme]::Celsius($log,1)
        $row.CriticalWarning = $log[0]
        $row.PercentUsed = $log[5]
        for ($i=1; $i -le 8; $i++) {
            $row.SensorsC["Sensor $i"] = [Nvme]::Celsius($log,(198 + 2*$i))
        }
        $row.Available = $null -ne $row.CompositeC -or @($row.SensorsC.Values | Where-Object { $null -ne $_ }).Count -gt 0
    } catch { $row.SmartError = $_.Exception.Message }
    [pscustomobject]$row
}

do {
    $drives = @(Get-Disk | Where-Object BusType -eq 'NVMe' | ForEach-Object { Read-Drive $_ })
    $temps = foreach ($drive in $drives) { $drive.CompositeC; $drive.SensorsC.Values }
    [pscustomobject]@{
        Time = [DateTimeOffset]::Now.ToString('o')
        Drives = $drives
        'NVMe Maximum Temperature' = ($temps | Measure-Object -Maximum).Maximum
    } | ConvertTo-Json -Depth 5 -Compress
    if (!$Once) { Start-Sleep -Seconds 2 }
} until ($Once)
