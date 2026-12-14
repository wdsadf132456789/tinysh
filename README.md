# tinysh

A small, dependency-free shell that feels like bash but stays light.

tinysh is a single binary built from four small C files. It has the bash things
you reach for every day — quoting, variables, pipes, redirections, `&&`/`||`,
history, completion, a real prompt — without trying to be a full bash clone.

## Info

- **Name:** tinysh
- **Language:** C (GNU23, `-std=gnu23`)
- **License:** custom non-commercial license (see [`LICENSE`](LICENSE); not
  OSI-approved open source)
- **Type:** interactive + scripting shell
- **Target:** POSIX systems (Linux tested)
- **Binary:** single executable (`tinysh`), no runtime dependencies
- **History file:** `$TINYSH_HISTORY` or `~/.tinysh_history` (saved on exit)
- **Editor features:** raw-mode line editing, Fish-style syntax highlighting,
  inline history autosuggestions, `Ctrl-R` reverse search, tab completion, `PS2` continuation prompts
- **Key limits:** no job control (`fg`/`bg`/`jobs`), no command substitution,
  no arrays/functions/aliases/heredocs/history expansion

## Build

```sh
make          # release build -> ./tinysh
make fast     # optimized build (rebuilds with -O3 -march=native) -> ./tinysh
make debug    # ASan/UBSan build -> ./tinysh-debug
make check    # run smoke tests
make clean
```

There are no external libraries. C23 and a POSIX system are required.

To install the binary (and, in a package, the docs):

```sh
sudo make install                # -> /usr/bin/tinysh
make install-local               # -> ~/.local/tinysh (no sudo)
sudo make install-opt            # -> /opt/tinysh
sudo make install-all            # installs to /usr/bin, ~/.local, and /opt
sudo make update                 # check git for updates, rebuild, reinstall where installed
make update-local                # update and install to ~/.local/tinysh
make install DESTDIR=/tmp/root   # staged install (uses PREFIX/DESTDIR)
```

`make install` also appends `$(PREFIX)/bin/tinysh` to `/etc/shells` if it is
not already listed, so the shell can be selected with `chsh`. Staged installs
(`DESTDIR` set) skip this step.  The man page is installed as
`$(PREFIX)/share/man/man1/tinysh.1`; read it with `man tinysh`.

## Verify

After building, confirm the binary works:

```sh
./tinysh -c 'echo "tinysh ok"'
```

Expected output:

```text
tinysh ok
```

## Man page

Installed builds include `tinysh.1`, so `man tinysh` works after
`sudo make install` or `makepkg -si`. The man page is also published online at
<https://wdsadf132456789.github.io/tinysh/tinysh.1.html>.

## Arch package

A `PKGBUILD` is included. It builds from this git repository and installs the
binary to `/usr/bin/tinysh`:

```sh
makepkg -si        # builds the package and installs /usr/bin/tinysh
```

The package ships `tinysh.install`, which registers `/usr/bin/tinysh` in
`/etc/shells` on install/upgrade and removes the entry on uninstall.

`makepkg -f` builds the package without installing it. The result is
`tinysh-0.4.2-1-x86_64.pkg.tar.zst`.

The `PKGBUILD` builds from the release tarball for tag `v0.4.2` and pins it with
both SHA-256 and BLAKE2b checksums.

For a local checkout without makepkg:

```sh
sudo make install
```

## Run

```sh
./tinysh                 # interactive shell
./tinysh -c 'echo hi'    # run one command string
./tinysh script.sh       # run a script
printf 'echo hi\n' | ./tinysh
```

## What it does

**Interactive feel**

- Fish-style syntax highlighting while you type: commands green (red if not
  found), strings yellow, `$VAR` cyan, operators magenta, comments grey
- Inline history autosuggestions in grey; accept with Right, Ctrl-F, or End
- Ctrl-R reverse history search (repeat to cycle older matches)
- Cursor keys, Home/End, Delete, Ctrl-A/E/B/F, Ctrl-U/K/W, Ctrl-L
- Up/down history, persisted in `$TINYSH_HISTORY` or `~/.tinysh_history`
- Tab completion for commands (builtins + `$PATH`) and files
- Prompt shows the current directory, with a colored default
- Ctrl-C clears the current line
- No readline dependency

**Bash-flavoured syntax**

```sh
echo hello > out.txt
cat < out.txt | tr a-z A-Z
ls /nope 2> err.txt
echo both &> both.txt
make && echo ok || echo failed
sleep 5 &
echo "value: $HOME" 'literal $HOME' \$HOME
echo ${HOME} $? $$ $!
echo ~ ~/src
rm *.o
echo hi 2>&1 | wc -l
```

- `|`, `;`, `&&`, `||`, `&`
- Single quotes, double quotes, backslash escapes
- `$VAR`, `${VAR}`, `$?`, `$$`, `$!`, `~` and `~user`
- Unquoted expansions are field-split on whitespace and globbed
- Globbing with `*`, `?`, `[]`
- `<`, `>`, `>>`, `2>`, `2>>`, `2>&1`, `>&2`, `&>`, `&>>`
- `#` comments

**Builtins**

`cd` (including `cd -`), `pwd`, `exit`, `export`, `unset`, `history`,
`help`, `wait`, `type`, `true`, `false`.

`NAME=value` and `NAME=value OTHER=value` set exported variables. Command
prefix assignments such as `FOO=bar cmd` are not supported; use
`export FOO=bar` first.

**Prompt (`PS1`, `PS2`)**

The default primary prompt is a colored `\w \$ `. The continuation prompt
(`PS2`) defaults to `> ` and is used for `\` line continuations.

```sh
export PS1='\u@\h:\w\$ '
export PS2='... '
```

Supported escapes: `\w`, `\W`, `\u`, `\h`, `\H`, `\$`, `\n`, `\t`, `\d`,
`\!`, `\s`, `\e`, octal `\033`, and `\[`/`\]` (accepted and ignored).
`NO_COLOR` disables the colored default, syntax highlighting, and inline
autosuggestions.

## Limits

This is intentionally not full bash:

- No job control: `Ctrl-Z`, `fg`, `bg`, `jobs` are not implemented. Background
  jobs are placed in their own process group so terminal signals do not hit
  them, but `wait` is the only way to collect them (`%1`-style job specs are
  not supported).
- No command substitution `$(...)`, arithmetic `$((...))`, arrays, functions,
  aliases, `source`, here-documents, or history expansion (`!!`, `!$`).
- No positional parameters (`$1`, `$@`) or parameter-expansion operators such
  as `${VAR:-default}`.
- Interactive input supports `\` line continuation. The follow-up prompt uses
  `PS2` (default: `> `).
  Scripts and `-c` strings may also span lines and use `\` continuations.
- `IFS` is fixed to whitespace; no custom field separators.
- The line editor is ASCII-oriented. UTF-8 text displays, but cursor movement
  and deletion operate on bytes.
- Tab completion inserts names literally, so filenames containing spaces may
  need to be quoted manually.

## License

tinysh uses a custom source-available license: you may use, modify, and
redistribute the code (including forks), but you may not sell it. See
[`LICENSE`](LICENSE) for the full terms. This is not an OSI-approved
open-source license.

## Files

| File | Purpose |
| --- | --- |
| `tinysh.c` | REPL, prompt/`PS1`, `-c` and script modes |
| `parser.c` | tokenizer, quoting, expansion, redirections, lists |
| `exec.c` | pipelines, redirects, builtins, process handling |
| `line.c` | line editor, history, tab completion |
| `tinysh.h` | shared data structures and API |
| `line.h` | line editor API |
| `PKGBUILD` | Arch package recipe (builds tag `v0.4.2`) |
| `tinysh.install` | pacman hook for `/etc/shells` registration |
| `tinysh.1` | man page |
| `docs/` | HTML man page site published with GitHub Pages |
| `LICENSE` | custom tinysh license text |
