# Faro for Linux -- how much of your Claude plan is left, on every computer you use.
# Copyright (C) 2026 Gabriel Castiglia. Licensed under the GNU GPL, version 2 only.
# SPDX-License-Identifier: GPL-2.0-only
#
#   make            builds build/bin/faro
#   make check      the self-test and the audit of the sources
#   make install    into PREFIX (/usr/local), or DESTDIR for a package
#   make deb        out/faro_<version>_<arch>.deb (tools/make_deb.sh)
#   make guides     the user guides in three languages (tools/make_guide.py), from the READMEs and
#                   the pictures in docs/images (taken with faro --demo and --picture: invented computers)

PREFIX  ?= /usr/local
APP_ID  := $(shell sed -n 's/^\#define APP_ID *"\([^"]*\)".*/\1/p' src/faro.h)
VERSION := $(shell sed -n 's/^\#define FARO_VERSION_STR *"\(.*\)"/\1/p' src/version.h)
DATE    := $(shell sed -n 's/^\#define FARO_DATE_STR *"\(.*\)"/\1/p' src/version.h)
COLOURS := night blue teal amber red purple

PKGS    := gtk4 gtk4-x11 json-glib-1.0 libsoup-3.0 gnutls x11
CFLAGS  ?= -O2 -g
# "override": these are needed also when CFLAGS is given on the command line, which += alone would ignore
override CFLAGS += -std=gnu11 -Wall -Wextra -Wno-unused-parameter $(shell pkg-config --cflags $(PKGS))
override CFLAGS += -D_FORTIFY_SOURCE=2 -fstack-protector-strong -fPIE
LDFLAGS += -pie -Wl,-z,relro -Wl,-z,now -Wl,--as-needed
LDLIBS  := $(shell pkg-config --libs $(PKGS)) -lm

SRC := src/faro.c src/config.c src/probe.c src/draw.c src/x11.c src/settings.c src/ping.c src/ping_ui.c src/layout.c src/net.c src/update.c src/selftest.c
OBJ := $(SRC:src/%.c=build/obj/%.o)

all: build/bin/faro

build/bin/faro: $(OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/obj/%.o: src/%.c src/faro.h src/ui_strings.h src/version.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Ibuild -c -o $@ $<

# the two probes, built into the program as strings
build/probes.h: src/probe_posix.py src/probe_windows.ps1 tools/embed_probes.py
	@mkdir -p build
	python3 tools/embed_probes.py $@ src/probe_posix.py src/probe_windows.ps1

build/obj/probe.o: build/probes.h

# the man page and the AppStream data take the version and date from src/version.h
build/%: data/%.in src/version.h
	@mkdir -p build
	sed -e 's/@VERSION@/$(VERSION)/g' -e 's/@DATE@/$(DATE)/g' $< > $@

check: all
	./build/bin/faro --selftest
	python3 tools/audit_sources.py

install: all build/faro.1 build/$(APP_ID).metainfo.xml
	install -Dm755 build/bin/faro $(DESTDIR)$(PREFIX)/bin/faro
	install -Dm644 assets/icons/faro-blue.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps/$(APP_ID).png
	for c in $(COLOURS); do install -Dm644 assets/icons/faro-$$c.png \
		$(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps/$(APP_ID).$$c.png; done
	install -Dm644 data/$(APP_ID).desktop $(DESTDIR)$(PREFIX)/share/applications/$(APP_ID).desktop
	install -Dm644 build/$(APP_ID).metainfo.xml $(DESTDIR)$(PREFIX)/share/metainfo/$(APP_ID).metainfo.xml
	install -Dm644 build/faro.1 $(DESTDIR)$(PREFIX)/share/man/man1/faro.1
	for f in docs/faro_guide_en.pdf docs/faro_guide_es.pdf docs/faro_guide_ja.pdf; do \
		[ -f $$f ] && install -Dm644 $$f $(DESTDIR)$(PREFIX)/share/doc/faro/$$(basename $$f) || true; done
	# straight into the system (not a package being staged): the menu and the icon show at once
	if [ -z "$(DESTDIR)" ]; then gtk-update-icon-cache -q -t -f $(PREFIX)/share/icons/hicolor 2>/dev/null || true; \
		update-desktop-database -q $(PREFIX)/share/applications 2>/dev/null || true; fi

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/faro $(DESTDIR)$(PREFIX)/share/applications/$(APP_ID).desktop \
	      $(DESTDIR)$(PREFIX)/share/metainfo/$(APP_ID).metainfo.xml $(DESTDIR)$(PREFIX)/share/man/man1/faro.1 \
	      $(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps/$(APP_ID).png
	for c in $(COLOURS); do rm -f $(DESTDIR)$(PREFIX)/share/icons/hicolor/256x256/apps/$(APP_ID).$$c.png; done
	rm -rf $(DESTDIR)$(PREFIX)/share/doc/faro

guides:
	python3 tools/make_guide.py

deb: all build/faro.1 build/$(APP_ID).metainfo.xml
	sh tools/make_deb.sh $(VERSION)

clean:
	rm -rf build out

.PHONY: all check install uninstall guides deb clean
