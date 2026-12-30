#!/bin/sh
# Build an .rpm package for tinysh.
# Usage: packaging/rpm/build-rpm.sh [OUTDIR]
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
OUTDIR=${1:-dist}
cd "$ROOT"

if ! command -v rpmbuild >/dev/null 2>&1; then
  echo "build-rpm: rpmbuild is not installed." >&2
  echo "Install rpm-build (Fedora/RHEL/openSUSE) or rpm-tools, then run 'make rpm' again." >&2
  exit 1
fi

VERSION=$(sed -n 's/^#define TINYSH_VERSION "\([^"]*\)".*/\1/p' tinysh.h | head -n 1)
[ -n "$VERSION" ] || VERSION=0.5

TOPDIR=$ROOT/packaging/rpm/.rpmbuild
rm -rf "$TOPDIR"
mkdir -p "$TOPDIR/BUILD" "$TOPDIR/RPMS" "$TOPDIR/SOURCES" "$TOPDIR/SPECS" "$TOPDIR/SRPMS"

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM
mkdir -p "$TMP/tinysh-$VERSION"
for f in tinysh.c parser.c exec.c line.c tinysh.h line.h configure README.md LICENSE tinysh.1; do
  [ -f "$f" ] && cp "$f" "$TMP/tinysh-$VERSION/"
done
tar -C "$TMP" -czf "$TOPDIR/SOURCES/tinysh-$VERSION.tar.gz" "tinysh-$VERSION"

rpmbuild -bb \
  --define "_topdir $TOPDIR" \
  "$ROOT/packaging/rpm/tinysh.spec"

mkdir -p "$OUTDIR"
rm -f "$OUTDIR"/tinysh-"$VERSION"-*.rpm
cp "$TOPDIR"/RPMS/*/tinysh-"$VERSION"-*.rpm "$OUTDIR"/
echo "built $(ls "$OUTDIR"/tinysh-"$VERSION"-*.rpm | head -n 1)"
