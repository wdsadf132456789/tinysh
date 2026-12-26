# Request for an AUR maintainer / co-maintainer: `tinysh`

Hello,

I would like to publish `tinysh` in the AUR, but AUR account registration is blocked
from my network (Anubis bot check / IP restriction), so I cannot push the package
myself. I am looking for an AUR user or Trusted User willing to submit it (and,
if possible, add me as a co-maintainer once I can register, or forward updates to
this GitHub repository).

## Package details

- **pkgname:** `tinysh` (not in AUR or official repos: `aur.archlinux.org/rpc/v5/info/tinysh` → `resultcount: 0`)
- **pkgver / pkgrel:** `0.5` / `1`
- **Description:** Lightweight fish-flavoured shell with bash-style syntax
- **Upstream:** https://github.com/wdsadf132456789/tinysh
- **License:** `custom:tinysh` (tinysh License 1.0 — use/modify/redistribute/fork allowed, selling not allowed)
- **Architectures:** `x86_64`, `aarch64`, `armv7h`, `i686`
- **Dependencies:** `glibc` (`makedepends`: `gcc`, `make`)
- **Source:** `https://github.com/wdsadf132456789/tinysh/archive/refs/tags/v0.5.tar.gz` with pinned `sha256sums`, `sha512sums`, `b2sums`, and an optional `b3sum` check in `check()`.
- **Install helper:** `tinysh.install` registers `/usr/bin/tinysh` in `/etc/shells` on install/upgrade and removes it on uninstall.

## Packaging files

In this repository under `aur/`: `PKGBUILD`, `.SRCINFO`, `tinysh.install`, `LICENSE`
(a prepared AUR `master` git bundle is also available locally at `/home/who/tinysh-aur.bundle`).

Validated with:

- `makepkg --printsrcinfo` (`.SRCINFO` up to date)
- `makepkg --verifysource` (sha256/sha512/b2 checks passed)
- full `makepkg` run: `prepare()`, `build()`, `check()` (`make check`: all checks passed), `package()`, `.pkg.tar.zst` created and inspected.

## Where to ask

- **aur-general mailing list:** subscribe at https://lists.archlinux.org/listinfo/aur-general and post with subject `Request for maintainer: tinysh` (the AUR submission guidelines specifically recommend posting PKGBUILDs there for review).
- **IRC:** `#archlinux-aur` on Libera.Chat (no account needed).
- **Arch Forums:** "AUR Issues, Discussion & PKGBUILD Requests" — https://bbs.archlinux.org/viewforum.php?id=47

Thanks!
