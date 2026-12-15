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
sha256sums=('78cbab220483b9b43c6e5ffe0cebe184294887e4629ee98b29aac5fb06a3bdfb')
sha512sums=('748d52b17791caaaa51d2609bfd1e39bd096d333538225bd71938ba78351087dc669a597bdb43a0ae8a2b5eaef57b07b4b954a1941f965158a9ae98725e51591')
b2sums=('d6e2e92ff2ec2b4266d193486383c24c002096a60cdab9d6b2c7659966decde868af6f56ca967973577a66e371e89864dd0435c0b09eaa979e7ba772f451b679')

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
