// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// pdupdatehelper: what pd-update's scripts need and a shell or a small image cannot do
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <dirent.h>
#include <sys/disk.h>
#include <sys/fsctl.h>
#endif

#if defined(__APPLE__) && !defined(FSIOC_SYNC_VOLUME)
// xnu's bsd/sys/fsctl.h has these, the SDK's does not
#define FSCTL_SYNC_FULLSYNC (1 << 0)
#define FSCTL_SYNC_WAIT     (1 << 1)
#define FSIOC_SYNC_VOLUME   _IOW('A', 1, uint32_t)
#endif

#define ENTRY       32
#define DELETED     0xE5
#define ATTR_LFN    0x0F
#define ATTR_VOLUME 0x08
#define ATTR_DIR    0x10

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

static int die(const char *what)
{
	fprintf(stderr, "pdupdatehelper: %s: %s\n", what, strerror(errno));
	return 1;
}

static int fail(const char *what)
{
	fprintf(stderr, "pdupdatehelper: %s\n", what);
	return 1;
}

// lock FD SECONDS: flock an open file of the caller, it lasts until the caller closes it or dies
static int lock_fd(int fd, int seconds)
{
	for (int i = 0; ; i++) {
		if (flock(fd, LOCK_EX | LOCK_NB) == 0)
			return 0;
		if (errno != EWOULDBLOCK && errno != EINTR)
			return die("flock");
		if (i >= seconds * 10)
			return 75;
		usleep(100000);
	}
}

struct fat {
	int      fd;
	uint32_t sec, clus;             // bytes in a sector and a cluster
	uint64_t fat_off, root_off, data_off;
	uint32_t root_len, root_clus;   // FAT16 has a root area, FAT32 a root cluster
	uint32_t clusters;
	int      wide;                  // FAT32
};

// where a directory entry is, and the sector it is in
struct slot {
	uint64_t sector;
	uint32_t at;
	uint32_t first;
};

static int fat_open(struct fat *f, const char *dev)
{
	uint8_t *b = NULL;
	uint32_t total, fatsz, rsvd;

	f->fd = open(dev, O_RDWR);
	if (f->fd < 0)
		return die(dev);
	// a raw disk reads whole blocks only, 4096 covers both sizes
	if (posix_memalign((void **)&b, 4096, 4096) != 0 || pread(f->fd, b, 4096, 0) != 4096)
		return die(dev);
	f->sec = le16(b + 11);
	f->clus = f->sec * b[13];
	rsvd = le16(b + 14);
	fatsz = le16(b + 22) ? le16(b + 22) : le32(b + 36);
	total = le16(b + 19) ? le16(b + 19) : le32(b + 32);
	if (b[510] != 0x55 || b[511] != 0xAA || f->sec < 512 || f->sec > 4096 || (f->sec & (f->sec - 1)) != 0 || f->clus == 0 ||
	    fatsz == 0 || b[16] == 0)
		return fail("not a FAT volume");
	f->root_len = le16(b + 17) * ENTRY;
	f->fat_off = (uint64_t)rsvd * f->sec;
	f->root_off = f->fat_off + (uint64_t)b[16] * fatsz * f->sec;
	f->data_off = f->root_off + (f->root_len + f->sec - 1) / f->sec * f->sec;
	if (total <= f->data_off / f->sec)
		return fail("not a FAT volume");
	f->clusters = (uint32_t)((total - f->data_off / f->sec) / b[13]);
	f->wide = f->root_len == 0;
	f->root_clus = f->wide ? le32(b + 44) : 0;
	if (!f->wide && f->clusters < 4085)
		return fail("FAT12 is not supported");
	free(b);
	return 0;
}

static int read_sector(struct fat *f, uint64_t off, uint8_t *buf)
{
	return pread(f->fd, buf, f->sec, (off_t)off) == (ssize_t)f->sec ? 0 : -1;
}

// the cluster after C, 0 at the end of the chain
static uint32_t next_cluster(struct fat *f, uint32_t c, uint8_t *buf)
{
	uint64_t off = f->fat_off + (uint64_t)c * (f->wide ? 4 : 2);
	uint32_t in = (uint32_t)(off % f->sec), n;

	if (read_sector(f, off - in, buf) != 0)
		return 0;
	n = f->wide ? le32(buf + in) & 0x0FFFFFFF : le16(buf + in);
	return n >= 2 && n < f->clusters + 2 ? n : 0;
}

static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

// the 8.3 form of NAME, 0 when it does not fit and only a long name can hold it
static int short_name(const char *name, uint8_t out[11])
{
	int i = 0;

	memset(out, ' ', 11);
	for (; *name && *name != '.' && i < 8; name++)
		out[i++] = (uint8_t)upper(*name);
	if (*name == '.')
		for (i = 8, name++; *name && i < 11; name++)
			out[i++] = (uint8_t)upper(*name);
	return *name == 0;
}

// a long name, its entries stand before the 8.3 one, the last part first
struct lfn {
	uint16_t c[20 * 13];
	int      parts, left;           // left is how many are still to come, -1 after a broken row
	uint8_t  sum;
};

static void lfn_add(struct lfn *l, const uint8_t *e)
{
	static const uint8_t at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
	int n = e[0] & 0x1F;

	if (e[0] & 0x40) {
		l->parts = n;
		l->left = n >= 1 && n <= 20 ? n : -1;
		l->sum = e[13];
	}
	if (l->left < 1 || n != l->left || e[13] != l->sum) {
		l->left = -1;
		return;
	}
	for (int i = 0; i < 13; i++)
		l->c[(n - 1) * 13 + i] = (uint16_t)le16(e + at[i]);
	l->left--;
}

// whether L is whole, belongs to the 8.3 entry E and says NAME, in any case
static int lfn_is(const struct lfn *l, const uint8_t *e, const char *name)
{
	uint8_t sum = 0;
	int n = l->parts * 13, i;

	if (l->left != 0)
		return 0;
	for (i = 0; i < 11; i++)
		sum = (uint8_t)((sum >> 1 | sum << 7) + e[i]);
	if (sum != l->sum)
		return 0;
	for (i = 0; i < n && l->c[i] != 0 && name[i]; i++)
		if (l->c[i] > 127 || upper(l->c[i]) != upper(name[i]))
			return 0;
	return name[i] == 0 && (i == n || l->c[i] == 0);
}

// the directory NAME in the directory that starts at cluster C, 0 for a FAT16 root. EFI and BOOT are 8.3 names,
// PureDarwin has a long one, which may start in the sector or cluster before
static int find_dir(struct fat *f, uint32_t c, const char *name, struct slot *s, uint8_t *buf, uint8_t *fatbuf)
{
	uint8_t want[11];
	uint32_t hops = 0;
	struct lfn l = { .left = -1 };
	int fits = short_name(name, want);

	for (;;) {
		uint64_t off = c ? f->data_off + (uint64_t)(c - 2) * f->clus : f->root_off;
		uint32_t len = c ? f->clus : f->root_len;
		for (uint32_t o = 0; o < len; o += f->sec) {
			if (read_sector(f, off + o, buf) != 0)
				return -1;
			for (uint32_t i = 0; i < f->sec; i += ENTRY) {
				const uint8_t *e = buf + i;
				if (e[0] == 0)
					return -1;
				if (e[0] != DELETED && (e[11] & 0x3F) == ATTR_LFN) {
					lfn_add(&l, e);
					continue;
				}
				int hit = e[0] != DELETED && !(e[11] & ATTR_VOLUME) && (e[11] & ATTR_DIR) &&
				    ((fits && memcmp(e, want, 11) == 0) || lfn_is(&l, e, name));
				l.left = -1;
				if (hit) {
					s->sector = off + o;
					s->at = i;
					s->first = le16(e + 26) | (f->wide ? le16(e + 20) << 16 : 0);
					return 0;
				}
			}
		}
		if (c == 0 || (c = next_cluster(f, c, fatbuf)) == 0 || ++hops > f->clusters)
			return -1;
	}
}

static void set_first(uint8_t *e, uint32_t c)
{
	e[26] = (uint8_t)c;
	e[27] = (uint8_t)(c >> 8);
	e[20] = (uint8_t)(c >> 16);
	e[21] = (uint8_t)(c >> 24);
}

static int write_sector(struct fat *f, uint64_t off, const uint8_t *buf)
{
	if (pwrite(f->fd, buf, f->sec, (off_t)off) != (ssize_t)f->sec)
		return -1;
#ifdef __APPLE__
	// from the disk's cache onto the disk, a raw write goes no further by itself
	if (ioctl(f->fd, DKIOCSYNCHRONIZECACHE) != 0 && errno != ENOTTY && errno != ENOTSUP)
		return -1;
	return 0;
#else
	return fsync(f->fd);
#endif
}

// swap DEVICE DIR A B: the directories A and B of DIR change places by exchanging their first clusters, on an unmounted
// FAT volume. In one sector that is a single write. In two, B's name goes away first, then A gets B's clusters, then B
// comes back with A's: a cut leaves A whole, old or new, and at worst clusters nothing names
static int swap(const char *dev, char *dir, const char *a, const char *b)
{
	struct fat f;
	struct slot d, sa, sb;
	uint8_t *ba, *bb, *t;
	uint32_t c;

	if (fat_open(&f, dev) != 0)
		return 1;
	if (posix_memalign((void **)&ba, 4096, f.sec) != 0 || posix_memalign((void **)&bb, 4096, f.sec) != 0 ||
	    posix_memalign((void **)&t, 4096, f.sec) != 0)
		return fail("no memory");
	c = f.root_clus;
	for (char *save = NULL, *p = strtok_r(dir, "/", &save); p; p = strtok_r(NULL, "/", &save)) {
		if (find_dir(&f, c, p, &d, ba, t) != 0 || d.first < 2)
			return fail("no such directory");
		c = d.first;
	}
	if (find_dir(&f, c, a, &sa, ba, t) != 0 || find_dir(&f, c, b, &sb, bb, t) != 0 || sa.first < 2 || sb.first < 2)
		return fail("no such directory");
	if (sa.sector == sb.sector) {
		set_first(ba + sa.at, sb.first);
		set_first(ba + sb.at, sa.first);
		if (write_sector(&f, sa.sector, ba) != 0)
			return die("write");
	} else {
		uint8_t name = bb[sb.at];
		bb[sb.at] = DELETED;
		if (write_sector(&f, sb.sector, bb) != 0)
			return die("write");
		set_first(ba + sa.at, sb.first);
		if (write_sector(&f, sa.sector, ba) != 0)
			return die("write");
		bb[sb.at] = name;
		set_first(bb + sb.at, sa.first);
		if (write_sector(&f, sb.sector, bb) != 0)
			return die("write");
	}
	close(f.fd);
	return 0;
}

#ifdef __APPLE__
// as msdosfs takes them
#define MSDOSFS_ARGSMAGIC 0xe4eff301U
struct msdosfs_args {
	char    *fspec;
	uid_t    uid;
	gid_t    gid;
	mode_t   mask;
	uint32_t flags;
	uint32_t magic;
	int32_t  secondsWest;
	uint8_t  label[64];
};

// C12A7328-F81F-11D2-BA4B-00A0C93EC93B as a GPT holds it
static const uint8_t kEspGuid[16] = { 0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11,
                                      0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B };

// esp: the EFI system partition on the disk that holds /, as "disk partition device mountpoint", - when not mounted
static int esp(void)
{
	struct stat root, st;
	struct dirent *e;
	struct statfs *m;
	char disk[32] = "", path[64], dev[64];
	uint32_t bs = 512;
	uint8_t *hdr, *ent;
	DIR *d = opendir("/dev");
	int fd, n;

	if (d == NULL || stat("/", &root) != 0)
		return die("/dev");
	while ((e = readdir(d)) != NULL) {
		unsigned u, p;
		snprintf(path, sizeof(path), "/dev/%s", e->d_name);
		if (sscanf(e->d_name, "disk%us%u", &u, &p) == 2 && stat(path, &st) == 0 && S_ISBLK(st.st_mode) &&
		    st.st_rdev == root.st_dev) {
			snprintf(disk, sizeof(disk), "disk%u", u);
			break;
		}
	}
	closedir(d);
	if (disk[0] == 0)
		return fail("no disk holds /");
	snprintf(path, sizeof(path), "/dev/r%s", disk);
	if ((fd = open(path, O_RDONLY)) < 0)
		return die(path);
	ioctl(fd, DKIOCGETBLOCKSIZE, &bs);
	hdr = malloc(bs);
	if (hdr == NULL || pread(fd, hdr, bs, bs) != (ssize_t)bs || memcmp(hdr, "EFI PART", 8) != 0)
		return fail("the disk has no GPT");
	uint64_t lba = le32(hdr + 72) | (uint64_t)le32(hdr + 76) << 32;
	uint32_t count = le32(hdr + 80), size = le32(hdr + 84);
	if (count > 1024 || size < 128 || size > 4096)
		return fail("the disk has no GPT");
	uint32_t len = (count * size + bs - 1) / bs * bs;
	ent = malloc(len);
	if (ent == NULL || pread(fd, ent, len, (off_t)(lba * bs)) != (ssize_t)len)
		return die(path);
	close(fd);
	for (uint32_t i = 0; i < count; i++) {
		if (memcmp(ent + i * size, kEspGuid, 16) != 0)
			continue;
		const char *on = "-";
		snprintf(dev, sizeof(dev), "/dev/%ss%u", disk, i + 1);
		n = getmntinfo(&m, MNT_NOWAIT);
		for (int k = 0; k < n; k++)
			if (strcmp(m[k].f_mntfromname, dev) == 0)
				on = m[k].f_mntonname;
		printf("%s %u %s %s\n", disk, i + 1, dev, on);
		return 0;
	}
	return fail("the disk has no EFI system partition");
}

static int mount_fat(char *dev, const char *dir)
{
	struct msdosfs_args args;

	memset(&args, 0, sizeof(args));
	args.fspec = dev;
	args.mask = 0755;
	args.magic = MSDOSFS_ARGSMAGIC;
	return mount("msdos", dir, MNT_NODEV | MNT_NOSUID, &args) == 0 ? 0 : die(dev);
}
#endif

// flush DIR: waits until everything written to the volume of DIR is on the disk, sync only starts the writes
static int flush(const char *dir)
{
#ifdef __APPLE__
	uint32_t how = FSCTL_SYNC_FULLSYNC | FSCTL_SYNC_WAIT;

	// a volume that knows no full sync has still been written out
	if (fsctl(dir, FSIOC_SYNC_VOLUME, &how, 0) == 0 || errno == ENOTTY || errno == ENOTSUP)
		return 0;
	return die(dir);
#else
	(void)dir;
	sync();
	return 0;
#endif
}

int main(int argc, char **argv)
{
	if (argc == 3 && strcmp(argv[1], "flush") == 0)
		return flush(argv[2]);
	if (argc == 4 && strcmp(argv[1], "lock") == 0)
		return lock_fd(atoi(argv[2]), atoi(argv[3]));
	if (argc == 6 && strcmp(argv[1], "swap") == 0)
		return swap(argv[2], argv[3], argv[4], argv[5]);
#ifdef __APPLE__
	if (argc == 2 && strcmp(argv[1], "esp") == 0)
		return esp();
	if (argc == 4 && strcmp(argv[1], "mount") == 0)
		return mount_fat(argv[2], argv[3]);
	if (argc == 3 && strcmp(argv[1], "unmount") == 0)
		return unmount(argv[2], 0) == 0 ? 0 : die(argv[2]);
#endif
	fprintf(stderr,
	    "usage: pdupdatehelper lock <fd> <seconds>        flock an open file of the caller, 75 when it stays taken\n"
	    "       pdupdatehelper flush <dir>                everything written to its volume is on the disk\n"
	    "       pdupdatehelper esp                        disk, partition, device and mount point of the ESP\n"
	    "       pdupdatehelper mount <device> <dir>       a FAT volume\n"
	    "       pdupdatehelper unmount <dir>\n"
	    "       pdupdatehelper swap <raw device> <dir> <a> <b>   two directories in dir change places\n");
	return 2;
}
