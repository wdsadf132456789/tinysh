# Maintainer: tinysh contributors
pkgname=tinysh
pkgver=0.4.1
pkgrel=1
pkgdesc="Lightweight fish-flavoured shell with bash-style syntax"
url="https://github.com/wdsadf132456789/tinysh"
arch=('x86_64' 'aarch64' 'armv7h' 'i686')
license=('custom:tinysh')
install=tinysh.install
depends=('glibc')
makedepends=('gcc' 'make')
source=("$pkgname-$pkgver.tar.gz::https://github.com/wdsadf132456789/tinysh/archive/refs/tags/v$pkgver.tar.gz")
sha256sums=('b1804a2d4c0c834cb7569cc0576ed5cab600b7d808075d32f9063c10c0a7514a')
sha512sums=('7a1707aa605985d02a647f92d529f672dd4a95110c6b0336d38d6b830723fa4e22b51c671bf1ade4574f18f3bdaa4c313057cf72b03db522095fbe0a31185f9b')
b2sums=('eef51766be7e64c1ce83dc8bb8e4bc7709ea8b96cbe20ba6eb0ac20fc9ec9d64fb0cf6b9823050f386095986d4c729c1f779dfec3049a755e4dd2926a6534221')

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
