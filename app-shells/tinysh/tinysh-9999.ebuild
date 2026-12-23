EAPI=8

inherit git-r3 toolchain-funcs

DESCRIPTION="Lightweight fish-flavoured shell with bash-style syntax"
HOMEPAGE="https://github.com/wdsadf132456789/tinysh"
EGIT_REPO_URI="https://github.com/wdsadf132456789/tinysh.git"

LICENSE="all-rights-reserved"
SLOT="0"

src_configure() {
	if ! ./configure --prefix="${EPREFIX}/usr" --cc="$(tc-getCC)"; then
		[ -f Makefile ] || die "configure failed and no Makefile was generated"
		ewarn "configure exited non-zero; normalizing Makefile tabs"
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
