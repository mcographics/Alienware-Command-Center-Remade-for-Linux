# Alienware Command Center (AWCC) — Remade for Linux

### Open-source Alienware Aurora R6 fan control and hardware monitoring — Built for the Community

![Alienware Command Center Remade for Linux banner](docs/banner.png)

[![Platform Linux](https://img.shields.io/badge/platform-Linux-1676a3)](#hardware-compatibility)
[![Qt 6](https://img.shields.io/badge/Qt-6-238636)](app/CMakeLists.txt)
[![Verified on Aurora R6](https://img.shields.io/badge/tested_on-Aurora_R6-006e90)](#hardware-compatibility)
[![GitHub issues](https://img.shields.io/github/issues/mcographics/Alienware-Command-Center-Remade-for-Linux)](https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux/issues)

An unofficial, native Linux alternative to Alienware Command Center (AWCC) for Alienware Aurora R6 desktops, developed on Nobara Linux. Monitor CPU and GPU temperatures, track fan RPM, configure automatic fan curves and control the **front intake and top exhaust** from a Qt 6 desktop app. RPM, DEB and AppImage dashboard packages are available on [GitHub Releases](https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux/releases). A background service keeps the selected cooling mode running after you close the window. The CPU cooling channel stays under firmware control.

> [!IMPORTANT]
> This independent community project currently enables fan control only on the **Aurora R6 with board 07HV66 and BIOS 1.0.23**. [Check your hardware](#hardware-compatibility) before installing. Independent fan curves require the matching dashboard, services and driver 0.6.1. Native lighting is unavailable in packages through v0.5.6.

![Home dashboard showing CPU, GPU and case temperatures, fan speeds and cooling presets](docs/screenshots/dashboard.png)

**[Version 0.8.3 release notes](docs/releases/v0.8.3.md)** · [Download packages](https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux/releases/latest) · [Update an existing installation](#dashboard-updates)

## Table of contents

- [Project background](#project-background)
- [Features and development status](#features-and-development-status)
- [Hardware compatibility](#hardware-compatibility)
- [Build, install and launch](#build-install-and-launch)
- [Dashboard updates](#dashboard-updates)
- [Fan controls and configuration](#fan-controls-and-configuration)
- [Thermal safeguards](#thermal-safeguards)
- [Architecture and permissions](#architecture-and-permissions)
- [Troubleshooting and maintenance](#troubleshooting-and-maintenance)
- [Testing](#testing)
- [Roadmap](#roadmap)
- [Contributing](#contributing)
- [Open source and licensing](#open-source-and-licensing)
- [Disclaimer](#disclaimer)

## Project background

On December 21, 2026, I officially switched from Windows 10 to Linux. My Alienware Aurora R6 made the move with me, but I lost the ability to reliably monitor its cooling system and manage the chassis fans. I wanted to see how hot the case was getting and know that the fans were responding.

I decided to stay on Linux. Using Visual Studio Code and OpenAI Codex, I began rebuilding the parts of Alienware Command Center I relied on most, starting with temperature monitoring and fan control.

I built this project out of necessity. I’m sharing it freely so other Alienware owners can take control of their hardware on Linux and help improve support for the machines they own.

## Features and development status

Most core monitoring and cooling functions have been exercised on the development R6. Development continues. **Working** refers to that configuration. **Partial** features depend on available sensors or external tools. **Experimental** features still need hardware or lifecycle validation.

| Feature | Status | Current behaviour |
| --- | --- | --- |
| Temperature monitoring | Working | CPU package, firmware CPU and case ambient readings, plus available Linux hardware sensors |
| Fan telemetry | Working | Live RPM, PWM duty, active mode and cooling history for the available channels |
| Home presets | Working | Adaptive Auto, 75% Duty and Max Speed continue after the window closes |
| Manual and fixed control | Working | Separate front and top settings or one linked duty, with firmware handoff |
| Curve editor | Working | Independent Front and Top nodes and three local preset slots |
| GPU fan curves | Experimental | One supported NVIDIA card using NVML. Both fans on the test RTX 3060 follow one curve |
| System overview | Working | CPU usage, RAM, root filesystem usage, model and BIOS information |
| GPU monitoring | Partial | NVIDIA telemetry via `nvidia-smi`, including temperature, utilisation, fan speed, memory and power where reported |
| Performance profiles | Partial | Lists and requests profiles exposed by `powerprofilesctl` on the host |
| AlienFX lighting | Experimental | Native static cyan confirmed on all visible R6 zones. Individual zone mapping and Off await independent verification |
| Recovery across sleep and failures | Experimental | Driver watchdog and service recovery are implemented. Physical suspend, resume and reboot still need broader validation |
| Dashboard updates | New | Daily stable-release checks and user-approved RPM, DEB and AppImage updates on x86-64 |
| Storage and system cooling | Experimental | Opt-in NVMe, GPU, CPU, SATA and other exposed temperature sources with a shared cooling floor |
| Additional Alienware models | Planned | Hardware-specific validation remains |

The screenshots show the Linux application. Their readings are snapshots from one system. The lighting preview shows the selected colour even when the physical LEDs do not change.

## Hardware compatibility

| System | Chassis fan control |
| --- | --- |
| Alienware Aurora R6, board `07HV66`, BIOS `1.0.23` | **Verified development platform** with the required WMI interface and Intel `coretemp` |
| Aurora R6 with another board or BIOS | Untested and blocked by the current checks |
| Aurora R7, R8 and R9 | Potential future targets, untested and currently blocked |
| Later Aurora R-series systems | Untested and currently blocked |
| Alienware Area-51 and other Alienware systems that use Command Center | Research candidates, untested and currently blocked |

Check the four identifiers in the order shown below. These commands only read system information.

```bash
cat /sys/class/dmi/id/{sys_vendor,product_name,board_name,bios_version}
grep -H . /sys/class/hwmon/hwmon*/name
```

Expected identifiers are `Alienware`, `Alienware Aurora R6`, `07HV66` and `1.0.23`. The service also needs one `coretemp` device with readable `temp1_input` and `temp1_crit` files, and a matching Alienware WMI device.

If the identifiers differ, skip the driver and service installation. You can still try the dashboard with whatever monitoring data Linux exposes. Leave the model and firmware checks intact. Matching external case designs do not establish matching fan controllers.

## Build, install and launch

### Requirements

| Component | Requirements |
| --- | --- |
| Source and build | Git, Bash, GNU Make, GCC with C++20 support, CMake 3.20 or newer |
| Dashboard | Qt 6 development files for Widgets, Network and Charts. Qt Test for optional UI tests |
| Driver | Matching development tree for the running Linux kernel, WMI and hwmon support, `kmod` |
| Cooling service | Python 3.10+, systemd with `systemd-sysusers`, Polkit with `pkexec` and a desktop authentication agent |
| Optional integrations | `nvidia-smi` and `powerprofilesctl` |

After setup, the dashboard checks for the Aurora hwmon device every two seconds. If it is missing, the desktop user who installed the service gets one automatic restart attempt per outage. Polkit may ask for authentication. If recovery fails, check `journalctl -u aurora-r6-driver.service -u aurora-r6.service` and reopen the dashboard to retry.

Install these dependencies through your distribution. Package names vary. The project builds from source and uses Linux interfaces directly. No Windows driver bundle, firmware dump or Windows compatibility layer is required.

### Install a release package

Download the current [RPM, DEB or AppImage from GitHub Releases](https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux/releases/latest). The RPM and DEB install the dashboard and place the driver sources and setup files under `/usr/share/aurora-r6-driver`. The AppImage bundles the Qt desktop runtime. Each format provides the same dashboard.

~~~bash
# Ubuntu 24.04 amd64 (replace VERSION with the downloaded version)
sudo apt install ./aurora-r6-driver_VERSION_amd64.deb

# Fedora 44 or Nobara 44 with compatible Qt libraries
sudo dnf install ./aurora-r6-driver-VERSION-1.fc44.x86_64.rpm

# AppImage
chmod +x ./aurora-r6-driver-VERSION-x86_64.AppImage
./aurora-r6-driver-VERSION-x86_64.AppImage
~~~

Package installation does not load a kernel module. For fan control and native lighting, use the matching release source and follow the hardware setup steps below. If upgrading from an earlier driver, first follow **Return to stock operation** under Troubleshooting and reboot to unload the older driver. Then build and install driver 0.6.1 for your running kernel.

All three packages include both Dell Aurora R6 chassis views from AlienFX. The original artwork belongs to Dell and is excluded from the MIT license.

### 1. Build and try the dashboard

Run the commands in Bash as your regular desktop user. Keep the same project directory for subsequent steps.

```bash
git clone https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux.git
cd Alienware-Command-Center-Remade-for-Linux
cmake -S app -B app/build -DCMAKE_BUILD_TYPE=Release
cmake --build app/build -j 2
./app/build/aurora-thermal-control
```

Without a working backend the app can display available telemetry in **Monitor only** mode. Close the window before setting up hardware control.

### 2. Install the desktop app

```bash
cmake --install app/build --prefix "$HOME/.local"
```

The desktop entry launches `aurora-thermal-control`. Make sure `$HOME/.local/bin` is on your desktop session’s `PATH`, or use the full launch command below.

### 3. Enable chassis control on a matching R6

> [!WARNING]
> The installer loads a kernel module and changes the WMI binding from `alienware-wmi-wmax` to `aurora-r6-hwmon`. This can affect chassis lighting. Review the [installer](backend/install) and [binding helper](backend/bind-driver) first. Start in firmware Auto, close other fan controllers and use a trusted checkout.

```bash
make -C "/lib/modules/$(uname -r)/build" M="$PWD" W=1 modules
pkexec "$PWD/backend/install"
```

Proceed to `pkexec` only after the module builds successfully. If your kernel requires signed modules, follow your distribution’s module signing and trust process before installation. Setup asks for administrator approval and configures access for the desktop user who invoked it.

### 4. Verify and launch

```bash
systemctl is-active aurora-r6-driver.service aurora-r6.socket aurora-r6.service
"$HOME/.local/bin/aurora-thermal-control"
```

Check that all three units report `active`. You can also launch **Alienware Command Center** from the applications menu. Desktops that show a generic name may display **Aurora R6 Thermal Control**. Confirm that temperatures and RPM are updating before applying a preset. Always run the dashboard as your regular user.

### Chassis lighting

On Home, choose **Aurora R6 · All zones** or select an individual numbered zone. Choose **Static**, pick a colour and click **Apply color**. **Off** sends black. The firmware uses 15 levels per channel, so nearby colours can look identical. Changes are temporary and may reset after sleep or reboot. The preview shows the requested colour. The firmware acknowledges delivery without reporting the actual LED colour.

For an animation, select **Breathing** for a gradual fade, **Pulsing** for a bright beat with a fading tail, **Blinking** for alternating on and off, or **Spectrum** to cycle through hues. Click **Speed**, then **Apply effect**. Speed ranges from 0% (slowest) to 100% (fastest). **Stop** returns the active zones to the base colour.

The dashboard runs one chassis animation at a time and can stay minimized. Closing it ends animation updates and may leave the last colour displayed. Stop the effect first to leave a steady colour. The dashboard waits at least 45 ms after each acknowledged colour change. The service increases the delay for slower firmware calls to leave time for cooling. The dashboard previews the animation continuously. The physical LEDs use 15 brightness levels per channel, so some steps may be visible.

The R6 chassis uses the same WMI driver as cooling. The dashboard controls the three chassis zones directly through the Aurora service.

![Alienware Command Center alien-head icon](docs/screenshots/alien-head.png)

**Desktop icon.** The launcher, taskbar and window switcher use the same alien-head design. If your desktop has cached an older shortcut, refresh its application menu and re-pin Alienware Command Center. Portable AppImages may require desktop integration for a persistent launcher.

## Startup and system tray

Open **Settings** in the dashboard header. **Start Alienware Command Center at login** adds a desktop autostart entry for your account. **Minimize to the system tray** hides the window from the taskbar when minimized. Click the alien icon to restore it, or use its menu to quit. With both options enabled, the dashboard starts hidden at login when a tray is available. Keep portable AppImages in the same location or save Settings again after moving them.

**Restore the saved fan mode at Linux startup** controls whether systemd starts the cooling service at boot. This change requires administrator approval and leaves the current session alone. With boot startup disabled, opening the dashboard can still start the service through its socket. The service automatically saves verified selections. Firmware checks and any F1 warning happen before Linux can control the fans.

## Dashboard updates

Starting with **0.7.0**, open **? → Check for updates** or **System information**. The dashboard checks this repository’s latest stable GitHub release at most once per day while running. A manual check works at any time. Uncheck **Check GitHub daily for stable updates** to turn off background checks. Snapshot runs never contact GitHub. Older versions need one manual upgrade.

1. Select **Show Details** to read the release notes. Cancel to keep your version.
2. Choose **Download and install**. The dashboard selects the matching x86-64 asset and checks its byte count and SHA-256 digest against GitHub’s release metadata before installation.
3. For an RPM or DEB owned by `aurora-r6-driver`, approve the system prompt for DNF or APT through `pkexec`. For a writable AppImage, the updater saves a sibling `.previous` copy and replaces the executable atomically. Later backups get a timestamp when needed.
4. Close and reopen the dashboard. Check the version in **System information**. To roll back, reopen the saved AppImage or install the previous package from [release history](https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux/releases) with your distribution’s downgrade procedure.

Source builds, unknown installation formats and missing matching assets fall back to the release page. Network failures during background checks are silent. Use a manual check for diagnostics. Checks use GitHub over HTTPS and send the app version in the User-Agent. No hardware readings or profile settings are sent. The digest verifies file integrity against GitHub, without independent publisher signing.

**Hardware setup stays separate.** Updates leave active services, firmware, kernel modules and profile files alone. Native packages refresh the bundled source files. To adopt new cooling features, review the [setup procedure](#3-enable-chassis-control-on-a-matching-r6) and [NVMe and system cooling guide](docs/nvme.md) before updating the installed services.

## Fan controls and configuration

**[Adaptive Auto](#adaptive-auto)** follows a CPU temperature target. **Restore Auto** returns both chassis fans to the machine’s firmware. Use Restore Auto whenever you want to stop software control.

| Control | Where | Behaviour |
| --- | --- | --- |
| Adaptive Auto | Home or Thermals | Adjusts both chassis fans to the selected temperature target and sensor readings |
| 75% Duty | Home or Fan presets | Requests a fixed 75% on both chassis fans |
| Max Speed | Home | Requests 100% on both chassis fans, subject to hardware limits |
| Manual | Thermals | Choose front intake and top exhaust duties independently |
| Fixed | Thermals | Link both fans at 45%, 50%, 60%, 75% or 100% |
| Curve | Thermals | Edit the three rising thresholds for each sensor |
| Restore Auto | Thermals | Release both chassis channels to firmware |

In **Thermals**, choose a mode, edit its settings and press **Apply**. Manual uses the same five duty choices as Fixed. Home presets submit directly. Allow about seven seconds for verification. Check the active mode, duty and RPM after the change. A 100% request means maximum duty, with each fan reaching its own physical speed. During software control the dashboard reads the chassis duty directly from the controller when available. A reading of 191 out of 255 rounds to 75%.

![Thermals showing independent front intake and top exhaust duty controls](docs/screenshots/sensors.png)

### Editing and saving curves

In **Thermals → Curve**, choose **Front**, **Top** or **GPU**. Drag a node left to increase cooling earlier or right to delay the step. Use the temperature fields for precise adjustments. Each chassis fan has independent CPU and case thresholds.

Choose **Preset 1**, **2** or **3** and press **Save** to store all curves and the GPU checkbox together. Save overwrites the selected slot. **Load** recalls a draft. **Apply Curve** activates the current draft. Presets are per desktop user in the Qt settings file `AuroraR6/FanCurves.conf` under your config directory.

**GPU control is optional.** Check **Use GPU curve** to include the NVIDIA fans when applying a curve. The default GPU thresholds are 55, 65 and 75°C. The allowed range is 40–75°C with at least 2°C spacing. Uncheck it and apply again, or switch to a different operating mode, to return the GPU to firmware. The editor displays the confirmed target. Actual fan speed can lag the target. Monitor GPU temperature and rotation when testing.

The separate [NVML helper](backend/aurora-r6-gpu.service) requires a single supported NVIDIA GPU and uses the broad Linux capability `CAP_SYS_ADMIN` for fan writes within a systemd sandbox. Its socket is restricted to the cooling service group. The helper attempts firmware restoration on shutdown, readback failure or loss of the service heartbeat. A GPU error can leave the chassis curve active. Check the GPU status separately.

### How Auto Curve responds

| Requested duty | Firmware CPU | Case ambient |
| --- | --- | --- |
| 45% base | Below first step | Below first step |
| 60% | 51°C | 38°C |
| 75% | 59°C | 42°C |
| 100% | 68°C | 46°C |

These are the default rising thresholds. **Either sensor** can raise the duty. For example, a case reading of 42°C requests at least 75% even if the firmware CPU reads only 48°C. To leave the 75% step, both readings must cool to 57°C and 40°C or lower. This 2°C margin reduces rapid switching near a threshold.

The CPU gauge on Home normally shows package temperature. The curve uses the separate firmware CPU reading shown in Thermals. The editor accepts CPU thresholds from 30–68°C and case thresholds from 20–46°C, spaced at least 2°C apart per sensor.

![Thermals curve editor with separate CPU and case steps and a cooling history chart](docs/screenshots/curve.png)

The service saves the verified mode and last curve in `/var/lib/aurora-r6/mode.json`. Use the editor to change them. Closing the app leaves the service running. On startup it attempts to restore the saved configuration subject to hardware checks.

## Thermal safeguards

- When software takes over, the driver requests at least 60% for a five-second spin-up period.
- At 68°C firmware CPU or 46°C case temperature, the driver requests full chassis duty even in Manual or Fixed. The service also requests full duty within 10°C of the CPU package’s reported critical temperature and maintains that override until the margin exceeds 15°C.
- During a preset, firmware CPU readings from 68°C through 125°C force both chassis fans to full duty. The upper bound validates sensor data and is not a safe operating target. Invalid readings, case temperature at 60°C or above, or failed controller checks trigger an attempt to return control to firmware. These are software operating limits, not recommended operating temperatures.
- The driver checks the CPU cooling channel and never issues a pump duty command. It checks chassis rotation and controller readback before accepting continued software control.
- The driver attempts firmware recovery if the service stops renewing its eight-second lease. It also releases control on suspend. On resume the service checks the hardware before reapplying settings.

A recovery attempt can fail. If the app reports unconfirmed control, inspect temperatures, RPM and the service journal immediately. See [chassis controls and safeguards](docs/chassis-control.md) for the detailed recovery sequence.

## Architecture and permissions

| Layer | Responsibility |
| --- | --- |
| [Qt 6 dashboard](app/src) | Reads Linux telemetry, animates gauges, plots fan history and submits mode requests over a local Unix socket |
| [Cooling service](backend/aurorad.py) | Validates requests, checks temperatures and readback, saves verified settings and renews the driver lease independently of the UI |
| [Kernel driver](aurora_r6_hwmon.c) and [control policy](r6_policy.h) | Expose WMI readings through Linux hwmon, apply chassis duties, enforce thermal limits and handle loss of service |
| [System setup](backend/install) | Installs the module and backend under `/usr/local/libexec/aurora-r6`, registers systemd units and configures the authorised desktop UID |

**Why fan buttons don’t ask for a password.** Polkit authorises setup. At startup a privileged helper checks the hardware and grants the dedicated `aurora-r6d` account write access to the driver’s `chassis_control` and `alienfx` attributes. The [running service](backend/aurora-r6.service) has no Linux capabilities. The graphical app never needs root privileges.

Systemd creates `/run/aurora-r6.sock` with mode `0600` for the configured desktop UID. The service independently verifies the peer UID using `SO_PEERCRED` and accepts only bounded, validated requests. The UI cannot supply arbitrary commands, paths or register writes. The installer stores the UID in `/etc/aurora-r6.uid`. It stores no passwords and makes no changes to sudoers.

## Troubleshooting and maintenance

Start with these read-only checks from the project directory.

```bash
systemctl status aurora-r6-driver.service aurora-r6.socket aurora-r6.service --no-pager
journalctl -b -u aurora-r6-driver -u aurora-r6 --no-pager -n 80
tools/r6-monitor status
id -u
stat -c '%a %u %n' /run/aurora-r6.sock
```

| Symptom | What to check |
| --- | --- |
| Dashboard says **Monitor only** | Check the DMI identifiers, service status, WMI binding and `coretemp` readings. The socket owner must match your UID. |
| Build directory missing or module rejected | Compare `uname -r` with the installed kernel development tree and `modinfo -F vermagic ./aurora_r6_hwmon.ko`. Check module signing requirements. |
| Preset fails or falls back to Auto | Read the journal for sensor, duty, RPM or mode mismatches. Avoid competing controllers and legacy boost tools. Verify firmware control before retrying. |
| Top fan reads zero | Firmware Auto can stop the top fan. A stationary fan during sustained software control warrants investigation. |
| GPU or profile information missing | Check `nvidia-smi` or `powerprofilesctl list` as your desktop user. Availability depends on the installed driver and provider. |
| Lighting preview changes but LEDs do not | Check the selected zone and confirm the updated module and service are active. |
| SELinux denies access | The installer runs `restorecon` when available. Review audit denials and labels with your distribution’s tools. Keep enforcement enabled. Enforcing SELinux has yet to be verified. |

**Kernel updates.** The module is specific to the running kernel. After booting a new kernel, install matching development files, rebuild the module and repeat the authorised setup. Automatic module rebuilding is planned work. The installer rejects a mismatched already-loaded module.

**Return to stock operation.** Select **Restore Auto**, verify firmware control and close the app. An administrator can then run the following commands and reboot to restore normal driver selection. This leaves installed files and saved settings in place.

```bash
systemctl disable --now aurora-r6.socket aurora-r6.service
systemctl stop aurora-r6-driver.service
```

## Testing

Run the following checks from the repository root. They exercise policy logic, backend failure handling, isolated shell fixtures and the Qt dashboard without requesting live fan changes.

```bash
python3 -B -m unittest discover -s tests -p 'test*.py'
bash tests/monitor.sh
bash tests/boost.sh
cmake -S app -B app/build -DAURORA_UI_TESTS=ON
cmake --build app/build -j 2
ctest --test-dir app/build --output-on-failure
cc tests/policy.c -o app/build/policy-test && app/build/policy-test
cc tests/curve.c -o app/build/curve-test && app/build/curve-test
```

The separate [live preset procedure](docs/chassis-control.md#validation) changes real fan speeds and finishes on Adaptive Auto. It is excluded from automated tests. Use it only on the verified configuration with Adaptive Auto already selected.

## Roadmap

- Map the three lighting zones, verify further colours and refine animated transitions.
- Expand hardware detection, sensor coverage and testing across Alienware models.
- Refine automatic fan curves and thermal management using hardware observations.
- Improve performance, stability and recovery across suspend, resume and service restarts.
- Validate more Linux distributions, including systems with SELinux enforcement.
- Simplify installation, packaging and kernel updates.
- Review community feedback, incorporate contributions and publish ongoing updates.

## Contributing

[Report a bug or suggest a feature](https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux/issues/new) or [open a pull request](https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux/pulls). Developers, Linux enthusiasts and Alienware owners can all help.

For a hardware report, include the model, board, BIOS version, Linux distribution, kernel version, selected mode, expected behaviour and observed temperatures, duty and RPM. Redact service tags, serial numbers, usernames and private paths from logs and screenshots.

For an untested model, begin with read-only detection results. Driver and firmware research, sensor mapping, documentation fixes, packaging, performance improvements and stability tests are welcome. Include the checks you ran and distinguish hardware observations from fixture-based results.

## Open source and licensing

This project is free and open source. There are no subscriptions, paid features or licensing fees. The goal is to keep it freely available and community-driven.

The [MIT License](LICENSE) applies to original project material without a separate licence notice, including the dashboard source and documentation. It permits commercial use, modification and redistribution under its terms.

The following files retain their explicit [GPL-2.0-only](LICENSES/GPL-2.0-only.txt) notices and terms.

- `aurora_r6_hwmon.c`, `r6_policy.h` and `r6_curve.h`
- `backend/aurorad.py`, `backend/bind-driver` and `backend/install`
- `tools/curve-preview.c`

Respect those terms when redistributing the covered components. Third-party dependencies, artwork and trademarks remain subject to their respective rights and licences.

## Disclaimer

This is an independent, unofficial, community-developed application. It is not affiliated with, endorsed by or supported by Dell Technologies or Alienware. Alienware and AlienFX are trademarks of their respective owners.

Changing cooling behaviour can cause overheating, instability or hardware damage. Monitor temperatures and fan rotation when changing settings, especially under load. Use manual duty controls responsibly. If cooling appears inadequate, stop the workload, request **Restore Auto** and verify recovery. Shut down the system if temperatures continue to rise or cooling cannot be confirmed.

<!-- ADAPTIVE-AUTO-START -->

## Adaptive Auto

Choose a CPU target from 38–60°C in **Thermals → Auto**. The presets are 38°C, 45°C and 50°C. The service uses the hotter of the CPU package and firmware CPU readings to set the initial demand. The driver still enforces its five-second spin-up when taking over from firmware.

| Rising CPU temperature | Example at a 45°C target | Chassis fan demand |
|---|---|---|
| Below target | Below 45°C | 45% |
| At target | 45°C | 50% |
| 3°C above target | 48°C | 60% |
| 7°C above target | 52°C | 75% |
| 12°C above target or 68°C, whichever comes first | 57°C | 100% immediately |

Normal increases move up one level per second. A steady temperature settles at its corresponding level. To step down, the CPU must cool at least 2°C below the current level’s threshold. When demand falls by two or more levels, the fans step down every second. The final step takes three seconds of sustained cooling.

Case temperatures of 38°C, 42°C and 46°C require at least 60%, 75% and 100% respectively. Configured [NVMe and system cooling](docs/nvme.md) can also raise either fan immediately. **Thermals** shows CPU demand and actual fan duty separately. Hover over the live status for monitored temperatures. The lowest supported chassis setting is 45%. The CPU cooler stays under firmware control.

### Downloads

Visit the [GitHub Releases](https://github.com/mcographics/Alienware-Command-Center-Remade-for-Linux/releases)
page for available RPM, DEB and AppImage packages.

The AppImage is a portable graphical frontend. Hardware control
requires the compatible kernel module and installed cooling backend.

### Validation

The [automated tests](#testing) cover temperature ramps, steady readings,
emergency recovery, spin-up and sensor minimums. They use simulated fan
commands. Check CPU demand, actual duty and both fan RPM readings in
**Thermals** when enabling Adaptive Auto on hardware.

<!-- ADAPTIVE-AUTO-END -->
