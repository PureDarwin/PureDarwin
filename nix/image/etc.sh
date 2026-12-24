# etc.sh - /etc: services, hosts, the shells' startup files and the console's getty
# shellcheck shell=bash

cp "$PD_IANA_ETC/etc/services" $staging/etc/services
cp "$PD_IANA_ETC/etc/protocols" $staging/etc/protocols
cat > $staging/etc/hosts <<'EOF'
127.0.0.1	localhost puredarwin
::1		localhost puredarwin
EOF
cat > $staging/etc/fstab <<'EOF'
#
# Static filesystem mount table. The root filesystem is mounted by the kernel
# using the boot-uuid/boot-args, so it deliberately has no entry here.
#
EOF
cat > $staging/etc/profile <<'EOF'
export PATH="/bin:/sbin:/usr/bin:/usr/sbin${PD_SHELL_PATH:+:$PD_SHELL_PATH}"
export TERM=${TERM:-vt220}
export SHELL=${SHELL:-/bin/zsh}
# login sets these, a shell started without them takes them from the user it runs as
_pd_uid=$(id -u 2>/dev/null)
[ -n "$USER" ] || USER=$(id -un 2>/dev/null)
export USER=${USER:-root}
export LOGNAME=${LOGNAME:-$USER}
[ -n "$HOME" ] || eval "HOME=~$USER"
case $HOME in ""|"~"*) HOME=/ ;; esac
export HOME
export FONTCONFIG_FILE=${FONTCONFIG_FILE:-/etc/fonts/fonts.conf}
export XDG_CONFIG_DIRS=${XDG_CONFIG_DIRS:-/etc}
export XDG_DATA_DIRS=${XDG_DATA_DIRS:-/usr/share:/share}
export XLOCALEDIR=${XLOCALEDIR:-/usr/share/X11/locale}
export XCURSOR_PATH=${XCURSOR_PATH:-/usr/share/icons}
export XCURSOR_THEME=${XCURSOR_THEME:-DMZ-White}
export NO_AT_BRIDGE=${NO_AT_BRIDGE:-1}
export GDK_PIXBUF_MODULE_FILE=${GDK_PIXBUF_MODULE_FILE:-/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache}
export GTK_A11Y=${GTK_A11Y:-none}
# root's runtime directory is made by whatever needs it, a user's by loginwindow
if [ -z "$XDG_RUNTIME_DIR" ] && [ -n "$_pd_uid" ] && { [ "$_pd_uid" = 0 ] || [ -d "/var/run/user/$_pd_uid" ]; }; then
  export XDG_RUNTIME_DIR=/var/run/user/$_pd_uid
fi
if [ "$_pd_uid" = 0 ]; then PS1='# '; else PS1='$ '; fi
unset _pd_uid
# the text install drive says how to install, once: root's .profile reads this file again
if [ -z "$_pd_howto" ] && [ -f /.pd-install-media ] && [ -r /usr/share/pdinstall/howto ]; then
  case $- in *i*) cat /usr/share/pdinstall/howto ;; esac
  _pd_howto=shown
fi
EOF
cat > $staging/etc/zshenv <<'EOF'
export PATH=${PATH:-/bin:/sbin:/usr/bin:/usr/sbin}
export TERM=${TERM:-vt220}
export SHELL=${SHELL:-/bin/zsh}
export USER=${USER:-${USERNAME:-root}}
export LOGNAME=${LOGNAME:-$USER}
[[ -n $HOME ]] || eval "HOME=~$USER"
[[ $HOME == /* ]] || HOME=/
export HOME
export FONTCONFIG_FILE=${FONTCONFIG_FILE:-/etc/fonts/fonts.conf}
export XDG_CONFIG_DIRS=${XDG_CONFIG_DIRS:-/etc}
export XDG_DATA_DIRS=${XDG_DATA_DIRS:-/usr/share:/share}
export XLOCALEDIR=${XLOCALEDIR:-/usr/share/X11/locale}
export XCURSOR_PATH=${XCURSOR_PATH:-/usr/share/icons}
export XCURSOR_THEME=${XCURSOR_THEME:-DMZ-White}
export NO_AT_BRIDGE=${NO_AT_BRIDGE:-1}
export GDK_PIXBUF_MODULE_FILE=${GDK_PIXBUF_MODULE_FILE:-/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache}
export GTK_A11Y=${GTK_A11Y:-none}
if [[ -z $XDG_RUNTIME_DIR && ( $UID == 0 || -d /var/run/user/$UID ) ]]; then
  export XDG_RUNTIME_DIR=/var/run/user/$UID
fi
EOF
cat > $staging/etc/zprofile <<'EOF'
test -r /etc/profile && . /etc/profile
# login does not make a runtime directory, the desktop's session does. A console or ssh login makes the
# same one loginwindow would, /var/run/user is sticky and world-writable for that (pd-dbus-launch)
if (( UID != 0 )) && [[ ! -w ${XDG_RUNTIME_DIR:-/nonexistent} ]]; then
  XDG_RUNTIME_DIR=/var/run/user/$UID
  mkdir -m 700 $XDG_RUNTIME_DIR 2>/dev/null
  if [[ -O $XDG_RUNTIME_DIR && -w $XDG_RUNTIME_DIR ]]; then export XDG_RUNTIME_DIR; else unset XDG_RUNTIME_DIR; fi
fi
EOF
cat > $staging/etc/zshrc <<'EOF'
# /etc/zshrc: interactive zsh setup for every user
[[ -o interactive ]] || return

# history, appended as commands run so concurrent shells keep each other's lines
HISTFILE=${ZDOTDIR:-$HOME}/.zsh_history
HISTSIZE=10000
SAVEHIST=10000
setopt extended_history inc_append_history hist_ignore_dups hist_ignore_space hist_reduce_blanks
setopt interactive_comments no_beep

# emacs editing, plus what terminals send for the editing keys in either cursor-key mode
bindkey -e
bindkey '^?' backward-delete-char
bindkey '^H' backward-delete-char
bindkey '^[[3~' delete-char
bindkey '^[[3;5~' kill-word
bindkey '^[[2~' overwrite-mode
bindkey '^[[Z' reverse-menu-complete
bindkey '^[[5~' beginning-of-buffer-or-history
bindkey '^[[6~' end-of-buffer-or-history
autoload -Uz up-line-or-beginning-search down-line-or-beginning-search
zle -N up-line-or-beginning-search
zle -N down-line-or-beginning-search
for seq in '^[[A' '^[OA'; do bindkey $seq up-line-or-beginning-search; done
for seq in '^[[B' '^[OB'; do bindkey $seq down-line-or-beginning-search; done
for seq in '^[[D' '^[OD'; do bindkey $seq backward-char; done
for seq in '^[[C' '^[OC'; do bindkey $seq forward-char; done
for seq in '^[[H' '^[OH' '^[[1~' '^[[7~'; do bindkey $seq beginning-of-line; done
for seq in '^[[F' '^[OF' '^[[4~' '^[[8~'; do bindkey $seq end-of-line; done
for seq in '^[[1;5D' '^[[1;3D' '^[^[[D'; do bindkey $seq backward-word; done
for seq in '^[[1;5C' '^[[1;3C' '^[^[[C'; do bindkey $seq forward-word; done
unset seq

# colours for ls and grep, BSD and GNU-style tools alike
export CLICOLOR=1
export LS_COLORS='di=1;34:ln=1;36:so=1;35:pi=33:ex=1;32:bd=1;33:cd=1;33:su=37;41:sg=30;43:tw=30;42:ow=34;42'
ls --color=auto -d / >/dev/null 2>&1 && alias ls='ls --color=auto'
grep --color=auto -q x <<< x 2>/dev/null && alias grep='grep --color=auto'

# completion: menu selection, case-insensitive, coloured like ls
autoload -Uz compinit
# start from the dump made with the image, compinit rebuilds it when fpath has changed since
_zcompdump=${ZDOTDIR:-$HOME}/.zcompdump
[[ -e $_zcompdump ]] || cp /usr/share/zsh/$ZSH_VERSION/zcompdump $_zcompdump 2>/dev/null
compinit -d $_zcompdump
unset _zcompdump
zmodload -i zsh/complist
zstyle ':completion:*' menu select
zstyle ':completion:*' matcher-list 'm:{a-zA-Z}={A-Za-z}'
zstyle ':completion:*' list-colors ${(s.:.)LS_COLORS}
zstyle ':completion:*:descriptions' format '%B%d%b'

# the window title follows the directory, and names the command while it runs
if [[ $TERM == (xterm*|screen*|tmux*) ]]; then
  autoload -Uz add-zsh-hook
  _title_precmd() { print -Pn '\e]0;%n@%m: %~\a' }
  _title_preexec() { print -Pn '\e]0;%n@%m: '; print -rn -- $1; print -n '\a' }
  add-zsh-hook precmd _title_precmd
  add-zsh-hook preexec _title_preexec
fi

PROMPT='%F{green}%n@%m%f %B%F{blue}%1~%f%b %# '
EOF
# configd writes the DHCP servers to /var/run/resolv.conf, as on macOS
ln -sfn /var/run/resolv.conf $staging/etc/resolv.conf
cat > $staging/etc/shells <<'EOF'
/bin/sh
/bin/zsh
EOF
# the console runs getty, which runs login, as on macOS (launchd keeps it alive through
# com.apple.getty). launchd reads no ttys file, so the entry only gives login its terminal type and
# lets root log in on the console
cat > $staging/etc/ttys <<'EOF'
#
# name	getty				type	status		comments
#
console	"/usr/libexec/getty std.9600"	vt100	on secure
EOF
# getty's terminal settings. "ap" names the program that decides whether the console logs somebody in
# without a password (the first person, while that account has none), see pd_autologin.c. No speed is
# set, the console is not a modem line
cat > $staging/etc/gettytab <<'EOF'
default:\
	:cb:ce:ck:lc:fd#1000:im=\r\n%s/%m (%h) (%t)\r\n\r\n:

std.9600|9600-baud:\
	:nc:ap=/usr/libexec/pd-autologin:
EOF
