#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Runs a UI test program on a virtual display, with and without compositing.
# Usage: run-ui.sh PROGRAM [ARGS…]. Nothing touches the real display, clipboard, settings or session bus.
set -eu
XVFB=${XVFB:-Xvfb}
for tool in "$XVFB" xfwm4 dbus-run-session; do
  command -v "$tool" >/dev/null || { echo "check-ui: $tool not found (Debian: xvfb xfwm4 dbus-daemon)" >&2; exit 1; }
done

run () {
  mode=$1
  shift
  dir=$(mktemp -d)
  mkdir -p "$dir/home" "$dir/run"
  chmod 700 "$dir/run"
  "$XVFB" -displayfd 3 -screen 0 1280x900x24 -nolisten tcp 3>"$dir/display" 2>"$dir/xvfb.log" &
  xvfb=$!
  i=0
  while [ ! -s "$dir/display" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
  rc=0
  # LSan is off: GTK and fontconfig keep global allocations
  env -u WAYLAND_DISPLAY -u XAUTHORITY -u GTK_IM_MODULE -u GTK_MODULES \
    DISPLAY=":$(cat "$dir/display")" GDK_BACKEND=x11 NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory \
    HOME="$dir/home" XDG_RUNTIME_DIR="$dir/run" XDG_CONFIG_HOME="$dir/home/.config" \
    XDG_DATA_HOME="$dir/home/.local/share" XDG_CACHE_HOME="$dir/home/.cache" \
    LANGUAGE=en ASAN_OPTIONS=detect_leaks=0:abort_on_error=1 NUT_UI_TEST="$mode" \
    timeout 120 dbus-run-session -- sh -c '
      xfwm4 --compositor="$NUT_UI_TEST" >/dev/null 2>&1 &
      wm=$!
      "$@"; rc=$?
      kill $wm 2>/dev/null
      exit $rc' sh "$@" || rc=$?
  kill $xvfb 2>/dev/null || true
  wait $xvfb 2>/dev/null || true
  rm -rf "$dir"
  return $rc
}

# both at once, output one after the other
logs=$(mktemp -d)
run off "$@" >"$logs/off" 2>&1 & off=$!
run on "$@" >"$logs/on" 2>&1 & on=$!
status=0
wait $off || status=1
wait $on || status=1
echo "# compositing off"; cat "$logs/off"
echo "# compositing on"; cat "$logs/on"
rm -rf "$logs"
exit $status
