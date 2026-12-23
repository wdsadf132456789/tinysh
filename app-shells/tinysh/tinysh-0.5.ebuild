EAPI=8

inherit toolchain-funcs

DESCRIPTION="Lightweight fish-flavoured shell with bash-style syntax"
HOMEPAGE="https://github.com/wdsadf132456789/tinysh"
SRC_URI="https://github.com/wdsadf132456789/tinysh/archive/refs/tags/v${PV}.tar.gz -> ${P}.tar.gz"

LICENSE="all-rights-reserved"
SLOT="0"
KEYWORDS="~amd64 ~arm64 ~arm ~x86"

src_configure() {
	./configure --prefix="${EPREFIX}/usr" --cc="$(tc-getCC)"
}

src_compile() {
	emake
}

src_test() {
	emake check
}

src_install() {
	emake DESTDIR="${D}" PREFIX="${EPREFIX}/usr" install
}
