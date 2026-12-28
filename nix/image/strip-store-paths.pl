#!/usr/bin/env perl
# strip-store-paths.pl - the store paths a self-contained tree still names, blanked
# usage: strip-store-paths.pl <root>
# the tree is a self-contained root that image-minimal boots without any /nix/store, so the
# store paths its strings still name (compiler flags, __FILE__, config dirs) only drag build inputs in.
# Every file is rewritten through a new inode, as sed -i did, so a hard link elsewhere keeps its content
use strict;
use warnings;
use File::Find;
use File::Temp qw(tempfile);
use File::Basename qw(dirname);
use Digest::SHA qw(sha1 sha256);

my $root = shift @ARGV or die "usage: strip-store-paths.pl <root>\n";

# regular files only, symlinks are neither followed nor read (grep -r)
sub files_under {
    my ($dir) = @_;
    my @files;
    find({ no_chdir => 1, wanted => sub { push @files, $File::Find::name if !-l $File::Find::name && -f _ } }, $dir);
    return sort @files;
}

sub slurp {
    my ($path) = @_;
    open(my $fh, '<:raw', $path) or die "$path: $!\n";
    local $/;
    my $data = <$fh>;
    close($fh);
    return $data // '';
}

sub replace_file {
    my ($path, $data) = @_;
    my $mode = (lstat $path)[2] & 07777;
    my ($fh, $tmp) = tempfile('.strip-XXXXXX', DIR => dirname($path));
    binmode($fh);
    print $fh $data;
    close($fh) or die "$tmp: $!\n";
    chmod($mode, $tmp) or die "$tmp: $!\n";
    rename($tmp, $path) or die "$path: $!\n";
}

# the page hashes of an ad hoc signature, made anew after a change to the pages. The kernel kills a program that
# asks for valid pages, Chrome does, when one of its libraries has a page that no longer matches
sub rehash_slice {
    my ($data, $base) = @_;
    my $magic = unpack('V', substr($$data, $base, 4));
    my $pos = $base + ($magic == 0xfeedfacf ? 32 : $magic == 0xfeedface ? 28 : return);
    my $count = unpack('V', substr($$data, $base + 16, 4));
    for (1 .. $count) {
        my ($cmd, $cmdsize, $sigoff) = unpack('V3', substr($$data, $pos, 12));
        $pos += $cmdsize;
        next unless $cmd == 0x1d;    # LC_CODE_SIGNATURE
        my $sig = $base + $sigoff;
        my ($super, undef, $blobs) = unpack('N3', substr($$data, $sig, 12));
        return unless $super == 0xfade0cc0;
        for my $i (0 .. $blobs - 1) {
            my $cd = $sig + unpack('N', substr($$data, $sig + 16 + 8 * $i, 4));
            next unless unpack('N', substr($$data, $cd, 4)) == 0xfade0c02;    # a code directory
            my ($hashes, $slots, $limit) = (unpack('N9', substr($$data, $cd, 36)))[4, 7, 8];
            my ($size, $type, undef, $shift) = unpack('C4', substr($$data, $cd + 36, 4));
            my $digest = $type == 1 ? \&sha1 : $type == 2 || $type == 3 ? \&sha256 : die "hash type $type\n";
            my $page = 1 << $shift;
            for my $slot (0 .. $slots - 1) {
                my $start = $slot * $page;
                my $length = $limit - $start < $page ? $limit - $start : $page;
                my $hash = $digest->(substr($$data, $base + $start, $length));
                substr($$data, $cd + $hashes + $slot * $size, $size) = substr($hash, 0, $size);
            }
        }
        return;
    }
}

sub rehash {
    my ($data) = @_;
    return if length($$data) < 32;
    my ($magic, $count) = unpack('N2', substr($$data, 0, 8));
    # a java class shares the universal magic, its version is far above any number of slices
    if ($magic == 0xcafebabe && $count <= 8) {
        rehash_slice($data, unpack('N', substr($$data, 16 + 20 * $_, 4))) for 0 .. $count - 1;
    } else {
        rehash_slice($data, 0);
    }
}

# header scripts carry build-host shebangs from patchShebangs, which would pull linux bash into /nix/store
for my $path (files_under("$root/usr/include")) {
    my $data = slurp($path);
    next unless $data =~ s{\A#!/nix/store/[^/\n]*/bin/}{#!/bin/};
    replace_file($path, $data);
}

# every store hash the tree names, then each file that names one gets them all blanked, in hash order
my @files = files_under($root);
my %hashes;
for my $path (@files) {
    my $data = slurp($path);
    $hashes{$1} = 1 while $data =~ m{/nix/store/([a-z0-9]{32})-}g;
}
my @hashes = sort keys %hashes;
my $blank = 'e' x 32;
for my $path (@files) {
    my $data = slurp($path);
    my $changed = 0;
    for my $hash (@hashes) {
        $changed += $data =~ s/\Q$hash\E/$blank/g if index($data, $hash) >= 0;
    }
    next unless $changed;
    rehash(\$data);
    replace_file($path, $data);
}
