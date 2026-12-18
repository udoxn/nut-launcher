PREFIX     ?= /usr
LIBDIR     ?= $(shell pkg-config --variable=libdir libxfce4panel-2.0)
PLUGIN_DIR  = $(DESTDIR)$(LIBDIR)/xfce4/panel/plugins
DESKTOP_DIR = $(DESTDIR)$(PREFIX)/share/xfce4/panel/plugins
ICON_ROOT   = $(DESTDIR)$(PREFIX)/share/icons/hicolor
ICON_DIR    = $(ICON_ROOT)/scalable/apps

PKGS_CORE   = gtk+-3.0 gio-unix-2.0 x11
PKGS_PLUGIN = $(PKGS_CORE) libxfce4panel-2.0 libxfce4util-1.0 libxfconf-0

CFLAGS ?= -O2 -g
CFLAGS += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -fPIC \
          -D_FORTIFY_SOURCE=2 -fstack-protector-strong
LDFLAGS += -Wl,-z,relro,-z,now -Wl,--as-needed

CORE_SRC = src/match.c src/calc.c src/history.c src/apps.c src/files.c src/icon.c src/windows.c src/clip.c src/timer.c src/launcher.c
CORE_OBJ = $(CORE_SRC:.c=.o)

all: libnut-launcher.so nut-launcher-test

src/%.o: src/%.c src/nut.h
	$(CC) $(CFLAGS) $(shell pkg-config --cflags $(PKGS_PLUGIN)) -c $< -o $@

libnut-launcher.so: $(CORE_OBJ) src/plugin.o
	$(CC) -shared $(LDFLAGS) -o $@ $^ $(shell pkg-config --libs $(PKGS_PLUGIN)) -lm

nut-launcher-test: $(CORE_OBJ) src/standalone.o
	$(CC) $(LDFLAGS) -o $@ $^ $(shell pkg-config --libs $(PKGS_CORE)) -lm

install: libnut-launcher.so
	install -Dm644 libnut-launcher.so $(PLUGIN_DIR)/libnut-launcher.so
	install -Dm644 data/nut-launcher.desktop $(DESKTOP_DIR)/nut-launcher.desktop
	install -Dm644 data/icons/nut-launcher-symbolic.svg $(ICON_DIR)/nut-launcher-symbolic.svg
	-gtk-update-icon-cache -q -t -f $(ICON_ROOT) 2>/dev/null || true

uninstall:
	rm -f $(PLUGIN_DIR)/libnut-launcher.so $(DESKTOP_DIR)/nut-launcher.desktop $(ICON_DIR)/nut-launcher-symbolic.svg

clean:
	rm -f src/*.o libnut-launcher.so nut-launcher-test

.PHONY: all install uninstall clean
