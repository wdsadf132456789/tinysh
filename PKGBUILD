# Maintainer: tinysh contributors
pkgname=tinysh
pkgver=0.4.2
pkgrel=1
pkgdesc="Lightweight fish-flavoured shell with bash-style syntax"
url="https://github.com/wdsadf132456789/tinysh"
arch=('x86_64' 'aarch64' 'armv7h' 'i686')
license=('custom:tinysh')
install=tinysh.install
depends=('glibc')
makedepends=('gcc' 'make')
source=("$pkgname-$pkgver.tar.gz::https://github.com/wdsadf132456789/tinysh/archive/refs/tags/v$pkgver.tar.gz")
sha256sums=('19878500bbbd1ee0fe2d314c238f851f7844f549eb890c9c8f1f104e4c2bb010')
sha512sums=('c826da6f1ded3e13e339e8f6564acbe8b8d11c81136019c655f9468e31f49165cabc44867e75947485a6ae25dd45ccd6dc19d2bc7de0caa783957fde23e95666')
b2sums=('c31a1e71831641a1dd62a7cd27b8b6271b87273cf16d816252c51a9ba29a755a5c678e9fc85aff357e7b265af68ecbaa7e68fb25be35ec07fe2514071f724a48')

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
