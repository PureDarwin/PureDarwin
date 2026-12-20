# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# The userland cmake targets, one list for x86_64, the no-X image and riscv64. The install step expects
# every target it was given, so a command added here reaches all of them at once
{
  cli = [ "sw_vers" "doubleagentd" "ps" "killall" "pkill" "mkfile" "sync" "sysctl" "vm_stat" "hostinfo" "dmesg" "purge" "cpuctl" "mean" "reboot" "halt" "poweroff" "shutdown" "netsetup" "wslinit" "ping" "ntpd" "ntpq" "sntp" "netstat" "ifconfig" "wifiutil" "startx" "mousemon" "mount" "umount" "ext4tool" "ext4_util" "hfs_util" "msdos_util" "apfs_util" "mdnsd" "pdpowerd" "pd-dmesg-save" "pdkext" "drmprobe" "lsof" "lspci" "ip" "sh" "gpt" "sandbox-exec" ]
    # shell_cmds, with tsort, uuencode and uudecode
    ++ [ "basename" "chown" "dirname" "echo" "false" "getopt" "hostname" "jot" "kill" "logname" "mktemp" "nice" "nohup" "passwd" "printenv" "pwd" "renice" "seq" "shlock" "sleep" "tee" "test_cmd" "true" "tsort" "uname" "yes" "uuencode" "uudecode" ]
    # text_cmds
    ++ [ "banner" "cat" "colrm" "comm" "cut" "expand" "fold" "head" "lam" "look" "nl" "paste" "rev" "split" "tail" "tr" "unexpand" "uniq" "wc" ]
    # the rest of the macOS command line from Apple's text_cmds, shell_cmds, file_cmds, misc_cmds and adv_cmds
    ++ [ "col" "column" "csplit" "ed" "fmt" "join" "pr" "rs" "sed" "sort" "vis" "unvis" "base64"
      "date" "xargs" "hexdump" "script" "whereis" "lockf" "what" "who" "uptime"
      "stat" "chflags" "mkfifo" "xattr" "pax" "units" "finger" ];
}
