#!/bin/sh
# Build a .deb package for tinysh with dpkg-deb.
# Usage: packaging/deb/build-deb.sh [OUTDIR]
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
OUTDIR=${1:-dist}
cd "$ROOT"

if [ ! -x ./tinysh ]; then
  if [ ! -f Makefile ]; then
    ./configure --prefix=/usr
  fi
  make tinysh
fi

VERSION=$(dpkg-parsechangelog -l debian/changelog -S Version 2>/dev/null || echo "0.5-1")
ARCH=$(dpkg --print-architecture)
PKG=tinysh
STAGE=packaging/deb/.stage

rm -rf "$STAGE"
mkdir -p "$STAGE/DEBIAN" \
         "$STAGE/usr/bin" \
         "$STAGE/usr/share/man/man1" \
         "$STAGE/usr/share/doc/$PKG"

install -m755 tinysh "$STAGE/usr/bin/tinysh"
install -m644 tinysh.1 "$STAGE/usr/share/man/man1/tinysh.1"
gzip -9n "$STAGE/usr/share/man/man1/tinysh.1"
install -m644 README.md "$STAGE/usr/share/doc/$PKG/README.md"
install -m644 LICENSE "$STAGE/usr/share/doc/$PKG/LICENSE"
install -m644 debian/copyright "$STAGE/usr/share/doc/$PKG/copyright"
gzip -9n -c debian/changelog > "$STAGE/usr/share/doc/$PKG/changelog.Debian.gz"

cat > "$STAGE/DEBIAN/control" <<EOF
Package: $PKG
Version: $VERSION
Architecture: $ARCH
Maintainer: tinysh contributors <wdsadf132456789@users.noreply.github.com>
Installed-Size: $(du -sk "$STAGE/usr" | cut -f1)
Depends: libc6
Section: shells
Priority: optional
Homepage: https://github.com/wdsadf132456789/tinysh
Description: small fish-flavoured, bash-like shell
 tinysh is a small, dependency-free interactive and scripting shell.
 It provides the everyday bash features (quoting, variables, pipelines,
 redirections, command lists, globbing) with a fish-style line editor.
EOF

cat > "$STAGE/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = configure ]; then
  if [ ! -e /etc/shells ]; then
    : > /etc/shells
  fi
  if ! grep -qxF /usr/bin/tinysh /etc/shells; then
    printf '%s\n' /usr/bin/tinysh >> /etc/shells
  fi
fi
exit 0
EOF

cat > "$STAGE/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = remove ] || [ "$1" = purge ]; then
  if [ -e /etc/shells ]; then
    sed -i '\|^/usr/bin/tinysh$|d' /etc/shells
  fi
fi
exit 0
EOF

chmod 755 "$STAGE/DEBIAN/postinst" "$STAGE/DEBIAN/postrm"

mkdir -p "$OUTDIR"
DEB="$OUTDIR/${PKG}_${VERSION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "$STAGE" "$DEB" >/dev/null
rm -rf "$STAGE"
echo "built $DEB"
