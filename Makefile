CC = gcc
STD = -std=gnu23
OPT = -O2 -pipe
FAST_OPT = -O3 -march=native -mtune=native -pipe
WARN = -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 -Wconversion -Wnull-dereference -Wstrict-prototypes -Wmissing-prototypes
HARDEN = -fstack-protector-strong -D_FORTIFY_SOURCE=3
DEBUG_CFLAGS = $(STD) -O0 -g3 -Wall -Wextra -Wpedantic -fsanitize=address,undefined
CFLAGS = $(STD) $(OPT) $(WARN) $(HARDEN)
LDFLAGS =
VERSION = 0.3
PREFIX ?= /usr
DESTDIR ?=
SHELLS ?= /etc/shells
LOGIN_SHELL = $(PREFIX)/bin/tinysh
OBJ = tinysh.o parser.o exec.o line.o
DOBJ = tinysh.dbg.o parser.dbg.o exec.dbg.o line.dbg.o
DIST_FILES = tinysh.c parser.c exec.c line.c tinysh.h line.h Makefile README.md

tinysh: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) $(OBJ) -o $@

fast:
	$(MAKE) OPT="$(FAST_OPT)" tinysh

tinysh-debug: $(DOBJ)
	$(CC) $(DEBUG_CFLAGS) $(DOBJ) -o $@

%.o: %.c tinysh.h line.h
	$(CC) $(CFLAGS) -c $< -o $@

%.dbg.o: %.c tinysh.h line.h
	$(CC) $(DEBUG_CFLAGS) -c $< -o $@

debug: tinysh-debug

install: tinysh
	install -Dm755 tinysh "$(DESTDIR)$(PREFIX)/bin/tinysh"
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

dist:
	rm -rf .dist-tmp && mkdir -p .dist-tmp/tinysh-$(VERSION) && cp $(DIST_FILES) .dist-tmp/tinysh-$(VERSION)/
	tar -C .dist-tmp -czf tinysh-$(VERSION).tar.gz tinysh-$(VERSION) && rm -rf .dist-tmp

clean:
	rm -f $(OBJ) $(DOBJ) tinysh tinysh-debug && rm -rf .dist-tmp

.PHONY: clean debug fast install install-local install-opt install-all dist
