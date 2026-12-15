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
sha256sums=('26946889fb3db5e739322f576c4860e7905b95ab4e18105c3136239a977e0bcf')
sha512sums=('9f690c536ed1eed8cfd402ff22065a2ef0927d8b96c7659178c4683a2d60f6f074ca2941cef1a1582e97eacbf27b9c77a2f5fc8389b27a4065b9b25fb49b5b18')
b2sums=('c3cac999074738bfeb15285645253c16d32471e350afed96f1569ac5fb6c05ae52e4fdbdbfb7ff485d799236f10f57db7dbc6e9943e879909b23591ce7f3ff13')

build() {
  cd "$pkgname-$pkgver"
  ./configure
  make
}

check() {
  cd "$pkgname-$pkgver"
  make check
}

package() {
  cd "$pkgname-$pkgver"
  make DESTDIR="$pkgdir" PREFIX=/usr install
}
