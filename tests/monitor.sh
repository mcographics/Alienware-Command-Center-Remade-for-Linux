#!/bin/bash
# Exercise the monitor against fake sysfs files without touching real drivers.
set -eu
cd "$(dirname "$0")/.."
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
bus=$root/sys/bus/wmi
id=A70591CE-A997-11DA-B012-B622A1EF5492-7
dev=$bus/devices/$id
h=$dev/hwmon/hwmon9
mkdir -p "$h" "$root/sys/class/hwmon" "$root/tools" "$bus"/drivers/{alienware-wmi-wmax,aurora-r6-hwmon}
ln -s "$h" "$root/sys/class/hwmon/hwmon9"
ln -s "$bus/drivers/alienware-wmi-wmax" "$dev/driver"
echo '(null)' > "$dev/driver_override"
echo aurora_r6 > "$h/name"
echo 41000 > "$h/temp1_input"
echo 0 > "$h/fan1_input"
echo 950 > "$h/fan2_input"
echo 128 > "$h/pwm1"
sed -e "s|/sys/|$root/sys/|g" -e 's/EUID == 0/1/' \
    -e 's/^insmod .*/:/' -e 's/modinfo -F version .*/echo 0.4.0) == 0.4.0 ]] || exit 1/' \
    -e '/echo .*\/unbind"/a rm "$dev/driver"' \
    -e '/echo .*\/bind"$/a ln -s "$bus/drivers/$ours" "$dev/driver"' \
    -e '/echo .*\/bind" || return 1/a ln -s "$bus/drivers/$stock" "$dev/driver"' \
    tools/r6-monitor > "$root/tools/mock"
bash "$root/tools/mock" start > "$root/log"
grep -q '950 RPM' "$root/log"
grep -q '41.0 C' "$root/log"
grep -q 'missing tach' "$root/log"
bash "$root/tools/mock" restore
echo 0 > "$h/fan2_input"
if bash "$root/tools/mock" start > "$root/log" 2>&1; then exit 1; fi
grep -q 'No positive fan' "$root/log"
[[ $(basename "$(readlink "$dev/driver")") == alienware-wmi-wmax ]]
echo PASS
