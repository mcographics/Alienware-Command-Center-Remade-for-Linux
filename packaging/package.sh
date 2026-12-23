#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "$0")/.." && pwd)
out=${1:-"$root/dist"}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$out"

cmake -S "$root/app" -B "$work/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$work/build" --parallel "${JOBS:-2}"
DESTDIR="$work/root" cmake --install "$work/build"

# The matching kernel module is optional in GUI packages. Enabling hardware
# control always requires an administrator to build and install for that kernel.
install -D -m 0644 "$root/app/resources/aurora.png" "$work/root/usr/share/icons/hicolor/512x512/apps/aurora-r6.png"
sed -i 's|^Icon=.*|Icon=aurora-r6|' "$work/root/usr/share/applications/remade-for-linux.desktop"
install -D -m 0644 "$root/LICENSE" "$work/root/usr/share/licenses/aurora-r6-driver/LICENSE"
install -D -m 0644 "$root/LICENSES/GPL-2.0-only.txt" "$work/root/usr/share/licenses/aurora-r6-driver/GPL-2.0-only.txt"

# Always include sources and the explicit installer used to build the optional
# model- and kernel-specific module on the target host.
install -D -m 0644 "$root/aurora_r6_hwmon.c" "$work/root/usr/share/aurora-r6-driver/aurora_r6_hwmon.c"
install -D -m 0644 "$root/r6_curve.h" "$work/root/usr/share/aurora-r6-driver/r6_curve.h"
install -D -m 0644 "$root/r6_policy.h" "$work/root/usr/share/aurora-r6-driver/r6_policy.h"
install -D -m 0644 "$root/Makefile" "$work/root/usr/share/aurora-r6-driver/Makefile"
install -d "$work/root/usr/share/aurora-r6-driver/backend"
cp -p "$root"/backend/{aurorad.py,gpu.py,bind-driver,install,aurora-r6*.service,aurora-r6.socket} "$work/root/usr/share/aurora-r6-driver/backend/"

version=${PACKAGE_VERSION:-$(sed -n 's/.*VERSION \([0-9][0-9.]*\) LANGUAGES.*/\1/p' "$root/app/CMakeLists.txt")}
arch=$(uname -m)
case "$arch" in x86_64) arch=x86_64;; aarch64) arch=aarch64;; *) echo "Unsupported architecture: $arch" >&2; exit 1;; esac
if [[ ${BUILD_DEB:-auto} != 0 ]] && command -v dpkg-deb >/dev/null; then
    debarch=$(dpkg --print-architecture)
    mkdir -p "$work/debian"
    printf 'Source: aurora-r6-driver\n\nPackage: aurora-r6-driver\nArchitecture: any\n' > "$work/debian/control"
    deps=$(cd "$work" && dpkg-shlibdeps -O root/usr/bin/aurora-thermal-control)
    [[ $deps == shlibs:Depends=?* ]]
    pkg="$work/deb"
    cp -a "$work/root/." "$pkg/"
    install -d "$pkg/DEBIAN"
    cat >"$pkg/DEBIAN/control" <<EOF
Package: aurora-r6-driver
Version: $version
Architecture: $debarch
Maintainer: Remade for Linux community
Depends: ${deps#shlibs:Depends=}, qt6-qpa-plugins
Description: Community Aurora R6 monitoring and chassis fan controls
 Native Qt 6 dashboard. Aurora R6 fan control requires a separately built
 kernel module and one-time administrator-approved setup.
EOF
    dpkg-deb --root-owner-group --build "$pkg" "$out/aurora-r6-driver_${version}_${debarch}.deb"
fi

if [[ ${BUILD_RPM:-auto} != 0 ]] && command -v rpmbuild >/dev/null; then
    top="$work/rpm"; mkdir -p "$top"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}
    tar -C "$work/root" -czf "$top/SOURCES/payload.tar.gz" .
    cat >"$top/SPECS/aurora-r6-driver.spec" <<EOF
Name:           aurora-r6-driver
Version:        $version
Release:        1%{?dist}
Summary:        Remade for Linux Aurora R6 dashboard
License:        MIT AND GPL-2.0-only
BuildArch:      $arch
Requires:       qt6-qtbase qt6-qtcharts systemd polkit
Source0:        payload.tar.gz

%description
Qt 6 dashboard and source installer for the Aurora R6 cooling service. Chassis
control requires a matching kernel module built and installed by the user.

%prep
mkdir -p payload
tar -xzf %{SOURCE0} -C payload

%build

%install
mkdir -p %{buildroot}
cp -a payload/. %{buildroot}/

%files
%{_bindir}/aurora-thermal-control
%{_datadir}/applications/remade-for-linux.desktop
%{_datadir}/icons/hicolor/512x512/apps/aurora-r6.png
%{_datadir}/aurora-r6-driver
%{_datadir}/licenses/aurora-r6-driver

%changelog
* Tue Dec 22 2026 Remade for Linux Community - $version-1
- Initial community package
EOF
    rpmbuild --define "_topdir $top" -bb "$top/SPECS/aurora-r6-driver.spec"
    find "$top/RPMS" -type f -name '*.rpm' -exec cp -f {} "$out/" \;
fi

if command -v appimagetool >/dev/null; then
    app="$work/AppDir"
    cp -a "$work/root/." "$app/"
    install -D -m 0644 "$root/app/resources/aurora.png" "$app/aurora-r6.png"
    cat >"$app/AppRun" <<'EOF'
#!/bin/sh
HERE=$(dirname "$(readlink -f "$0")")
exec "$HERE/usr/bin/aurora-thermal-control" "$@"
EOF
    chmod 0755 "$app/AppRun"
    sed 's|^Exec=.*|Exec=aurora-thermal-control|; s|^Icon=.*|Icon=aurora-r6|' \
        "$root/app/resources/remade-for-linux.desktop" >"$app/aurora-r6-driver.desktop"
    ARCH="$arch" appimagetool "$app" "$out/aurora-r6-driver-${version}-${arch}.AppImage"
fi

printf 'Created packages in %s\n' "$out"
find "$out" -maxdepth 1 -type f -printf '%f %s bytes\n' | sort
