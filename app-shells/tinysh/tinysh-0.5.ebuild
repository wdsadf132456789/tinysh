EAPI=8

inherit toolchain-funcs

DESCRIPTION="Lightweight fish-flavoured shell with bash-style syntax"
HOMEPAGE="https://github.com/wdsadf132456789/tinysh"
SRC_URI="https://github.com/wdsadf132456789/tinysh/archive/refs/tags/v${PV}.tar.gz -> ${P}.tar.gz"

LICENSE="all-rights-reserved"
SLOT="0"
KEYWORDS="~amd64 ~arm64 ~arm ~x86"

src_configure() {
	# v0.5 configure ends with `sed -i` to convert \t escapes; some systems
	# have a broken sed binary that SIGILLs. The Makefile is already written
	# by then, so recover and normalize tabs.
	if ! ./configure --prefix="${EPREFIX}/usr" --cc="$(tc-getCC)"; then
		[ -f Makefile ] || die "configure failed and no Makefile was generated"
		ewarn "configure exited non-zero (likely broken sed); normalizing Makefile tabs"
	fi
	if [ -f Makefile ]; then
		awk '{gsub(/\\t/, "\t"); print}' Makefile > Makefile.tmp && mv -f Makefile.tmp Makefile || die
	fi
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
