# Remade for Linux

**Built for the Community**

A native Qt 6 dashboard and independent systemd cooling service for the Alienware Aurora R6. The driver checks the exact model, board 07HV66 and BIOS 1.0.23. Other machines are unsupported. The service also requires Intel coretemp with a readable package critical temperature. The privileged installation is specific to the kernel that built the module.

### Daily use

Open **Remade for Linux** in the applications menu. Choose **Auto Curve**, **60% Duty** or **Max Speed** on Home. Wait for confirmation from the controller. Under Thermals you can edit the curve, link both fans, set separate duties, or select **Restore Auto** to hand the fans back to firmware. The CPU cooling channel stays under firmware control. Closing the app does not end a service-owned mode.

See [chassis controls and safeguards](docs/chassis-control.md) for thresholds, recovery and test procedures. A preset is a duty request, not an RPM target. Different fans can spin at different speeds for the same duty.

### Build and install

Requires a matching Linux kernel development tree, GCC, Make, CMake, Qt 6 Widgets/Network/Charts, Python 3.10+, systemd with sysusers, kmod, Bash and a desktop Polkit agent. Qt Test is needed for the optional tests. NVIDIA telemetry uses nvidia-smi. Power profiles and RGB controls use powerprofilesctl and OpenRGB when available.

Run the following from the project root as the intended desktop account. Review the source and installer first. The driver replaces the stock Alienware WMI binding, which can affect chassis lighting. Start with firmware Auto and close older control applications.

```bash
make -C "/lib/modules/$(uname -r)/build" M="$PWD" W=1 modules
cmake -S app -B app/build -DCMAKE_BUILD_TYPE=Release
cmake --build app/build -j 2
cmake --install app/build --prefix "$HOME/.local"
pkexec "$PWD/backend/install"
"$HOME/.local/bin/aurora-thermal-control"
```

The desktop entry expects the installation bin directory on PATH. Only the installation step needs administrator approval. Do not run the UI as root. The installer copies the module and backend into /usr/local/libexec/aurora-r6, creates a dedicated service account, installs system units and grants socket access to the installing desktop UID. It does not store passwords or change sudoers. The service starts at boot and stores its last verified configuration in /var/lib/aurora-r6/mode.json.

After a kernel update, rebuild for the running kernel and repeat the installation. A kernel requiring module signatures must trust the signed module. The installer does not disable Secure Boot, kernel lockdown or SELinux. An unmatched driver leaves the app in monitoring-only mode. No automatic kernel rebuild or cross-model support is provided.

### Checks

```bash
systemctl status aurora-r6.service aurora-r6.socket aurora-r6-driver.service
journalctl -u aurora-r6 -u aurora-r6-driver -b
tools/r6-monitor status
python3 -B -m unittest discover -s tests -p test_backend.py
cmake -S app -B app/build -DAURORA_UI_TESTS=ON
cmake --build app/build -j 2
ctest --test-dir app/build --output-on-failure
```

For removal or maintenance, first select Restore Auto and verify the live mode. An administrator can disable and stop aurora-r6.socket and aurora-r6.service, then stop aurora-r6-driver.service to revoke control permissions. A reboot after disabling these units restores normal kernel driver selection. The saved settings remain on disk. Do not run legacy hardware diagnostics such as tools/r6-boost alongside the service.

### Distribution status

This is an unofficial community project unaffiliated with Dell or Alienware. Test the complete lifecycle on the target distribution before packaging it. Check redistribution rights for the supplied reference artwork, branding and icons before publishing a binary. No Dell installers, proprietary thermal DLLs or firmware dumps are necessary for normal operation.
