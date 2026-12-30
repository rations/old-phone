#!/usr/bin/env bash
# Builds the arm64 packages that Devuan does not have, or has with faults, into out/packages:
#   old-phone-rmtfs  gives the modem its settings, from files, read-only (no other mode exists in this build)
#   81voltd          lets the modem set up VoLTE through ModemManager
#   q6voiced         keeps the call sound path open during a call
#   jwm              Devuan's, with the fix in packages/patches/jwm for taps on the panel and for the clock
#   jgmenu           Devuan's, with the fix in packages/patches/jgmenu for taps outside an open sub-menu
#   long-press       Pivuan's, with the patch in packages/patches/long-press: it stands aside for the web browser
#   phone            our phone program (phone/phone.cpp): calls, texts, contacts, signal icon
#   player           Pivuan Player (apps/pivuan-player): music and videos
#   camera           Pivuan Camera (apps/pivuan-camera): photos and videos
#   modemmanager     Debian's, with the fixes in packages/patches/modemmanager
#   libcamera        Debian's 0.8 from backports, with this phone's camera sensors added, and only the parts for it
# The sources are in ~/third_party, or $THIRD_PARTY (docs/SOURCES.md). The tools live in out/build-root, made on the first run.
set -euo pipefail
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
src=${THIRD_PARTY:-$HOME/third_party}; deb=$src/debian-src
chroot=$root/out/build-root out=$root/out/packages
mirror=${MIRROR:-http://au.deb.devuan.org/merged}
arm() { "$root/tools/in-arm64.sh" "$@"; }
# Runs a shell command inside the build system, with the /dev and /proc that compilers expect. The mounts end with it.
inside() {
    arm sh -ec 'mount --rbind /dev "$0/dev"; mount -t proc proc "$0/proc"; exec chroot "$0" sh -ec "$1"' "$chroot" "$1"
}
want=("$@"); ((${#want[@]})) || want=(rmtfs 81voltd q6voiced phone player camera jwm jgmenu long-press modemmanager libcamera)
mkdir -p "$out" "$root/out/apt-cache"

if [[ ! -e $chroot/.ready ]]; then
    [[ ! -e $chroot ]] || arm rm -rf "$chroot"
    # systemd-dev and libsystemd-dev only hold files to build with; nothing of systemd goes to the phone.
    arm mmdebstrap --mode=root --architectures=arm64 --variant=buildd \
        --keyring=/usr/share/keyrings/devuan-archive-keyring.gpg --aptopt='APT::Install-Recommends "false"' \
        --include=ca-certificates,devscripts,equivs,debhelper,dh-sequence-gir,bash-completion,gettext,libdbus-1-dev,libgirepository1.0-dev,libglib2.0-dev,libgudev-1.0-dev,libmbim-glib-dev,libpolkit-gobject-1-dev,libqmi-glib-dev,libmm-glib-dev,meson,polkitd,python3-dbus,python3-gi,valac,xsltproc,dbus,libudev-dev,libelogind-dev,libqrtr-dev,libqrtr-glib-dev,pkgconf,libgtk-3-dev,libsqlite3-dev,libasound2-dev \
        excalibur "$chroot" "deb $mirror excalibur main" "deb $mirror excalibur-security main" "deb $mirror excalibur-updates main"
    arm cp /usr/share/keyrings/devuan-archive-keyring.gpg "$chroot/etc/apt/trusted.gpg.d/"
    touch "$chroot/.ready"
fi

for p in "${want[@]}"; do
    arm rm -rf "$chroot/build/$p"
    mkdir -p "$chroot/build/$p"; w=$chroot/build/$p
    case $p in
    rmtfs)
        tar -C "$w" --strip-components=1 -xf "$deb/rmtfs_1.1.orig.tar.gz"
        for f in "$root"/packages/patches/rmtfs/*.patch; do patch -d "$w" -p1 --batch --fuzz=0 <"$f"; done
        name=old-phone-rmtfs version=1.1+oldphone1 depends='libc6, libqrtr1, libudev1 | libeudev1'
        text='Settings server for the Qualcomm modem, read-only'
        build='make CFLAGS="-Wall -O2" rmtfs && install -D -m 755 -s rmtfs pkg/usr/lib/old-phone/rmtfs' ;;
    81voltd)
        cp -r "$src/81voltd/." "$w/"; rm -rf "$w/.git"
        name=81voltd version=1.2.0+oldphone1 depends='libc6, libglib2.0-0t64, libmm-glib0, libqmi-glib5, libqrtr1, libqrtr-glib0'
        text='IMS data service, which the modem needs for VoLTE'
        build='meson setup b --prefix=/usr --buildtype=release -Dc_std=gnu23 && ninja -C b && install -D -m 755 -s b/81voltd pkg/usr/bin/81voltd' ;;
    q6voiced)
        cp "$src/q6voiced/q6voiced.c" "$w/"
        for f in "$root"/packages/patches/q6voiced/*.patch; do patch -d "$w" -p1 --batch --fuzz=0 <"$f"; done
        name=q6voiced version=0.2.1+oldphone2 depends='libc6, libasound2t64, libdbus-1-3'
        text='Opens the call sound path when ModemManager reports a call'
        build='mkdir -p pkg/usr/bin && gcc -O2 -o pkg/usr/bin/q6voiced q6voiced.c $(pkgconf --cflags --libs dbus-1 alsa) && strip pkg/usr/bin/q6voiced' ;;
    phone)
        cp "$root/phone/phone.cpp" "$w/"
        name=old-phone-app version=0.17 depends='libc6, adwaita-icon-theme, sox, libsox-fmt-mp3, libstdc++6, libgtk-3-0t64, libx11-6, libxi6, libxtst6, libsqlite3-0, modemmanager, alsa-utils'
        text='Calls, texts and contacts, for ModemManager'
        build='mkdir -p pkg/usr/bin && g++ -std=c++17 -O2 -Wall -Wextra -o pkg/usr/bin/phone-app phone.cpp $(pkgconf --cflags --libs gtk+-3.0) -lsqlite3 -lX11 -lXext -lXi -lXtst && strip pkg/usr/bin/phone-app' ;;
    player)
        cp "$root"/apps/pivuan-player/pivuan-player{,.desktop} "$w/"
        name=pivuan-player version=1.0 depends='mpv, python3-gi, gir1.2-gtk-3.0, pulseaudio-utils'
        text='Music and videos on a phone, with buttons for a finger'
        build='install -D -m 755 pivuan-player pkg/usr/bin/pivuan-player && install -D -m 644 pivuan-player.desktop pkg/usr/share/applications/pivuan-player.desktop' ;;
    camera)
        cp "$root"/apps/pivuan-camera/* "$w/"
        name=pivuan-camera version=1.2 depends='libc6, libstdc++6, libgtk-3-0t64, libx11-6, libgstreamer1.0-0, libgstreamer-plugins-base1.0-0, gstreamer1.0-libcamera (>= 0.8), gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-gl, gstreamer1.0-alsa, gstreamer1.0-plugins-ugly, gstreamer1.0-libav'
        text='Photos and videos on a phone, with buttons for a finger'
        inside 'apt-get install -y --no-install-recommends libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev' >"$out/$p.log" 2>&1
        build='mkdir -p pkg/usr/bin && g++ -std=c++17 -O3 -Wall -Wextra -o pkg/usr/bin/pivuan-camera pivuan-camera.cpp $(pkgconf --cflags --libs gtk+-3.0 gio-unix-2.0 gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0 x11) && strip pkg/usr/bin/pivuan-camera && install -D -m 644 pivuan-camera.desktop pkg/usr/share/applications/pivuan-camera.desktop && install -D -m 644 pivuan-camera.svg pkg/usr/share/icons/hicolor/scalable/apps/pivuan-camera.svg' ;;
    long-press)
        cp -r "$src/pivuan/long-press/." "$w/"
        for f in "$root"/packages/patches/long-press/*.patch; do patch -d "$w" -p1 --batch --fuzz=0 <"$f"; done
        inside 'cd /build/long-press && make deb DEB_REVISION=1+oldphone1' >"$out/$p.log" 2>&1 || { tail -30 "$out/$p.log"; exit 1; }
        cp "$w"/build/pivuan-long-press_*.deb "$out/"
        continue ;;
    jwm)
        tar -C "$w" --strip-components=1 -xf "$src/jwm_2.4.6.orig.tar.gz"
        tar -C "$w" -xf "$src/jwm_2.4.6-2.debian.tar.xz"
        for f in "$root"/packages/patches/jwm/*.patch; do cp "$f" "$w/debian/patches/"; echo "${f##*/}" >>"$w/debian/patches/series"; done
        { printf 'jwm (2.4.6-2+oldphone2) excalibur; urgency=medium\n\n  * A quick tap on a tray button is not lost.\n  * The clock is drawn only when its text changes.\n\n -- old-phone <old-phone@localhost>  Tue, 29 Dec 2026 00:00:00 +0000\n\n'
          cat "$w/debian/changelog"; } >"$w/cl" && mv "$w/cl" "$w/debian/changelog"
        inside 'apt-get install -y --no-install-recommends libcairo2-dev libfribidi-dev libjpeg-dev libpango1.0-dev libpng-dev librsvg2-dev libxext-dev libxft-dev libxinerama-dev libxmu-dev libxpm-dev libxrender-dev autopoint quilt &&
                cd /build/jwm && QUILT_PATCHES=debian/patches quilt push -a && DEB_BUILD_OPTIONS="nocheck parallel='"$(nproc)"'" dpkg-buildpackage -b -uc -us' >"$out/$p.log" 2>&1 ||
            { tail -30 "$out/$p.log"; exit 1; }
        cp "$chroot/build/jwm_2.4.6-2+oldphone2_arm64.deb" "$out/"
        continue ;;
    jgmenu)
        tar -C "$w" --strip-components=1 -xf "$src/jgmenu_4.5.0.orig.tar.gz"
        rm -rf "${w:?}/debian"    # the author's own, for an older Debian
        tar -C "$w" -xf "$src/jgmenu_4.5.0-1.debian.tar.xz"
        mkdir -p "$w/debian/patches"
        for f in "$root"/packages/patches/jgmenu/*.patch; do cp "$f" "$w/debian/patches/"; echo "${f##*/}" >>"$w/debian/patches/series"; done
        { printf 'jgmenu (4.5.0-1+oldphone1) excalibur; urgency=medium\n\n  * A tap on the menu below an open sub-menu selects what was tapped.\n\n -- old-phone <old-phone@localhost>  Wed, 30 Dec 2026 00:00:00 +0000\n\n'
          cat "$w/debian/changelog"; } >"$w/cl" && mv "$w/cl" "$w/debian/changelog"
        inside 'apt-get install -y --no-install-recommends libxrandr-dev libcairo2-dev libpango1.0-dev librsvg2-dev libxml2-dev libmenu-cache-dev libxfce4panel-2.0-dev libxfce4ui-2-dev quilt &&
                cd /build/jgmenu && QUILT_PATCHES=debian/patches quilt push -a && DEB_BUILD_OPTIONS="nocheck parallel='"$(nproc)"'" dpkg-buildpackage -b -uc -us' >"$out/$p.log" 2>&1 ||
            { tail -30 "$out/$p.log"; exit 1; }
        cp "$chroot/build/jgmenu_4.5.0-1+oldphone1_arm64.deb" "$out/"
        continue ;;
    modemmanager)
        tar -C "$w" --strip-components=1 -xf "$deb/modemmanager_1.24.0.orig.tar.xz"
        tar -C "$w" -xf "$deb/modemmanager_1.24.0-1+deb13u1.debian.tar.xz"
        for f in "$root"/packages/patches/modemmanager/*.patch; do
            cp "$f" "$w/debian/patches/"; echo "${f##*/}" >>"$w/debian/patches/series"
        done
        (cd "$w" && QUILT_PATCHES=debian/patches quilt push -a >/dev/null 2>&1) ||
            for f in $(cat "$w/debian/patches/series"); do patch -d "$w" -p1 --batch --forward <"$w/debian/patches/$f"; done
        { printf 'modemmanager (1.24.0-1+deb13u1+oldphone1) excalibur; urgency=medium\n\n  * Local fixes, see packages/patches/modemmanager in the old-phone project.\n\n -- old-phone <old-phone@localhost>  Tue, 29 Dec 2026 00:00:00 +0000\n\n'
          cat "$w/debian/changelog"; } >"$w/cl" && mv "$w/cl" "$w/debian/changelog"
        # Devuan has no systemd-dev: name the udev folder, and leave out the unit files and the journal. Suspend
        # works through elogind's D-Bus interface, which is the same. -d: ignore that systemd-dev is missing.
        sed -i 's|-Dvapi=true|-Dvapi=true -Dudevdir=/usr/lib/udev -Dsystemdsystemunitdir=no -Dsystemd_journal=false|' "$w/debian/rules"
        sed -i '/usr\/lib\/systemd/d' "$w/debian/modemmanager.install"
        inside 'cd /build/modemmanager && DEB_BUILD_OPTIONS="nocheck nodoc parallel='"$(nproc)"'" DEB_BUILD_PROFILES="nocheck nodoc" dpkg-buildpackage -b -d -uc -us' >"$out/$p.log" 2>&1 ||
            { tail -30 "$out/$p.log"; exit 1; }
        cp "$chroot"/build/{modemmanager,libmm-glib0}_1.24.0-1+deb13u1+oldphone1_arm64.deb "$out/"
        continue ;;
    libcamera)
        tar -C "$w" --strip-components=1 -xf "$src/libcamera_0.8.0.orig.tar.gz"
        tar -C "$w" -xf "$src/libcamera_0.8.0-4~bpo13+1.debian.tar.xz"
        for f in "$root"/packages/patches/libcamera/*.patch; do cp "$f" "$w/debian/patches/"; echo "${f##*/}" >>"$w/debian/patches/series"; done
        { printf 'libcamera (0.8.0-4~bpo13+1+oldphone2) excalibur; urgency=medium\n\n  * Samsung S5KJN1 and S5K3L6, and only the parts for this phone.\n\n -- old-phone <old-phone@localhost>  Wed, 30 Dec 2026 00:00:00 +0000\n\n'
          cat "$w/debian/changelog"; } >"$w/cl" && mv "$w/cl" "$w/debian/changelog"
        # No Qt program, Python module, manuals or tests, and only the camera path of this chip.
        python3 -I - "$w/debian/control" <<'PY'
import re,sys
p=sys.argv[1]; parts=open(p).read().split('\n\n')
no=('libcamera-doc','libcamera-qcam','python3-libcamera','libcamera-dev')
open(p,'w').write('\n\n'.join(x for x in parts if not re.search(r'^Package: (%s)$'%'|'.join(no),x,re.M)))
PY
        sed -i -e 's/-Dqcam=enabled/-Dqcam=disabled/; s/-Dpycamera=enabled/-Dpycamera=disabled -Dpipelines=simple -Dipas=softisp/; s/-Dtest=true/-Dtest=false/' "$w/debian/rules"
        printf '\noverride_dh_missing:\n' >>"$w/debian/rules"
        sed -i '/lc-compliance/d' "$w/debian/libcamera-tools.install"    # a test, not built
        inside 'apt-get install -y --no-install-recommends dh-sequence-python3 libdrm-dev libdw-dev libevent-dev libgnutls28-dev libgstreamer-plugins-base1.0-dev libgstreamer1.0-dev libjpeg-dev libtiff-dev libudev-dev libyaml-dev libyuv-dev libegl-dev libgles-dev libgbm-dev openssl python3-jinja2 python3-ply python3-yaml quilt &&
                cd /build/libcamera && QUILT_PATCHES=debian/patches quilt push -a && DEB_BUILD_OPTIONS="nocheck nodoc parallel='"$(nproc)"'" DEB_BUILD_PROFILES="nocheck nodoc" dpkg-buildpackage -b -d -uc -us' >"$out/$p.log" 2>&1 ||
            { tail -30 "$out/$p.log"; exit 1; }
        rm -f "$out"/{libcamera,gstreamer1.0-libcamera}*.deb
        cp "$chroot"/build/{libcamera0.8,libcamera-ipa,libcamera-tools,libcamera-v4l2,gstreamer1.0-libcamera}_0.8.0-4~bpo13+1+oldphone2_arm64.deb "$out/"
        continue ;;
    *) echo "Unknown package: $p" >&2; exit 2 ;;
    esac
    mkdir -p "$w/pkg/DEBIAN"
    printf 'Package: %s\nVersion: %s\nArchitecture: arm64\nMaintainer: old-phone <old-phone@localhost>\nDepends: %s\nDescription: %s\n' \
        "$name" "$version" "$depends" "$text" >"$w/pkg/DEBIAN/control"
    inside "cd /build/$p; { $build; } || exit 1; dpkg-deb --root-owner-group -b pkg /build" >"$out/$p.log" 2>&1 ||
        { tail -30 "$out/$p.log"; exit 1; }
    cp "$chroot/build/${name}_${version}_arm64.deb" "$out/"
done
ls -l "$out"/*.deb
