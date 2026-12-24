#!/usr/bin/env perl
# accounts.pl - the accounts every image has, the first person's dslocal record and Nix's build users
# usage: accounts.pl <root>
# the first person comes from PD_USER_NAME, PD_USER_REALNAME and PD_USER_UID, with PD_USER_PASSWORD only when
# the account has one. No PD_USER_NAME, no first person
use strict;
use warnings;
use Digest::SHA qw(hmac_sha512);
use MIME::Base64 qw(encode_base64);
use File::Path qw(make_path);

my $root = shift @ARGV or die "usage: accounts.pl <root>\n";

sub write_file {
    my ($path, $text, $mode) = @_;
    open(my $fh, '>:raw', $path) or die "$path: $!\n";
    print $fh $text;
    close($fh) or die "$path: $!\n";
    chmod($mode, $path) or die "$path: $!\n" if defined $mode;
}

sub random_bytes {
    my ($n) = @_;
    open(my $fh, '<:raw', '/dev/urandom') or die "/dev/urandom: $!\n";
    read($fh, my $bytes, $n) == $n or die "/dev/urandom: short read\n";
    close($fh);
    return $bytes;
}

# the accounts are the same in every image, so a uid means one thing everywhere. _pdirisdec is
# the x13s's video decoder daemon, which ships in the sc8280xp bundle only (nix/arm64.nix)
my $passwd = <<'EOF';
root:*:0:0:System Administrator:/var/root:/bin/sh
daemon:*:1:1:System Services:/var/root:/usr/bin/false
sshd:*:74:74:Privilege-separated SSH:/var/empty:/usr/bin/false
messagebus:*:96:96:D-Bus Message Daemon User:/var/empty:/usr/bin/false
_trustd:*:282:282:trustd:/var/empty:/usr/bin/false
_securityagent:*:92:92:SecurityAgent:/var/empty:/usr/bin/false
_fingerprintd:*:260:260:Fingerprint Service:/var/empty:/usr/bin/false
_pdirisdec:*:284:284:Video Decoder:/var/empty:/usr/bin/false
nobody:*:-2:-2:Unprivileged User:/var/empty:/usr/bin/false
EOF
# Darwin's libinfo file_module reads /etc/master.passwd when euid==0 (it is
# the root-only file that carries the hashes) and does NOT fall back to
# /etc/passwd, so without this every getpwnam/getpwuid fails for root,
# which breaks dbus, login and anything else resolving a user.
# Format is the BSD master.passwd one: the two extra fields (class, change,
# expire) sit between gid and gecos.
my $master = <<'EOF';
root:*:0:0::0:0:System Administrator:/var/root:/bin/sh
daemon:*:1:1::0:0:System Services:/var/root:/usr/bin/false
sshd:*:74:74::0:0:Privilege-separated SSH:/var/empty:/usr/bin/false
messagebus:*:96:96::0:0:D-Bus Message Daemon User:/var/empty:/usr/bin/false
_trustd:*:282:282::0:0:trustd:/var/empty:/usr/bin/false
_securityagent:*:92:92::0:0:SecurityAgent:/var/empty:/usr/bin/false
_fingerprintd:*:260:260::0:0:Fingerprint Service:/var/empty:/usr/bin/false
_pdirisdec:*:284:284::0:0:Video Decoder:/var/empty:/usr/bin/false
nobody:*:-2:-2::0:0:Unprivileged User:/var/empty:/usr/bin/false
EOF
my $group = <<'EOF';
wheel:*:0:root
daemon:*:1:root
sshd:*:74:
messagebus:*:96:
_trustd:*:282:
_securityagent:*:92:
_fingerprintd:*:260:
_pdirisdec:*:284:
nogroup:*:-1:
nobody:*:-2:
staff:*:20:root
EOF

# Nix's build users: macOS numbering (nixbld gid 350, _nixbldN uid 350+N).
# Nix finds them through the group's member list, so every user is named there.
if (-e "$root/usr/bin/nix-daemon") {
    my @members;
    for my $n (1 .. 32) {
        my $uid = 350 + $n;
        $passwd .= "_nixbld$n:*:$uid:350:Nix build user $n:/var/empty:/usr/bin/false\n";
        $master .= "_nixbld$n:*:$uid:350::0:0:Nix build user $n:/var/empty:/usr/bin/false\n";
        push @members, "_nixbld$n";
    }
    $group .= "nixbld:*:350:" . join(',', @members) . "\n";
}

write_file("$root/etc/passwd", $passwd);
write_file("$root/etc/master.passwd", $master, 0600);
write_file("$root/etc/group", $group);

exit 0 unless length($ENV{PD_USER_NAME} // '');

# --- the first person, kept the macOS way in dslocal with a SALTED-SHA512-PBKDF2 hash ---

# property lists as Python's plistlib writes them, the format the images have always had: keys sorted,
# tab indents, data as base64 lines that fit 76 columns. A scalar ref is data, anything else a string
sub xml_escape {
    my ($s) = @_;
    die "plist strings can't contain control characters\n" if $s =~ /[\x00-\x08\x0b\x0c\x0e-\x1f]/;
    $s =~ s/\r\n/\n/g;
    $s =~ s/\r/\n/g;
    $s =~ s/&/&amp;/g;
    $s =~ s/</&lt;/g;
    $s =~ s/>/&gt;/g;
    return $s;
}

sub xml_value {
    my ($v, $level) = @_;
    my $in = "\t" x $level;
    if (ref $v eq 'HASH') {
        return "$in<dict/>\n" unless %$v;
        my $s = "$in<dict>\n";
        for my $k (sort keys %$v) {
            $s .= "$in\t<key>" . xml_escape($k) . "</key>\n" . xml_value($v->{$k}, $level + 1);
        }
        return $s . "$in</dict>\n";
    }
    if (ref $v eq 'ARRAY') {
        return "$in<array/>\n" unless @$v;
        return "$in<array>\n" . join('', map { xml_value($_, $level + 1) } @$v) . "$in</array>\n";
    }
    if (ref $v eq 'SCALAR') {
        my $width = 76 - 8 * $level;
        $width = 16 if $width < 16;
        my $chunk = int($width / 4) * 3;
        my $s = "$in<data>\n";
        for (my $i = 0; $i < length($$v); $i += $chunk) {
            $s .= $in . encode_base64(substr($$v, $i, $chunk), '') . "\n";
        }
        return $s . "$in</data>\n";
    }
    return "$in<string>" . xml_escape($v) . "</string>\n";
}

sub xml_plist {
    my ($v) = @_;
    return qq{<?xml version="1.0" encoding="UTF-8"?>\n}
        . qq{<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n}
        . qq{<plist version="1.0">\n} . xml_value($v, 0) . "</plist>\n";
}

# ShadowHashData's binary plist, { "SALTED-SHA512-PBKDF2" => { entropy, iterations, salt } }, laid out
# as plistlib lays it out: objects in the order it flattens them, one-byte refs and offsets
sub bplist_size {
    my ($token, $n) = @_;
    return pack('C', $token | $n) if $n < 15;
    return pack('CCC', $token | 0xf, 0x10, $n) if $n < 1 << 8;
    return pack('CCn', $token | 0xf, 0x11, $n);
}

sub shadow_hash_data {
    my ($entropy, $salt, $iterations) = @_;
    die "iterations out of range\n" unless $iterations >= 1 << 8 && $iterations < 1 << 16;
    my @objects = (
        bplist_size(0xd0, 1) . pack('C C', 1, 2),
        bplist_size(0x50, 20) . 'SALTED-SHA512-PBKDF2',
        bplist_size(0xd0, 3) . pack('C6', 3, 4, 5, 6, 7, 8),
        bplist_size(0x50, 7) . 'entropy',
        bplist_size(0x50, 10) . 'iterations',
        bplist_size(0x50, 4) . 'salt',
        bplist_size(0x40, length $entropy) . $entropy,
        pack('C n', 0x11, $iterations),
        bplist_size(0x40, length $salt) . $salt,
    );
    my $out = 'bplist00';
    my @offsets;
    for my $o (@objects) {
        push @offsets, length $out;
        $out .= $o;
    }
    my $table = length $out;
    die "binary plist too large\n" if $table >= 1 << 8;
    $out .= pack('C*', @offsets);
    $out .= "\0" x 5 . pack('CCC', 0, 1, 1) . pack('Q>Q>Q>', scalar(@objects), 0, $table);
    return $out;
}

sub pbkdf2_sha512 {
    my ($password, $salt, $iterations, $length) = @_;
    my $out = '';
    for (my $block = 1; length($out) < $length; $block++) {
        my $u = hmac_sha512($salt . pack('N', $block), $password);
        my $t = $u;
        for (2 .. $iterations) {
            $u = hmac_sha512($u, $password);
            $t ^= $u;
        }
        $out .= $t;
    }
    return substr($out, 0, $length);
}

sub uuid4 {
    my @b = unpack('C16', random_bytes(16));
    $b[6] = ($b[6] & 0x0f) | 0x40;
    $b[8] = ($b[8] & 0x3f) | 0x80;
    return uc sprintf('%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x', @b);
}

my $name = $ENV{PD_USER_NAME};
my $real = $ENV{PD_USER_REALNAME} // $name;
my $uid = $ENV{PD_USER_UID} // '501';
my $node = "$root/var/db/dslocal/nodes/Default";
for (['users', 0700], ['groups', 0755]) {
    my ($d, $mode) = @$_;
    make_path("$node/$d");
    chmod($mode, "$node/$d") or die "$node/$d: $!\n";
}
my $home = "/Users/$name";
my %record = (name => [$name], uid => [$uid], gid => ['20'], realname => [$real], home => [$home],
              shell => ['/bin/zsh'], generateduid => [uuid4()]);
if (exists $ENV{PD_USER_PASSWORD}) {
    my $salt = random_bytes(32);
    my $entropy = pbkdf2_sha512($ENV{PD_USER_PASSWORD}, $salt, 40000, 128);
    $record{ShadowHashData} = [\shadow_hash_data($entropy, $salt, 40000)];
}
write_file("$node/users/$name.plist", xml_plist(\%record), 0600);
(my $gecos = $real) =~ s/:/ /g;
write_file("$node/users.passwd", "$name:*:$uid:20:$gecos:$home:/bin/zsh\n");
make_path("$root$home$_") for ('', '/Desktop', '/Documents', '/Downloads', '/Library', '/Library/Application Support', '/Library/Caches', '/Library/Preferences', '/Pictures');
write_file("$node/groups/admin.plist",
           xml_plist({ name => ['admin'], gid => ['80'], passwd => ['*'], users => ['root', $name] }), 0644);
