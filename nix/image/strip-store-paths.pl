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
    replace_file($path, $data) if $changed;
}
