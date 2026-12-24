#!/bin/sh
# install.sh - installs the PureDarwin Xmas theme into /Library/Themes and turns it on
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
#   ./install.sh               for the current user
#   ./install.sh --all-users   as the default for every account (a user's own PDTheme still wins)
#
# Run it again at any time, it changes nothing that is already in place. uninstall.sh
# undoes it and brings back the theme and desktop picture that were set before.
set -e

NAME="PureDarwin Xmas"
HERE=$(cd "$(dirname "$0")" && pwd)
DEST="/Library/Themes/$NAME.theme"
ALL=0
[ "${1:-}" = "--all-users" ] && ALL=1

as_root() {
    if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi
}

# the bundle, swapped in whole so a half copied one is never seen
as_root mkdir -p /Library/Themes
as_root rm -rf "$DEST.new"
as_root cp -R "$HERE/$NAME.theme" "$DEST.new"
as_root rm -rf "$DEST"
as_root mv "$DEST.new" "$DEST"
as_root chmod -R a+rX "$DEST"

# the values before the first install, kept once so a second run does not record its own
remember() { # file domain key
    [ -f "$1" ] && return 0
    if v=$(defaults read "$2" "$3" 2>/dev/null); then printf '%s\n' "$v" > "$1"; else echo "<unset>" > "$1"; fi
}

if [ $ALL = 1 ]; then
    STATE="/Library/Themes/.$NAME.state"
    as_root mkdir -p "$STATE"
    [ -f "$STATE/PDTheme" ] || {
        v=$(defaults read /Library/Preferences/.GlobalPreferences PDTheme 2>/dev/null) || v="<unset>"
        printf '%s\n' "$v" | as_root tee "$STATE/PDTheme" > /dev/null
    }
    as_root defaults write /Library/Preferences/.GlobalPreferences PDTheme "$NAME"
    echo "$NAME is the default theme for every account, it shows from the next login"
else
    STATE="$HOME/Library/Application Support/$NAME"
    mkdir -p "$STATE"
    remember "$STATE/PDTheme" -g PDTheme
    remember "$STATE/DesktopPicture" org.puredarwin.Dock DesktopPicture
    defaults write -g PDTheme "$NAME"
    # the one picture of that name, a JPEG or a PNG
    for f in "$DEST/Desktop Pictures/$NAME".*; do
        if [ -f "$f" ]; then wallpaper set "$f" > /dev/null; fi
    done
    echo "$NAME is on, log out and back in to see it everywhere"
fi
