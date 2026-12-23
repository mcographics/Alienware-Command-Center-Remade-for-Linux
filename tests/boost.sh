#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
dev=$root/sys/bus/wmi/devices/A70591CE-A997-11DA-B012-B622A1EF5492-7
hw=$dev/hwmon/hwmon1
mkdir -p "$root/tools" "$hw" "$root/sys/module/aurora_r6_hwmon"
echo 0.4.0 > "$root/sys/module/aurora_r6_hwmon/version"
ln -s aurora-r6-hwmon "$dev/driver"
touch "$dev/chassis_boost"
echo aurora_r6 > "$hw/name"
echo 350 > "$hw/fan2_input"
echo 0 > "$hw/fan3_input"
echo 51 > "$hw/pwm2"
echo 0 > "$hw/pwm3"
sed -e "s|/sys/|$root/sys/|g" -e 's/EUID == 0/1/' -e 's/tools\/r6-monitor/true/g' -e 's/sleep "$delay"/simulate/' tools/r6-boost > "$root/tools/mock"
simulate() {
    [[ $fan == front || $fan == top ]] || exit 2
    if [[ $result == success ]]; then
        echo 153 > "$pwm"
        echo 1100 > "$tach"
    fi
}
export -f simulate
if result=ignored bash "$root/tools/mock" > "$root/log" 2>&1; then exit 1; fi
grep -q 'front speed increase unconfirmed' "$root/log"
grep -q 'top speed increase unconfirmed' "$root/log"
result=success bash "$root/tools/mock"
