#!/bin/sh
# Faro -- builds the Debian package: out/faro_<version>_<arch>.deb
# Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
# SPDX-License-Identifier: GPL-2.0-only
#
# Run by "make deb" after the program is built. The library dependencies are worked out by
# dpkg-shlibdeps from what the program really links against; pkexec, which installs the
# updates, python3, which runs the probe here, and ssh, which reaches the other computers, are
# added by hand (timeout and sha256sum come with coreutils, which every Debian system has). cron,
# which runs the session pings, is recommended: Faro works without it.
set -eu

VERSION="$1"
ARCH="$(dpkg --print-architecture)"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
STAGE="$ROOT/build/deb"
PKG="$STAGE/faro"
OUT="$ROOT/out"

rm -rf "$STAGE"
mkdir -p "$PKG/DEBIAN" "$OUT"
make -C "$ROOT" install DESTDIR="$PKG" PREFIX=/usr >/dev/null

# stripped, as Debian expects; the man page compressed
strip --strip-unneeded --remove-section=.comment --remove-section=.note "$PKG/usr/bin/faro"
gzip -9n "$PKG/usr/share/man/man1/faro.1"

# copyright and changelog, in the places and forms Debian expects
DOC="$PKG/usr/share/doc/faro"
mkdir -p "$DOC"
cat > "$DOC/copyright" <<EOF
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: Faro
Source: https://github.com/Gabriel-Castiglia/faro-linux

Files: *
Copyright: 2026 Gabriel Castiglia
License: GPL-2.0-only
 This program is free software; you can redistribute it and/or modify it under the terms of
 the GNU General Public License, version 2, as published by the Free Software Foundation.
 .
 On Debian systems, the full text of the license is in /usr/share/common-licenses/GPL-2.
EOF
DATE="$(date -R -d "$(sed -n 's/^#define FARO_DATE_STR *"\(.*\)"/\1/p' "$ROOT/src/version.h") 12:00")"
printf 'faro (%s) stable; urgency=medium\n\n  * Faro %s for Linux. See CHANGELOG.md.\n\n -- Gabriel Castiglia <gabriel.castiglia@icloud.com>  %s\n' \
	"$VERSION" "$VERSION" "$DATE" | gzip -9n > "$DOC/changelog.gz"
cp "$ROOT/CHANGELOG.md" "$DOC/CHANGELOG.md"

# the dependencies: the program's own libraries, then the program that installs updates
mkdir -p "$STAGE/debian"
printf 'Source: faro\n\nPackage: faro\nArchitecture: any\n' > "$STAGE/debian/control"
DEPENDS="$(cd "$STAGE" && dpkg-shlibdeps -O -e"$PKG/usr/bin/faro" 2>/dev/null | sed -n 's/^shlibs:Depends=//p')"
DEPENDS="$DEPENDS, pkexec, python3, openssh-client"

SIZE="$(du -sk --exclude=DEBIAN "$PKG" | cut -f1)"
cat > "$PKG/DEBIAN/control" <<EOF
Package: faro
Version: $VERSION
Architecture: $ARCH
Maintainer: Gabriel Castiglia <gabriel.castiglia@icloud.com>
Installed-Size: $SIZE
Depends: $DEPENDS
Recommends: cron | cron-daemon
Section: utils
Priority: optional
Homepage: https://github.com/Gabriel-Castiglia/faro-linux
Description: how much of your Claude plan is left, on every computer you use
 Faro is a small desktop widget that shows, for each of your computers, how
 much of the Claude plan signed in there has been used: the 5-hour session,
 the week, and the weekly limit of a model when the plan has one. It measures
 this computer directly and the others over SSH. It reads the usage through an
 endpoint that Anthropic does not document; it is not made or endorsed by
 Anthropic. English, Spanish and Japanese; GTK 4.
EOF

find "$PKG" -type d -exec chmod 755 {} +
find "$PKG/usr/share" -type f -exec chmod 644 {} +
DEB="$OUT/faro_${VERSION}_${ARCH}.deb"
dpkg-deb --root-owner-group --build "$PKG" "$DEB" >/dev/null
echo "$DEB"
