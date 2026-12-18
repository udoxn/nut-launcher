PREFIX     ?= /usr
LIBDIR     ?= $(shell pkg-config --variable=libdir libxfce4panel-2.0)
LOCALEDIR  ?= $(PREFIX)/share/locale
PLUGIN_DIR  = $(DESTDIR)$(LIBDIR)/xfce4/panel/plugins
DESKTOP_DIR = $(DESTDIR)$(PREFIX)/share/xfce4/panel/plugins
ICON_ROOT   = $(DESTDIR)$(PREFIX)/share/icons/hicolor
ICON_DIR    = $(ICON_ROOT)/scalable/apps

PACKAGE     = nut-launcher
PKGS_CORE   = gtk+-3.0 gio-unix-2.0 x11
PKGS_PLUGIN = $(PKGS_CORE) libxfce4panel-2.0 libxfce4util-1.0 libxfconf-0

CFLAGS ?= -O2 -g
CFLAGS += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -fPIC \
          -D_FORTIFY_SOURCE=2 -fstack-protector-strong \
          -DGETTEXT_PACKAGE=\"$(PACKAGE)\" -DLOCALEDIR=\"$(LOCALEDIR)\" \
          -DNUT_LINGUAS=\"$(LINGUAS)\"
LDFLAGS += -Wl,-z,relro,-z,now -Wl,--as-needed

CORE_SRC = src/match.c src/calc.c src/history.c src/apps.c src/files.c src/icon.c \
           src/windows.c src/clip.c src/timer.c src/i18n.c src/emoji.c src/launcher.c
CORE_OBJ = $(CORE_SRC:.c=.o)

LINGUAS  = $(shell cat po/LINGUAS)
MO_FILES = $(LINGUAS:%=po/%.mo)
DESKTOP  = data/nut-launcher.desktop

all: libnut-launcher.so nut-launcher-test $(MO_FILES) $(DESKTOP) po/locale

src/%.o: src/%.c src/nut.h
	$(CC) $(CFLAGS) $(shell pkg-config --cflags $(PKGS_PLUGIN)) -c $< -o $@

libnut-launcher.so: $(CORE_OBJ) src/plugin.o
	$(CC) -shared $(LDFLAGS) -o $@ $^ $(shell pkg-config --libs $(PKGS_PLUGIN)) -lm

nut-launcher-test: $(CORE_OBJ) src/standalone.o
	$(CC) $(LDFLAGS) -o $@ $^ $(shell pkg-config --libs $(PKGS_CORE)) -lm

# --- translations -----------------------------------------------------------

po/%.mo: po/%.po
	msgfmt --check -o $@ $<

$(DESKTOP): $(DESKTOP).in $(LINGUAS:%=po/%.po)
	msgfmt --desktop --template=$< -d po -o $@

# locale tree for running the uninstalled build: NUT_LOCALEDIR=po/locale
po/locale: $(MO_FILES)
	for l in $(LINGUAS); do install -Dm644 po/$$l.mo po/locale/$$l/LC_MESSAGES/$(PACKAGE).mo; done
	touch $@

# regenerate the template after changing strings, then merge into each .po
pot:
	xgettext --from-code=UTF-8 --add-comments=TRANSLATORS --package-name=$(PACKAGE) \
	  --keyword=_ --keyword=N_ --keyword=g_dngettext:2,3 \
	  --files-from=po/POTFILES -o po/$(PACKAGE).pot

update-po: pot
	for l in $(LINGUAS); do msgmerge --update --backup=none po/$$l.po po/$(PACKAGE).pot; done

# --- install ----------------------------------------------------------------

install: libnut-launcher.so $(MO_FILES) $(DESKTOP)
	install -Dm644 libnut-launcher.so $(PLUGIN_DIR)/libnut-launcher.so
	install -Dm644 $(DESKTOP) $(DESKTOP_DIR)/nut-launcher.desktop
	install -Dm644 data/icons/nut-launcher-symbolic.svg $(ICON_DIR)/nut-launcher-symbolic.svg
	for l in $(LINGUAS); do \
	  install -Dm644 po/$$l.mo $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/$(PACKAGE).mo; done
	# refresh the icon cache on real installs only (not when staging with DESTDIR)
	if [ -z "$(DESTDIR)" ]; then gtk-update-icon-cache -q -t -f $(ICON_ROOT) 2>/dev/null || true; fi

uninstall:
	rm -f $(PLUGIN_DIR)/libnut-launcher.so $(DESKTOP_DIR)/nut-launcher.desktop \
	      $(ICON_DIR)/nut-launcher-symbolic.svg
	for l in $(LINGUAS); do rm -f $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/$(PACKAGE).mo; done

clean:
	rm -rf src/*.o libnut-launcher.so nut-launcher-test po/*.mo po/locale $(DESKTOP)

.PHONY: all install uninstall clean pot update-po
