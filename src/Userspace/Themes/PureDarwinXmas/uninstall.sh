#!/bin/sh
# uninstall.sh - removes the PureDarwin Xmas theme and brings back what was set before it
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   ./uninstall.sh               for the current user
#   ./uninstall.sh --all-users   also the default for every account
#
# The bundle in /Library/Themes goes either way. Safe to run more than once.
set -e

NAME="PureDarwin Xmas"
DEST="/Library/Themes/$NAME.theme"
ALL=0
[ "${1:-}" = "--all-users" ] && ALL=1

as_root() {
    if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi
}

# put back one saved value, or take the key away when there was none
restore() { # file domain key [root]
    [ -f "$1" ] || return 0
    v=$(cat "$1")
    if [ "$v" = "<unset>" ]; then $4 defaults delete "$2" "$3" 2>/dev/null || true
    else $4 defaults write "$2" "$3" "$v"; fi
}

if [ $ALL = 1 ]; then
    STATE="/Library/Themes/.$NAME.state"
    restore "$STATE/PDTheme" /Library/Preferences/.GlobalPreferences PDTheme as_root
    as_root rm -rf "$STATE"
fi

STATE="$HOME/Library/Application Support/$NAME"
if [ -d "$STATE" ]; then
    restore "$STATE/PDTheme" -g PDTheme
    if [ -f "$STATE/DesktopPicture" ]; then
        v=$(cat "$STATE/DesktopPicture")
        if [ "$v" = "<unset>" ]; then wallpaper reset > /dev/null; else wallpaper set "$v" > /dev/null || wallpaper reset > /dev/null || true; fi
    fi
    rm -rf "$STATE"
elif [ "$(defaults read -g PDTheme 2>/dev/null)" = "$NAME" ]; then
    # no record of what came before, the default theme
    defaults delete -g PDTheme 2>/dev/null || true
fi

as_root rm -rf "$DEST" "$DEST.new"
# the folder too, when the theme was all that was in it
as_root rmdir /Library/Themes 2>/dev/null || true
echo "$NAME is removed, log out and back in to finish"
