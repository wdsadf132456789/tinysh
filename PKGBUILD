# Maintainer: tinysh contributors
pkgname=tinysh
pkgver=0.5
pkgrel=1
pkgdesc="Lightweight fish-flavoured shell with bash-style syntax"
url="https://github.com/wdsadf132456789/tinysh"
arch=('x86_64' 'aarch64' 'armv7h' 'i686')
license=('custom:tinysh')
install=tinysh.install
depends=('glibc')
makedepends=('gcc' 'make')
source=("$pkgname-$pkgver.tar.gz::https://github.com/wdsadf132456789/tinysh/archive/refs/tags/v$pkgver.tar.gz")
sha256sums=('f25ef8e3e2ac088377392eadbdf09e3f24293aa77feb4a8a84e3d9d19e2500af')
sha512sums=('c5b878fdca79d081bda9fa5f4b7ddc26ec2332199e1a59deecfa0ab15eb888d9b8ca383baa624bf80479a055c1b6ac4601539d471d24047fda8ee3be8cd883da')
b2sums=('f7d0a666409d48e4d904ad0851f91a2a5d48f3854c0eed7259605016c2a9e7cd80370071847e0cbc6141872d526eb13a23e86fbb97abbb037bcf9e9e6646624c')
# makepkg 7.x has no native b3sums array; check() verifies this via b3sum.
b3sums=('62ea0d9de7dd52e4423a8421662f3ba548d9a5c4a81af5c0e00333c1f91b6672')

prepare() {
  cd "$pkgname-$pkgver"
  # Nothing to patch for release tarballs; keep step explicit for packaging.
  :
}

build() {
  cd "$pkgname-$pkgver"
  ./configure --prefix=/usr
  make
}

check() {
  cd "$pkgname-$pkgver"
  make check

  # BLAKE3 is not verified by makepkg itself.  Verify it here when a real
  # b3sum (from the blake3 crate) is installed; skip otherwise so the package
  # still builds on systems without it.
  if command -v b3sum >/dev/null 2>&1 &&
     b3sum --version 2>&1 | grep -q '^b3sum'; then
    printf '%s  %s\n' "${b3sums[0]}" \
      "$srcdir/$pkgname-$pkgver.tar.gz" | b3sum --check --quiet
  fi
}

package() {
  cd "$pkgname-$pkgver"
  make DESTDIR="$pkgdir" PREFIX=/usr install
}
