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
sha256sums=('182142fed080cfb9d82b216c77328053ccc6e205751dff9760d0d006c3407c7c')
sha512sums=('55abb4d0f5d4d583fcaa62359b6d92bfbf9e73e671f5d3d52eb8df6ac99090458c98981b88a5263ea7e6daf35cdc58e396fd61f184af0c4708fa2a51d2ca3cd0')
b2sums=('d91dda093e6f5bb87d33519f1c8fc3cf49fc4a493c9bd5d419b320de4f1d3d4598fed3aea39438026664d69a88150f5d8b67e4a78efc625ae4beb149c1e4b99e')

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
