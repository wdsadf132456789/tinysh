# Maintainer: tinysh contributors
pkgname=tinysh
pkgver=0.4
pkgrel=1
pkgdesc="Lightweight fish-flavoured shell with bash-style syntax"
url="https://github.com/wdsadf132456789/tinysh"
arch=('x86_64' 'aarch64' 'armv7h' 'i686')
license=('MIT')
install=tinysh.install
depends=('glibc')
makedepends=('gcc' 'make')
source=("$pkgname-$pkgver.tar.gz::https://github.com/wdsadf132456789/tinysh/archive/refs/tags/v$pkgver.tar.gz")
sha256sums=('5953fefe69c34ac89bb74b6077a26ce8aa578c6d0473c4c4db0345ae1ca015ca')
sha512sums=('24b6df4617c41822f8f89138382f54ab3074d24462a83f0834a13cd2bd0e620c913e0eef61b06febfee6f29a5a614a9389020c59495b1a265f0a02dae6792f86')
b2sums=('551bbc18611a5799c00d6055a28b6047fa3a87612f039e1a2358ef538be3eb237bc12f06b4d97ce9bbced988d94d4012aea2459a43ff8a0079c90246b025ba67')

build() {
  cd "$pkgname-$pkgver"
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
