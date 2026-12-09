// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <errno.h>
#include <fstab.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define MSDOSFS_ARGSMAGIC 0xe4eff301U

struct msdosfs_args {
    char *fspec;
    uid_t uid;
    gid_t gid;
    mode_t mask;
    uint32_t flags;
    uint32_t magic;
    int32_t secondsWest;
    uint8_t label[64];
};

// matches the cd9660 kext's struct iso_args, the kernel takes fspec off the front
struct iso_args {
    char *fspec;
    int flags;
    int ssector;
    int toc_length;
    void *toc;
};

struct generic_mount_args {
    char *fspec;
};

/* Matches the kernel's struct hfs_mount_args (hfs_mount.h); the kernel
 * copies in this full struct, so the generic one-pointer args above would
 * feed stack garbage into hfs_changefs on -o update mounts. Fields left as
 * VNOVAL (-1) mean "no change". */
#define VNOVAL (-1)

struct hfs_timezone {
    int tz_minuteswest;
    int tz_dsttime;
};

struct hfs_mount_args {
    char *fspec;               /* block special device to mount */
    uid_t hfs_uid;             /* uid that owns hfs files (standard HFS only) */
    gid_t hfs_gid;             /* gid that owns hfs files (standard HFS only) */
    mode_t hfs_mask;           /* mask applied for hfs perms (standard HFS only) */
    uint32_t hfs_encoding;     /* encoding for this volume (standard HFS only) */
    struct hfs_timezone hfs_timezone; /* user time zone info (standard HFS only) */
    int flags;                 /* HFSFSMNT_* mounting flags */
    int journal_tbuffer_size;  /* size in bytes of the journal transaction buffer */
    int journal_flags;         /* flags to pass to journal_open/create */
    int journal_disable;       /* don't use journaling */
};

static void
usage(void)
{
    fprintf(stderr, "usage: mount [-t type]\n");
    fprintf(stderr, "       mount [-v] -t type [-o options] special node\n");
    fprintf(stderr, "       mount [-v] -a [-t [no]type[,type...]]\n");
    exit(64);
}

/* hfs ownership from diskarbitrationd's -u=, -g= and -m= options */
static uid_t hfs_uid = (uid_t)VNOVAL;
static gid_t hfs_gid = (gid_t)VNOVAL;
static mode_t hfs_mask = (mode_t)VNOVAL;

static int
parse_options(const char *options)
{
    char buf[256];
    char *opt;
    char *next;
    int flags = 0;

    if (!options || !*options)
        return 0;

    strncpy(buf, options, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    for (opt = buf; opt && *opt; opt = next) {
        next = strchr(opt, ',');
        if (next)
            *next++ = '\0';

        if (strcmp(opt, "ro") == 0 || strcmp(opt, "rdonly") == 0)
            flags |= MNT_RDONLY;
        else if (strcmp(opt, "rw") == 0)
            flags &= ~MNT_RDONLY;
        else if (strcmp(opt, "nosuid") == 0)
            flags |= MNT_NOSUID;
        else if (strcmp(opt, "nodev") == 0)
            flags |= MNT_NODEV;
        else if (strcmp(opt, "noexec") == 0)
            flags |= MNT_NOEXEC;
        else if (strcmp(opt, "sync") == 0 || strcmp(opt, "synchronous") == 0)
            flags |= MNT_SYNCHRONOUS;
        else if (strcmp(opt, "async") == 0)
            flags |= MNT_ASYNC;
        else if (strcmp(opt, "update") == 0)
            flags |= MNT_UPDATE;
        else if (strcmp(opt, "force") == 0)
            flags |= MNT_FORCE;
        else if (strcmp(opt, "noowners") == 0)
            flags |= MNT_IGNORE_OWNERSHIP;
        else if (strcmp(opt, "nobrowse") == 0)
            flags |= MNT_DONTBROWSE;
        else if (strcmp(opt, "noatime") == 0)
            flags |= MNT_NOATIME;
        else if (strncmp(opt, "-u=", 3) == 0)
            hfs_uid = (uid_t)strtoul(opt + 3, NULL, 10);
        else if (strncmp(opt, "-g=", 3) == 0)
            hfs_gid = (gid_t)strtoul(opt + 3, NULL, 10);
        else if (strncmp(opt, "-m=", 3) == 0)
            hfs_mask = (mode_t)strtoul(opt + 3, NULL, 8);
        else
            fprintf(stderr, "mount: ignoring unsupported option '%s'\n", opt);
    }

    return flags;
}

static int
mount_msdos(const char *device, const char *dir, int flags)
{
    struct msdosfs_args args;

    memset(&args, 0, sizeof(args));
    args.fspec = (char *)device;
    args.uid = getuid();
    args.gid = getgid();
    // the most a file may get, not a umask
    args.mask = 0755;
    args.magic = MSDOSFS_ARGSMAGIC;

    return mount("msdos", dir, flags, &args);
}

static int
mount_hfs(const char *device, const char *dir, int flags)
{
    struct hfs_mount_args args;

    memset(&args, 0, sizeof(args));
    args.fspec = (char *)device;
    args.hfs_uid = hfs_uid;
    args.hfs_gid = hfs_gid;
    args.hfs_mask = hfs_mask;
    args.hfs_encoding = (uint32_t)VNOVAL;
    args.hfs_timezone.tz_minuteswest = VNOVAL;
    args.flags = VNOVAL;

    return mount("hfs", dir, flags, &args);
}

// rock ridge and joliet stay on, the first session, no TOC from IOCDMedia
static int
mount_cd9660(const char *device, const char *dir, int flags)
{
    struct iso_args args;

    memset(&args, 0, sizeof(args));
    args.fspec = (char *)device;

    return mount("cd9660", dir, flags | MNT_RDONLY, &args);
}

static int
mount_generic(const char *type, const char *device, const char *dir, int flags)
{
    struct generic_mount_args args;

    memset(&args, 0, sizeof(args));
    args.fspec = (char *)device;
    return mount(type, dir, flags, &args);
}

static int
mount_one(const char *type, const char *device, const char *dir, int flags,
    int verbose)
{
    int rc;

    /* mkdir("/") fails EISDIR rather than EEXIST; either means "already there". */
    if (mkdir(dir, 0755) < 0 && errno != EEXIST && errno != EISDIR) {
        perror(dir);
        return 1;
    }

    if (strcmp(type, "msdos") == 0 || strcmp(type, "msdosfs") == 0)
        rc = mount_msdos(device, dir, flags);
    else if (strcmp(type, "hfs") == 0)
        rc = mount_hfs(device, dir, flags);
    else if (strcmp(type, "cd9660") == 0)
        rc = mount_cd9660(device, dir, flags);
    else
        rc = mount_generic(type, device, dir, flags);

    if (rc < 0) {
        fprintf(stderr, "mount: %s on %s as %s: %s\n",
            device, dir, type, strerror(errno));
        return 1;
    }

    if (verbose)
        printf("%s on %s (%s)\n", device, dir, type);

    return 0;
}

/*
 * -t takes a comma-separated list; a leading "no" turns the whole list into an
 * exclusion, so "nonfs" means "everything except nfs".
 */
static int
type_included(const char *typelist, const char *fstype)
{
    const char *p;
    int exclude;
    int found = 0;

    if (typelist == NULL)
        return 1;
    if (fstype == NULL)
        return 0;

    exclude = (strncmp(typelist, "no", 2) == 0);
    p = exclude ? typelist + 2 : typelist;

    while (*p != '\0') {
        size_t len = strcspn(p, ",");

        if (len == strlen(fstype) && strncmp(p, fstype, len) == 0) {
            found = 1;
            break;
        }
        p += len;
        if (*p == ',')
            p++;
    }

    return exclude ? !found : found;
}

/* mount -a: everything in /etc/fstab that the type list allows. */
static int
mount_all(const char *typelist, const char *options, int verbose)
{
    struct fstab *fs;
    int status = 0;

    setfsent();
    while ((fs = getfsent()) != NULL) {
        int flags;

        /* Swap and "xx" entries are not filesystems to mount. */
        if (fs->fs_type != NULL &&
            (strcmp(fs->fs_type, FSTAB_SW) == 0 ||
             strcmp(fs->fs_type, FSTAB_XX) == 0))
            continue;

        if (!type_included(typelist, fs->fs_vfstype))
            continue;

        /* The kernel already mounted the root volume; re-mounting it here
         * would only risk disturbing a working mount. */
        if (fs->fs_file != NULL && strcmp(fs->fs_file, "/") == 0)
            continue;

        flags = parse_options(options != NULL ? options : fs->fs_mntops);
        if (mount_one(fs->fs_vfstype, fs->fs_spec, fs->fs_file, flags, verbose) != 0)
            status = 1;
    }
    endfsent();

    return status;
}

// with no operands mount lists what is mounted, as "special on node (type, flags)"
static int
list_mounts(const char *type)
{
    static const struct { uint64_t flag; const char *name; } names[] = {
        { MNT_RDONLY, "read-only" }, { MNT_SYNCHRONOUS, "synchronous" }, { MNT_NOEXEC, "noexec" },
        { MNT_NOSUID, "nosuid" }, { MNT_NODEV, "nodev" }, { MNT_UNION, "union" },
        { MNT_ASYNC, "asynchronous" }, { MNT_LOCAL, "local" }, { MNT_QUOTA, "quotas" },
        { MNT_ROOTFS, "root file system" }, { MNT_DONTBROWSE, "nobrowse" }, { MNT_JOURNALED, "journaled" },
        { MNT_NOATIME, "noatime" }, { MNT_SNAPSHOT, "snapshot" },
    };
    struct statfs *fs;
    int n = getmntinfo(&fs, MNT_NOWAIT);

    if (n <= 0) {
        perror("mount: getmntinfo");
        return 1;
    }
    for (int i = 0; i < n; i++) {
        if (type && strcmp(type, fs[i].f_fstypename) != 0)
            continue;
        printf("%s on %s (%s", fs[i].f_mntfromname, fs[i].f_mntonname, fs[i].f_fstypename);
        for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
            if (fs[i].f_flags & names[k].flag)
                printf(", %s", names[k].name);
        }
        printf(")\n");
    }
    return 0;
}

int
main(int argc, char **argv)
{
    const char *type = NULL;
    const char *options = NULL;
    int all = 0;
    int verbose = 0;
    int ch;

    while ((ch = getopt(argc, argv, "advrt:o:")) != -1) {
        switch (ch) {
        case 'a':
            all = 1;
            break;
        case 'd':
            /* "fake" mount: accepted and ignored, nothing here to dry-run. */
            break;
        case 'v':
            verbose = 1;
            break;
        case 'r':
            options = options ? options : "ro";
            break;
        case 't':
            type = optarg;
            break;
        case 'o':
            options = optarg;
            break;
        default:
            usage();
        }
    }

    if (all) {
        if (argc - optind != 0)
            usage();
        return mount_all(type, options, verbose);
    }

    if (argc == optind)
        return list_mounts(type);
    if (!type || argc - optind != 2)
        usage();

    return mount_one(type, argv[optind], argv[optind + 1],
        parse_options(options), verbose);
}
