# Remade for Linux

**Built for the Community**

## Control modes

The three Home presets are ongoing service requests. The service persists the most recently verified request and last verified curve to its private state directory. A regular user can close the Qt process after a request. The service owns the watchdog heartbeat. No session password, root GUI or sudo rule is used.

| Home action | Driver mode | Requested duty |
| --- | --- | --- |
| Auto Curve | curve | 45% base, then 60%, 75%, 100% |
| 50% Duty | fixed | 50% on both chassis fans |
| Max Speed | fixed | 100% on both chassis fans |

Thermals also offers Manual for independent front and top duties and Fixed for a linked duty of 45, 50, 60, 75 or 100 percent. Restore Auto releases control to firmware. This is different from Auto Curve. Changes in the editor are applied only when Apply Curve or Home Auto Curve is pressed. The three local preset slots store Front, Top and GPU settings. Loading a slot only updates the editor. Current readings remain visible during confirmation. The app reads actual RPM and PWM from hwmon. Firmware rounds duty to integer percentages, so for example the 75% step can display as 74%.

| Duty | CPU firmware temperature | Case ambient temperature |
| --- | --- | --- |
| 60% | 51°C | 38°C |
| 75% | 59°C | 42°C |
| 100% | 68°C | 46°C |

These are project defaults. Either sensor raises the duty. Both temperatures must fall by at least 2°C below a threshold before it clears. The CPU package gauge on Home can differ from the firmware CPU reading used by the curve. The curve editor validates 2°C spacing and upper limits. A fan starting from firmware control has a five-second spin-up period with a minimum 60% request.

## Safety and recovery

- The kernel driver controls only the front and top fan channels. It checks the CPU cooling channel, requires firmware control and its original 100% duty, and rejects changes if that guard or the minimum CPU cooling RPM check fails. It never sends a pump duty command.
- In software modes, the driver requests full chassis duty at 68°C firmware CPU or 46°C ambient. The service also requests maximum duty within 10°C of the CPU package sensor's critical threshold, releasing that override after cooling beyond a 15°C margin.
- Outside the validated firmware operating envelope (CPU at least 75°C, case at least 60°C or invalid readings), the driver attempts firmware recovery instead of trusting unchecked software control. Low RPM, register mismatch, invalid temperatures and unexpected cooling modes also interrupt software control. Review the live RPM and the service journal if recovery cannot be verified. Automatic firmware operation can legitimately report a stationary top channel.
- The driver checks its eight-second lease about once per second. If the daemon dies, the driver attempts to restore both channels to firmware. Systemd restarts a failed daemon after 11 seconds. Clean shutdown releases control. The driver releases on suspend. The daemon detects elapsed sleep on resume and requests the previously selected mode again subject to hardware checks. A failed verification falls back to Auto. Only a verified configuration is saved for future restarts.
- Readback includes mode registers, duty and rotation checks. Confirmation normally takes about seven seconds. Failure messages, firmware fallback and the actual sensor values take precedence over a selected preset.

## Installation boundary

See the [installation guide](../README.md). The privileged setup unit verifies the model and module before granting the service account group write permission on the `chassis_control` and `alienfx` attributes. The service runs as aurora-r6d without capabilities. Systemd creates /run/aurora-r6.sock with mode 0600 for the configured desktop UID. The daemon independently checks the connecting UID using SO_PEERCRED. A single bounded ASCII line accepts status, auto, fixed, manual, or curve with validated numeric arguments. The separate lighting command `rgb MASK RRGGBB` accepts a mask of 1, 2, 4 or 7 and six hexadecimal digits. It does not update the cooling mode or renew the fan lease. There is no client-facing raw register, command execution, arbitrary file path or keep-alive operation.

The installer runs restorecon on the installed program, policy configuration and units where available. On enforcing SELinux targets validate the systemd, socket and sysfs labels and inspect audit denials before distribution. Do not disable enforcement or grant unrestricted sysfs writes. This build was tested on a host with SELinux disabled.

## Validation

The opt-in hardware check exercises the actual Qt preset buttons and writes live measurements to the Qt log. It changes real chassis speeds and ends on the original default curve. Run it only on a compatible machine with those defaults selected. It is excluded from automatic tests.

```bash
cmake --build app/build --target live-presets
QT_QPA_PLATFORM=offscreen app/build/live-presets --run-chassis-verification
```

The service lifecycle tests in tests/test_backend.py exercise failure paths without overheating, suspending or crashing the host.
