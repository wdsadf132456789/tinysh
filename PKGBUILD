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
sha256sums=('57a9010082914872a2efd2670dd9f3a94142572acb02f0736ee032d1712a5039')
sha512sums=('55350689dd1fde0609bbf88006243debf1e717327e31c5937ff31a9a4feee2ce8c2526086db000a9722cf8de98fce25ec779d20eb75a8ec24ee1af2f0aa9525a')
b2sums=('6434c3f74c766bf416e719e611d59465e161bab4624df69332c5f7c057fbd8bf42062032cd61b63b5f04dd2ee6254bbf4d87e65240bcd157ac56a6012e097253')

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
