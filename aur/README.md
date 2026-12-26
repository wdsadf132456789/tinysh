# AUR submission for `tinysh`

Ready-to-publish AUR package files for [tinysh](https://github.com/wdsadf132456789/tinysh).

- `PKGBUILD`, `.SRCINFO`, `tinysh.install`, `LICENSE` — the exact contents of the AUR git repository.
- Verified with `makepkg --printsrcinfo`, `makepkg --verifysource` (sha256/sha512/b2) and a full `makepkg` build + `make check`.
- `tinysh` is currently unclaimed in the AUR (`https://aur.archlinux.org/rpc/v5/info/tinysh` returns `resultcount: 0`).
- A git bundle of the prepared AUR `master` branch is available at `/home/who/tinysh-aur.bundle` (local, outside this repo).

## Publish to AUR (for an AUR maintainer / Trusted User)

```sh
git clone /home/who/tinysh-aur.bundle tinysh-aur
cd tinysh-aur
git remote add aur ssh://aur@aur.archlinux.org/tinysh.git
git push -u aur master
```

Or from this repository's `aur/` directory:

```sh
mkdir tinysh-aur && cd tinysh-aur
git init -b master
cp ../aur/{PKGBUILD,.SRCINFO,tinysh.install,LICENSE} .
makepkg --printsrcinfo > .SRCINFO
git add PKGBUILD .SRCINFO tinysh.install LICENSE
git commit -m 'Add tinysh 0.5'
git remote add aur ssh://aur@aur.archlinux.org/tinysh.git
git push -u aur master
```

Only the `master` branch is accepted by AUR, and `.SRCINFO` must be included in the pushed commit.

## Build locally without AUR

```sh
cd aur
makepkg -si
```

## Maintainer request (ready to send)

See [SUBMISSION.md](SUBMISSION.md).
