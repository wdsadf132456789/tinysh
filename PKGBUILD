# Maintainer: tinysh contributors
pkgname=tinysh
pkgver=0.3
pkgrel=1
pkgdesc="Lightweight fish-flavoured shell with bash-style syntax"
arch=('x86_64' 'aarch64' 'armv7h' 'i686')
license=('unknown')
install=tinysh.install
depends=('glibc')
makedepends=('gcc' 'make' 'git')
source=("$pkgname::git+https://github.com/wdsadf132456789/tinysh.git#tag=v$pkgver")
sha256sums=('SKIP')

build() {
  cd "$pkgname"
  ./configure
  make
}

package() {
  cd "$pkgname"
  make DESTDIR="$pkgdir" PREFIX=/usr install
  install -Dm644 README.md "$pkgdir/usr/share/doc/$pkgname/README.md"
}
