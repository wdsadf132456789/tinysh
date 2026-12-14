CC = gcc
STD = -std=gnu23
OPT = -O2 -pipe
FAST_OPT = -O3 -march=native -mtune=native -pipe
WARN = -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wconversion -Wnull-dereference -Wstrict-prototypes -Wmissing-prototypes
HARDEN = -fstack-protector-strong -D_FORTIFY_SOURCE=3
DEBUG_CFLAGS = $(STD) -O0 -g3 -Wall -Wextra -Wpedantic -fsanitize=address,undefined
CFLAGS = $(STD) $(OPT) $(WARN) $(HARDEN)
LDFLAGS =
VERSION = 0.4.2
PREFIX ?= /usr
DESTDIR ?=
SHELLS ?= /etc/shells
PKGNAME ?= tinysh
DOCDIR = $(PREFIX)/share/doc/$(PKGNAME)
MANDIR ?= $(PREFIX)/share/man/man1
LOGIN_SHELL = $(PREFIX)/bin/tinysh
OBJ = tinysh.o parser.o exec.o line.o
DOBJ = tinysh.dbg.o parser.dbg.o exec.dbg.o line.dbg.o
DIST_FILES = tinysh.c parser.c exec.c line.c tinysh.h line.h Makefile README.md LICENSE tinysh.1

tinysh: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) $(OBJ) -o $@

fast:
	$(MAKE) -B OPT="$(FAST_OPT)" tinysh

tinysh-debug: $(DOBJ)
	$(CC) $(DEBUG_CFLAGS) $(DOBJ) -o $@

%.o: %.c tinysh.h line.h
	$(CC) $(CFLAGS) -c $< -o $@

%.dbg.o: %.c tinysh.h line.h
	$(CC) $(DEBUG_CFLAGS) -c $< -o $@

debug: tinysh-debug

install: tinysh
	install -Dm755 tinysh "$(DESTDIR)$(PREFIX)/bin/tinysh"
	install -Dm644 README.md "$(DESTDIR)$(DOCDIR)/README.md"
	install -Dm644 LICENSE "$(DESTDIR)$(PREFIX)/share/licenses/$(PKGNAME)/LICENSE"
	install -Dm644 tinysh.1 "$(DESTDIR)$(MANDIR)/tinysh.1"
	@if [ -z "$(DESTDIR)" ]; then \
		shells="$(SHELLS)"; \
		shell="$(LOGIN_SHELL)"; \
		if [ ! -e "$$shells" ]; then \
			mkdir -p "$$(dirname "$$shells")"; \
			: > "$$shells"; \
		fi; \
		if ! grep -qxF "$$shell" "$$shells"; then \
			printf '%s\n' "$$shell" >> "$$shells"; \
			echo "registered $$shell in $$shells"; \
		fi; \
	fi

install-local: tinysh
	install -Dm755 tinysh "$(HOME)/.local/tinysh"

install-opt: tinysh
	install -Dm755 tinysh "$(DESTDIR)/opt/tinysh"

install-all: install install-local install-opt

# Checks origin for updates; if behind, pulls, rebuilds, and reinstalls.
# UPDATE_PATHS controls where to install; UPDATE_FORCE=1 installs even if missing.
UPDATE_PATHS ?= "$(DESTDIR)$(PREFIX)/bin/tinysh" "$(HOME)/.local/tinysh" "/opt/tinysh"
UPDATE_FORCE ?= 0

update:
	@set -e; \
	if ! command -v git >/dev/null 2>&1; then \
		echo "update: git is required" >&2; exit 1; \
	fi; \
	branch=$$(git rev-parse --abbrev-ref HEAD 2>/dev/null || echo main); \
	remote=$${REMOTE:-origin}; \
	echo "checking for updates ($$remote/$$branch)..."; \
	git fetch "$$remote" "$$branch"; \
	local=$$(git rev-parse HEAD); \
	remote_head=$$(git rev-parse "$$remote/$$branch" 2>/dev/null || true); \
	if [ -z "$$remote_head" ]; then \
		echo "update: could not resolve $$remote/$$branch" >&2; exit 1; \
	fi; \
	if [ "$$local" = "$$remote_head" ]; then \
		echo "tinysh is already up to date ($$local)"; \
		exit 0; \
	fi; \
	echo "update available: $$local -> $$remote_head"; \
	git pull --ff-only "$$remote" "$$branch"; \
	rm -f $(OBJ) tinysh tinysh-debug; \
	$(MAKE) tinysh; \
	installed=0; \
	for p in $(UPDATE_PATHS); do \
		if [ -e "$$p" ] || [ "$(UPDATE_FORCE)" = "1" ]; then \
			install -Dm755 tinysh "$$p"; \
			echo "installed: $$p"; \
			installed=1; \
		fi; \
	done; \
	if [ "$$installed" -eq 0 ]; then \
		echo "built updated tinysh, but no existing install location was found."; \
		echo "Install with: sudo make install  |  make install-local  |  sudo make install-opt"; \
	fi

update-local:
	@$(MAKE) --no-print-directory update UPDATE_PATHS='"$(HOME)/.local/tinysh"' UPDATE_FORCE=1

check: tinysh
	@test "$$(./tinysh -c 'echo ok')" = "ok" || { echo "check failed: echo"; exit 1; }
	@./tinysh -c 'exit 3'; test $$? -eq 3 || { echo "check failed: exit status"; exit 1; }
	@test "$$(printf 'echo piped\n' | ./tinysh)" = "piped" || { echo "check failed: stdin"; exit 1; }
	@test "$$(./tinysh -c 'type cd')" = "cd is a tinysh builtin" || { echo "check failed: type builtin"; exit 1; }
	@./tinysh -c 'type definitely-not-a-command-xyz' >/dev/null 2>&1; test $$? -ne 0 || { echo "check failed: type missing"; exit 1; }
	@test "$$(printf 'echo hello \\\nworld\n' | ./tinysh)" = "hello world" || { echo "check failed: line continuation"; exit 1; }
	@./tinysh --version | grep -q "tinysh " || { echo "check failed: --version"; exit 1; }
	@./tinysh --help | grep -q "usage:" || { echo "check failed: --help"; exit 1; }
	@echo "all checks passed"

dist:
	rm -rf .dist-tmp && mkdir -p .dist-tmp/tinysh-$(VERSION) && cp $(DIST_FILES) .dist-tmp/tinysh-$(VERSION)/
	tar -C .dist-tmp -czf tinysh-$(VERSION).tar.gz tinysh-$(VERSION) && rm -rf .dist-tmp

help:
	@echo "tinysh build targets:"
	@echo "  make              release build (-O2)"
	@echo "  make fast         force rebuild with -O3 -march=native"
	@echo "  make debug        ASan/UBSan build"
	@echo "  make check        run smoke tests"
	@echo "  make install      install to PREFIX (default /usr)"
	@echo "  make install-local|install-opt|install-all"
	@echo "  make update       check git, pull/rebuild if needed, reinstall existing installs"
	@echo "  make update-local check git, pull/rebuild if needed, install to ~/.local/tinysh"
	@echo "  make dist         source tarball with LICENSE"
	@echo "  make clean"

clean:
	rm -f $(OBJ) $(DOBJ) tinysh tinysh-debug && rm -rf .dist-tmp

.PHONY: clean check debug fast help install install-local install-opt install-all update update-local dist
