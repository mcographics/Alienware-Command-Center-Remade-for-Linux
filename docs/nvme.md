# NVMe monitoring on the Aurora R6

The community Linux dashboard lists drive temperatures, PCI addresses, composite limits and **NVMe Maximum Temperature** under Storage & sensors. The maximum includes numbered channels. Sensor numbers alone do not identify NAND or controller locations. Linux hwmon max is a configurable threshold and crit is the reported critical limit. Neither establishes current throttling.

## Optional case cooling

Only the existing aurora-r6.service writes through the R6 driver. Firmware Auto stays automatic. With the updated daemon installed, a root-owned /etc/aurora-r6-nvme.json enables storage floors on controlled profiles. Missing configuration preserves existing behavior. Example for front intake and top exhaust in that order

```json
{"fans":["max","max"],"hysteresis":2,"steps":[40,45,50,60,65,66,67]}
```

On this R6 the tuned configuration above produces curve floors of 45% below 50 °C, 60% from 50 °C, 75% from 60 °C and 100% from 65 °C on rising temperatures. Higher hardware demand takes priority. At 58.85 °C the measured front/top speeds fell from 1932/2034 to 1211/1267 RPM.

Each entry accepts `off`, `max`, an address like `0000:02:00.0` for the hottest channel at that PCI slot, or `0000:02:00.0/temp1` for composite only. temp2 is Sensor 1. Assignments follow slots across replacements. Review after PCI changes. Selection is by file, with no GUI editor.

Steps in °C correspond to 30, 40, 50, 65, 80, 90 and 100 percent, with 25 below the first step. The daemon shifts the entire curve earlier if a lower positive max or crit requires it. It never shifts later. These are reported limits, without a vendor-specific database. Each two-second sample can increase immediately or drop one step after hysteresis. The driver supports 45/50/60/75/100 in manual modes and 45/60/75/100 on curves. Demands round upward. For curves the daemon lowers only the required CPU and case trip points, preserving higher demands and kernel hysteresis. If both readings are too cold to enforce the floor it requests full cooling. A configured GPU curve contributes its verified target to both fans. An unavailable assigned GPU, missing monitored channel, alarm, invalid reading or failed duty check triggers firmware fallback. Reselect a profile after resolving a fault. Resume invalidates the polling deadline. The daemon rescans for new controllers. Removal of a previously seen sensor requires service restart after inspection.

## Quiet baseline for Adaptive Auto and Curve

The optional `automatic_steps` object assigns a separate set of rising thresholds to a PCI slot in **Adaptive Auto** and **Curve**. Manual, Fixed and unlisted slots continue to use `steps`. Each channel tracks its own cooldown. The highest demand assigned to a fan wins.

This example is specific to the WD_BLACK AN1500 at `0000:02:00.0` on the tested R6. Check the drive, slot and temperature limits before reusing it. The slot assignment persists if you replace the drive.

```json
{
  "system": true,
  "fans": ["max", "max"],
  "hysteresis": 2,
  "steps": [40, 45, 50, 60, 65, 66, 67],
  "automatic_steps": {"0000:02:00.0": [40, 45, 63, 64, 65, 66, 67]}
}
```

| Rising drive temperature | Adaptive Auto minimum | Curve minimum |
|---|---|---|
| Below 63°C | 45% | 45% |
| 63°C | 50% | 60% |
| 64°C | 75% | 75% |
| 65°C and above | 100% | 100% |

After the drive has raised fan speed, the example lets the fans return to 45% at 61°C or below, once the cooldown steps have cleared and no other sensor requires more airflow. The last three thresholds must match `steps` to preserve the full-speed response. Hardware limits still shift the thresholds earlier. Removing `automatic_steps` and restarting the service restores the shared thresholds.

## Deployment and rollback

Install the matching services using the [hardware setup procedure](../README.md#3-enable-chassis-control-on-a-matching-r6). Before changing an existing installation, choose Restore Auto and back up the current configuration, mode file and both service scripts. Save the example as /etc/aurora-r6-nvme.json owned by root, mode 0644. Restart aurora-r6.service and reselect Auto Curve. Check the service status, readings and actual fan RPM. To disable optional floors, select Restore Auto, restore your previous JSON or remove the new configuration and restart the service. Never run a second chassis controller.

## Windows

Run `windows/Monitor.ps1 -Inventory` on Windows to inspect hardware, AWCC packages and services. Run with `-Once` for one JSON sample or without parameters for continuous polling until Ctrl+C. The reader uses Get-Disk and [Microsoft's protocol queries](https://learn.microsoft.com/en-us/windows/win32/fileio/working-with-nvme-devices) for Identify Controller and SMART log 02h. Null means unavailable. RAID, VMD or bridge drivers can hide devices or reject queries. The script makes no persistent changes. [Dell's AWCC guide](https://www.dell.com/support/kbdoc/en-us/000179513/alienware-command-center-quick-guide) describes thermal controls. No supported external sensor registration or fan arbitration interface was verified here. Windows monitoring is read-only, without AWCC injection, startup service or fan writes.

## Validation on 07HV66, BIOS 1.0.23

Independent UDisks SMART refreshes matched hwmon on WD_BLACK AN1500 (336 K composite and Sensor 1) and Samsung SSD 970 EVO Plus 500GB (317 K composite and Sensor 1, 323 K Sensor 2). Sequential WD samples sometimes differed by 1 K. SMART warning/critical were 343/343 K and 358/358 K respectively. Samsung reported 98 percent used with zero media errors.

After simulation, a one-shot policy calculation using 61.85 °C WD and 43.85 °C Samsung maximums requested 80 percent for both. Through the installed daemon the temporary curve raised front/top PWM from 115/115 to 255/255 and RPM from 930/987 to 1943/2052. Restoring the saved curve returned PWM to 115/115 and RPM to 978/1050. After installation and service restart, the running daemon measured a 62.85 °C maximum. Front and top rose from 913/962 to 1948/2062 RPM. Three samples confirmed full duty with the original profile retained and GPU on firmware control. Live GPU arbitration, OS reboot, suspend, failure injection and Windows IOCTLs remain untested.

## System-wide Curve mode

The optional system configuration adds `"system":true` to the tuned JSON above. Select Curve for automatic system cooling. Hover over the live status in Thermals for the current sensor list. Restore Auto releases both fans to firmware. Manual and Fixed retain the configured storage floor and the driver's existing protections.

Every two seconds the daemon reads available hwmon temperatures and requests the GPU temperature from the existing NVML worker. This request leaves the GPU's own fan policy unchanged. The highest demand sets a floor for both case fans. The kernel still applies each fan's CPU and case thresholds independently. Demand rises immediately on a new sample and falls one step per sample after the configured hysteresis.

| Source | 60% | 75% | 100% |
|---|---:|---:|---:|
| CPU cores and package | 65°C | 75°C | 85°C |
| NVIDIA GPU, Wi-Fi and other hwmon | 60°C | 70°C | 80°C |
| SATA drives | 40°C | 45°C | 50°C |
| ACPI zones | 45°C | 55°C | 65°C |
| Supported DIMM sensors if present | 55°C | 65°C | 75°C |

These are selected starting points. A lower positive max, crit or emergency limit shifts all three thresholds down together. On this CPU the reported max of 80°C yields 60/70/80°C. NVMe retains its separate curve. The system option requires the NVIDIA worker on this R6. A failed GPU read or loss of a previously sampled channel returns control to firmware. Inspect sensor availability before reapplying Curve. Missing RAM and VRM channels cannot contribute.

To return to storage-only cooling, select Restore Auto, remove the system key, restart aurora-r6.service and reselect Auto Curve. If downgrading the services, restore the matching pair of backed-up scripts together and restart both aurora-r6-gpu.service and aurora-r6.service.
