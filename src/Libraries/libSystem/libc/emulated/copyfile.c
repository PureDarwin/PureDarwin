/*
 * copyfile(3) for PureDarwin.
 *
 * What is carried out, and what is not:
 *
 *   COPYFILE_DATA    copies file contents.
 *   COPYFILE_STAT    copies mode and timestamps, and attempts owner/group.
 *   COPYFILE_XATTR   copies extended attributes.
 *   COPYFILE_ACL     accepted and ignored - there is no ACL support here, so
 *                    there is nothing to copy. COPYFILE_METADATA therefore
 *                    succeeds, copying everything except the ACL.
 *   COPYFILE_CLONE   copies rather than clones. This matches the documented
 *                    contract: clone when possible, otherwise copy the data
 *                    and metadata. No filesystem here supports cloning.
 *   COPYFILE_CLONE_FORCE  fails with ENOTSUP, since it demands a real clone.
 *   COPYFILE_RECURSIVE  fails with ENOTSUP.
 *   COPYFILE_PACK, COPYFILE_UNPACK  store the extended attributes in an
 *                    AppleDouble file and set them from one.
 *   COPYFILE_CHECK   returns COPYFILE_XATTR if there are attributes to copy.
 *
 * Symlinks, COPYFILE_EXCL, COPYFILE_UNLINK, COPYFILE_MOVE and the NOFOLLOW
 * flags all behave as documented.
 */

#include <copyfile.h>

#include <sys/stat.h>
#include <sys/time.h>
#include <sys/xattr.h>
#include <libkern/OSByteOrder.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct _copyfile_state {
	int src_fd;
	int dst_fd;
	char *src_filename;
	char *dst_filename;
	off_t copied;
};

#define COPYFILE_UNSUPPORTED_OPS \
	(COPYFILE_RECURSIVE | COPYFILE_CLONE_FORCE)

copyfile_state_t
copyfile_state_alloc(void)
{
	copyfile_state_t state = calloc(1, sizeof(*state));

	if (state != NULL) {
		state->src_fd = -2;
		state->dst_fd = -2;
	}
	return state;
}

int
copyfile_state_free(copyfile_state_t state)
{
	if (state == NULL) {
		errno = EINVAL;
		return -1;
	}
	free(state->src_filename);
	free(state->dst_filename);
	free(state);
	return 0;
}

int
copyfile_state_get(copyfile_state_t state, uint32_t flag, void *dst)
{
	if (state == NULL || dst == NULL) {
		errno = EINVAL;
		return -1;
	}
	switch (flag) {
	case COPYFILE_STATE_SRC_FD:
		*(int *)dst = state->src_fd;
		return 0;
	case COPYFILE_STATE_DST_FD:
		*(int *)dst = state->dst_fd;
		return 0;
	case COPYFILE_STATE_SRC_FILENAME:
		*(char **)dst = state->src_filename;
		return 0;
	case COPYFILE_STATE_DST_FILENAME:
		*(char **)dst = state->dst_filename;
		return 0;
	case COPYFILE_STATE_COPIED:
		*(off_t *)dst = state->copied;
		return 0;
	default:
		errno = EINVAL;
		return -1;
	}
}

int
copyfile_state_set(copyfile_state_t state, uint32_t flag, const void *src)
{
	char **slot;

	if (state == NULL) {
		errno = EINVAL;
		return -1;
	}
	switch (flag) {
	case COPYFILE_STATE_SRC_FD:
		state->src_fd = *(const int *)src;
		return 0;
	case COPYFILE_STATE_DST_FD:
		state->dst_fd = *(const int *)src;
		return 0;
	case COPYFILE_STATE_SRC_FILENAME:
	case COPYFILE_STATE_DST_FILENAME:
		slot = (flag == COPYFILE_STATE_SRC_FILENAME)
		    ? &state->src_filename : &state->dst_filename;
		free(*slot);
		*slot = (src == NULL) ? NULL : strdup((const char *)src);
		return (src != NULL && *slot == NULL) ? -1 : 0;
	default:
		errno = EINVAL;
		return -1;
	}
}

static int
copy_data(int from_fd, int to_fd, off_t *copied)
{
	char buf[65536];
	ssize_t n;

	for (;;) {
		n = read(from_fd, buf, sizeof(buf));
		if (n == 0)
			return 0;
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		for (ssize_t off = 0; off < n; ) {
			ssize_t w = write(to_fd, buf + off, (size_t)(n - off));
			if (w < 0) {
				if (errno == EINTR)
					continue;
				return -1;
			}
			off += w;
			if (copied != NULL)
				*copied += w;
		}
	}
}

/* The attribute calls take a descriptor when there is one, and a path if not. */
static ssize_t
list_xattrs(const char *path, int fd, char *names, size_t size, int options)
{
	return fd >= 0 ? flistxattr(fd, names, size, 0)
	    : listxattr(path, names, size, options);
}

static int
set_xattr(const char *path, int fd, const char *name, const void *value,
    size_t size, int options)
{
	return fd >= 0 ? fsetxattr(fd, name, value, size, 0, 0)
	    : setxattr(path, name, value, size, 0, options);
}

/* All names in one allocated list, *names is NULL if there are none. */
static ssize_t
load_names(const char *path, int fd, char **names, int options)
{
	ssize_t len = list_xattrs(path, fd, NULL, 0, options);

	*names = NULL;
	if (len <= 0)
		return len;
	if ((*names = malloc((size_t)len)) == NULL)
		return -1;
	len = list_xattrs(path, fd, *names, (size_t)len, options);
	if (len <= 0) {
		int saved = errno;

		free(*names);
		*names = NULL;
		errno = saved;
	}
	return len;
}

static void *
load_value(const char *path, int fd, const char *name, size_t *size, int options)
{
	ssize_t len = fd >= 0 ? fgetxattr(fd, name, NULL, 0, 0, 0)
	    : getxattr(path, name, NULL, 0, 0, options);
	void *value;

	if (len < 0 || (value = malloc((size_t)len + 1)) == NULL)
		return NULL;
	len = fd >= 0 ? fgetxattr(fd, name, value, (size_t)len, 0, 0)
	    : getxattr(path, name, value, (size_t)len, 0, options);
	if (len < 0) {
		int saved = errno;

		free(value);
		errno = saved;
		return NULL;
	}
	*size = (size_t)len;
	return value;
}

/* Best effort: a failure to carry metadata across is not a failed copy. */
static void
copy_xattrs(const char *from, int from_fd, const char *to, int to_fd, int nofollow)
{
	int options = nofollow ? XATTR_NOFOLLOW : 0;
	char *names;
	ssize_t names_len = load_names(from, from_fd, &names, options);

	for (ssize_t i = 0; i < names_len; i += (ssize_t)strlen(names + i) + 1) {
		size_t size;
		void *value = load_value(from, from_fd, names + i, &size, options);

		if (value == NULL)
			continue;
		(void)set_xattr(to, to_fd, names + i, value, size, options);
		free(value);
	}
	free(names);
}

/* COPYFILE_CHECK, the flags for which the source has something to copy. */
static int
check_metadata(const char *from, int from_fd, copyfile_flags_t flags, int nofollow)
{
	ssize_t len;

	if (!(flags & (COPYFILE_XATTR | COPYFILE_CLONE)))
		return 0;
	len = list_xattrs(from, from_fd, NULL, 0, nofollow ? XATTR_NOFOLLOW : 0);
	/* a file system or file type without attributes has none to copy */
	if (len < 0 && errno != ENOTSUP && errno != EPERM)
		return -1;
	return len > 0 ? COPYFILE_XATTR : 0;
}

/*
 * AppleDouble, RFC 1740, with the attributes behind the Finder info as in
 * xnu's bsd/vfs/vfs_xattr.c. All integers are big-endian, offsets count from
 * the start of the file.
 */
#define AD_MAGIC	0x00051607
#define AD_VERSION	0x00020000
#define AD_RSRC		2
#define AD_FINFO	9
#define AD_ENTRIES	26	/* type, offset and length of each part */
#define AD_FINFO_OFF	50
#define AD_FINFO_LEN	32
#define AD_ATTR_OFF	(AD_FINFO_OFF + AD_FINFO_LEN + 2)
#define AD_ATTR_MAGIC	0x41545452	/* ATTR */
#define AD_ATTR_LEN	36
#define AD_HEADER_MAX	65536	/* xnu wants all the entries inside this */
#define AD_ENTRY_LEN(namelen)	((11 + (size_t)(namelen) + 3) & ~(size_t)3)
#define AD_EMPTY_RSRC	"This resource fork intentionally left blank   "

#define get16(p)	OSReadBigInt16((p), 0)
#define get32(p)	OSReadBigInt32((p), 0)
#define put16(p, v)	OSWriteBigInt16((p), 0, (uint16_t)(v))
#define put32(p, v)	OSWriteBigInt32((p), 0, (uint32_t)(v))

static int
write_all(int fd, const uint8_t *buf, size_t size)
{
	while (size > 0) {
		ssize_t n = write(fd, buf, size);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		buf += n;
		size -= (size_t)n;
	}
	return 0;
}

/* The attributes of a file as an AppleDouble file in memory. */
static uint8_t *
pack_xattrs(const char *from, int from_fd, int options, size_t *size)
{
	struct attr { const char *name; void *value; size_t size; } *attrs = NULL;
	struct attr finfo = { 0 }, rsrc = { 0 };
	char *names;
	uint8_t *buf = NULL, *entry;
	size_t count = 0, head = AD_ATTR_OFF + AD_ATTR_LEN, data = 0, total, off;
	ssize_t names_len = load_names(from, from_fd, &names, options);

	if (names_len < 0) {
		if (errno != ENOTSUP && errno != EPERM)
			return NULL;
		names_len = 0;
	}
	/* a name takes at least two bytes of the list */
	if ((attrs = calloc((size_t)names_len / 2 + 1, sizeof(*attrs))) == NULL)
		goto out;

	for (ssize_t i = 0; i < names_len; i += (ssize_t)strlen(names + i) + 1) {
		struct attr a = { .name = names + i };

		if ((a.value = load_value(from, from_fd, a.name, &a.size, options)) == NULL) {
			if (errno == ENOATTR)
				continue;
			goto out;
		}
		if (strcmp(a.name, XATTR_FINDERINFO_NAME) == 0 && a.size == AD_FINFO_LEN) {
			finfo = a;
		} else if (strcmp(a.name, XATTR_RESOURCEFORK_NAME) == 0) {
			rsrc = a;
		} else {
			attrs[count++] = a;
			head += AD_ENTRY_LEN(strlen(a.name) + 1);
			data += a.size;
		}
	}
	total = head + data;
	if (head > AD_HEADER_MAX || total + rsrc.size > UINT32_MAX) {
		errno = E2BIG;
		goto out;
	}
	if ((buf = calloc(1, total + rsrc.size)) == NULL)
		goto out;

	put32(buf, AD_MAGIC);
	put32(buf + 4, AD_VERSION);
	memcpy(buf + 8, "Mac OS X        ", 16);
	put16(buf + 24, 2);
	put32(buf + AD_ENTRIES, AD_FINFO);
	put32(buf + AD_ENTRIES + 4, AD_FINFO_OFF);
	put32(buf + AD_ENTRIES + 8, total - AD_FINFO_OFF);
	put32(buf + AD_ENTRIES + 12, AD_RSRC);
	put32(buf + AD_ENTRIES + 16, total);
	put32(buf + AD_ENTRIES + 20, rsrc.size);
	if (finfo.value != NULL)
		memcpy(buf + AD_FINFO_OFF, finfo.value, AD_FINFO_LEN);
	if (rsrc.value != NULL)
		memcpy(buf + total, rsrc.value, rsrc.size);

	entry = buf + AD_ATTR_OFF;
	put32(entry, AD_ATTR_MAGIC);
	put32(entry + 8, total);
	put32(entry + 12, head);
	put32(entry + 16, data);
	put16(entry + 34, count);
	entry += AD_ATTR_LEN;
	off = head;
	for (size_t i = 0; i < count; i++) {
		size_t namelen = strlen(attrs[i].name) + 1;

		put32(entry, off);
		put32(entry + 4, attrs[i].size);
		entry[10] = (uint8_t)namelen;
		memcpy(entry + 11, attrs[i].name, namelen);
		memcpy(buf + off, attrs[i].value, attrs[i].size);
		entry += AD_ENTRY_LEN(namelen);
		off += attrs[i].size;
	}
	*size = total + rsrc.size;

out:
	{
		int saved = errno;

		for (size_t i = 0; i < count; i++)
			free(attrs[i].value);
		free(attrs);
		free(finfo.value);
		free(rsrc.value);
		free(names);
		errno = saved;
	}
	return buf;
}

/* Set what an AppleDouble file holds. It can come from any archive, so every
 * offset is checked. Goes on after a failed attribute and reports the first. */
static int
unpack_xattrs(const uint8_t *buf, size_t size, const char *to, int to_fd, int options)
{
	static const uint8_t zero[AD_FINFO_LEN];
	int error = 0;
	size_t parts;

#define SET(name, value, len) do { \
	if (set_xattr(to, to_fd, (name), (value), (len), options) < 0 && error == 0) \
		error = errno; \
} while (0)

	if (size < AD_ENTRIES || get32(buf) != AD_MAGIC || get32(buf + 4) != AD_VERSION)
		goto bad;
	parts = get16(buf + 24);
	if (parts > (size - AD_ENTRIES) / 12)
		goto bad;

	for (size_t i = 0; i < parts; i++) {
		const uint8_t *part = buf + AD_ENTRIES + i * 12;
		size_t off = get32(part + 4), len = get32(part + 8), pos, count;

		if (off > size || len > size - off)
			goto bad;
		if (get32(part) == AD_RSRC) {
			/* xnu writes a placeholder into the files it makes */
			if (len > 0 && !(len >= 16 + sizeof(AD_EMPTY_RSRC) - 1 &&
			    memcmp(buf + off + 16, AD_EMPTY_RSRC, sizeof(AD_EMPTY_RSRC) - 1) == 0))
				SET(XATTR_RESOURCEFORK_NAME, buf + off, len);
			continue;
		}
		if (get32(part) != AD_FINFO || len < AD_FINFO_LEN)
			continue;
		if (memcmp(buf + off, zero, AD_FINFO_LEN) != 0)
			SET(XATTR_FINDERINFO_NAME, buf + off, AD_FINFO_LEN);

		pos = off + AD_FINFO_LEN + 2;
		if (len < AD_FINFO_LEN + 2 + AD_ATTR_LEN || get32(buf + pos) != AD_ATTR_MAGIC)
			continue;
		count = get16(buf + pos + 34);
		pos += AD_ATTR_LEN;
		while (count-- > 0) {
			size_t value, value_len, namelen;
			const char *name;

			if (size - pos < 11)
				goto bad;
			value = get32(buf + pos);
			value_len = get32(buf + pos + 4);
			namelen = buf[pos + 10];
			name = (const char *)buf + pos + 11;
			if (namelen < 2 || AD_ENTRY_LEN(namelen) > size - pos ||
			    strnlen(name, namelen) != namelen - 1 ||
			    value > size || value_len > size - value)
				goto bad;
			/* how macOS stores an ACL, there are none here */
			if (strcmp(name, "com.apple.acl.text") != 0)
				SET(name, buf + value, value_len);
			pos += AD_ENTRY_LEN(namelen);
		}
	}
	if (error != 0) {
		errno = error;
		return -1;
	}
	return 0;
#undef SET

bad:
	errno = EINVAL;
	return -1;
}

/* The whole of a regular file, from its start. */
static uint8_t *
read_all(int fd, const struct stat *sb, size_t *size)
{
	size_t want = (size_t)sb->st_size, have = 0;
	uint8_t *buf;

	if (!S_ISREG(sb->st_mode)) {
		errno = EINVAL;
		return NULL;
	}
	if ((buf = malloc(want + 1)) == NULL)
		return NULL;
	while (have < want) {
		ssize_t n = pread(fd, buf + have, want - have, (off_t)have);

		if (n == 0)
			break;
		if (n < 0) {
			int saved = errno;

			if (saved == EINTR)
				continue;
			free(buf);
			errno = saved;
			return NULL;
		}
		have += (size_t)n;
	}
	*size = have;
	return buf;
}

static void copy_stat(const struct stat *sb, const char *to, int to_fd);

static int
pack_file(const char *from, const char *to, const struct stat *sb, copyfile_flags_t flags)
{
	int oflags = O_WRONLY | O_CREAT | ((flags & COPYFILE_EXCL) ? O_EXCL : 0) |
	    ((flags & COPYFILE_NOFOLLOW_DST) ? O_NOFOLLOW : 0);
	int fd, ret = -1, saved;
	struct stat dst;
	size_t size = 0;
	uint8_t *buf = pack_xattrs(from, -1,
	    (flags & COPYFILE_NOFOLLOW_SRC) ? XATTR_NOFOLLOW : 0, &size);

	if (buf == NULL)
		return -1;
	if (flags & COPYFILE_UNLINK)
		(void)unlink(to);
	if ((fd = open(to, oflags, sb->st_mode & 0666)) >= 0) {
		if (fstat(fd, &dst) == 0) {
			if (dst.st_dev == sb->st_dev && dst.st_ino == sb->st_ino)
				errno = EINVAL;
			else if (ftruncate(fd, 0) == 0 && write_all(fd, buf, size) == 0)
				ret = 0;
		}
		saved = errno;
		if (ret == 0 && (flags & COPYFILE_STAT))
			copy_stat(sb, to, fd);
		close(fd);
		errno = saved;
	}
	saved = errno;
	free(buf);
	errno = saved;
	return ret;
}

static int
unpack_file(const char *from, const char *to, copyfile_flags_t flags)
{
	int nofollow = (flags & COPYFILE_NOFOLLOW_DST) != 0;
	int fd, ret = -1, saved;
	struct stat sb, dst;
	uint8_t *buf = NULL;
	size_t size;

	fd = open(from, O_RDONLY | ((flags & COPYFILE_NOFOLLOW_SRC) ? O_NOFOLLOW : 0));
	if (fd < 0)
		return -1;
	if (fstat(fd, &sb) < 0)
		goto out;
	if ((buf = read_all(fd, &sb, &size)) == NULL)
		goto out;

	if ((nofollow ? lstat(to, &dst) : stat(to, &dst)) < 0) {
		int made;

		if (errno != ENOENT ||
		    (made = open(to, O_WRONLY | O_CREAT | O_EXCL, sb.st_mode & 0666)) < 0)
			goto out;
		close(made);
	} else if (flags & COPYFILE_EXCL) {
		errno = EEXIST;
		goto out;
	}
	ret = unpack_xattrs(buf, size, to, -1, nofollow ? XATTR_NOFOLLOW : 0);
	if (ret == 0 && (flags & COPYFILE_STAT))
		copy_stat(&sb, to, -1);
out:
	saved = errno;
	free(buf);
	close(fd);
	errno = saved;
	return ret;
}

static void
copy_stat(const struct stat *sb, const char *to, int to_fd)
{
	struct timeval times[2];

	if (to_fd >= 0) {
		(void)fchmod(to_fd, sb->st_mode & ALLPERMS);
		(void)fchown(to_fd, sb->st_uid, sb->st_gid);
	} else {
		(void)chmod(to, sb->st_mode & ALLPERMS);
		(void)chown(to, sb->st_uid, sb->st_gid);
	}

	TIMESPEC_TO_TIMEVAL(&times[0], &sb->st_atimespec);
	TIMESPEC_TO_TIMEVAL(&times[1], &sb->st_mtimespec);
	if (to_fd >= 0)
		(void)futimes(to_fd, times);
	else
		(void)utimes(to, times);
}

static int
copy_symlink(const char *from, const char *to, copyfile_flags_t flags)
{
	char target[PATH_MAX];
	ssize_t n = readlink(from, target, sizeof(target) - 1);

	if (n < 0)
		return -1;
	target[n] = '\0';

	if (flags & COPYFILE_UNLINK)
		(void)unlink(to);
	return symlink(target, to);
}

int
fcopyfile(int from_fd, int to_fd, copyfile_state_t state, copyfile_flags_t flags)
{
	struct stat sb;
	off_t *copied = (state != NULL) ? &state->copied : NULL;

	if (flags & COPYFILE_UNSUPPORTED_OPS) {
		errno = ENOTSUP;
		return -1;
	}
	if (fstat(from_fd, &sb) < 0)
		return -1;
	if (flags & COPYFILE_CHECK)
		return check_metadata(NULL, from_fd, flags, 0);
	if (flags & (COPYFILE_PACK | COPYFILE_UNPACK)) {
		int pack = (flags & COPYFILE_PACK) != 0, ret, saved;
		size_t size;
		uint8_t *buf = pack ? pack_xattrs(NULL, from_fd, 0, &size)
		    : read_all(from_fd, &sb, &size);

		if (buf == NULL)
			return -1;
		if (!pack)
			ret = unpack_xattrs(buf, size, NULL, to_fd, 0);
		else if (lseek(to_fd, 0, SEEK_SET) < 0 || ftruncate(to_fd, 0) < 0)
			ret = -1;
		else
			ret = write_all(to_fd, buf, size);
		saved = errno;
		free(buf);
		if (ret == 0 && (flags & COPYFILE_STAT))
			copy_stat(&sb, NULL, to_fd);
		errno = saved;
		return ret;
	}

	if ((flags & COPYFILE_DATA) || (flags & COPYFILE_CLONE)) {
		struct stat dst;
		if (fstat(to_fd, &dst) < 0)
			return -1;
		if (S_ISREG(sb.st_mode) && sb.st_dev == dst.st_dev && sb.st_ino == dst.st_ino)
			return 0;
		if (lseek(from_fd, 0, SEEK_SET) < 0 && errno != ESPIPE)
			return -1;
		if (copy_data(from_fd, to_fd, copied) < 0)
			return -1;
	}
	if ((flags & COPYFILE_STAT) || (flags & COPYFILE_CLONE))
		copy_stat(&sb, NULL, to_fd);
	if ((flags & COPYFILE_XATTR) || (flags & COPYFILE_CLONE))
		copy_xattrs(NULL, from_fd, NULL, to_fd, 0);

	return 0;
}

int
copyfile(const char *from, const char *to, copyfile_state_t state,
    copyfile_flags_t flags)
{
	struct stat sb, dst;
	int from_fd = -1, to_fd = -1, oflags, nofollow;
	int created = 0;
	int data = (flags & (COPYFILE_DATA | COPYFILE_CLONE)) != 0;
	off_t *copied = (state != NULL) ? &state->copied : NULL;

	/* COPYFILE_CHECK copies nothing and takes no destination */
	if (from == NULL || (to == NULL && !(flags & COPYFILE_CHECK))) {
		errno = EINVAL;
		return -1;
	}
	if (flags & COPYFILE_UNSUPPORTED_OPS) {
		errno = ENOTSUP;
		return -1;
	}

	/* COPYFILE_CLONE implies not following the source symlink. */
	nofollow = (flags & (COPYFILE_NOFOLLOW_SRC | COPYFILE_CLONE)) != 0;

	if ((nofollow ? lstat(from, &sb) : stat(from, &sb)) < 0)
		return -1;

	if (flags & COPYFILE_CHECK)
		return check_metadata(from, -1, flags, nofollow);
	if (flags & COPYFILE_PACK)
		return pack_file(from, to, &sb, flags);
	if (flags & COPYFILE_UNPACK)
		return unpack_file(from, to, flags);

	/* A self-copy is a no-op unless the caller requires a new destination. */
	if (((flags & COPYFILE_NOFOLLOW_DST) ? lstat(to, &dst) : stat(to, &dst)) == 0 &&
	    sb.st_dev == dst.st_dev && sb.st_ino == dst.st_ino) {
		if (flags & COPYFILE_EXCL) {
			errno = EEXIST;
			return -1;
		}
		return 0;
	}

	if (S_ISLNK(sb.st_mode))
		return copy_symlink(from, to, flags);
	if (!S_ISREG(sb.st_mode)) {
		errno = ENOTSUP;
		return -1;
	}

	if ((from_fd = open(from, O_RDONLY | (nofollow ? O_NOFOLLOW : 0))) < 0)
		return -1;

	if (flags & COPYFILE_UNLINK)
		(void)unlink(to);

	oflags = O_WRONLY;
	if (flags & COPYFILE_NOFOLLOW_DST)
		oflags |= O_NOFOLLOW;
	to_fd = open(to, oflags | O_CREAT | O_EXCL, sb.st_mode & ALLPERMS);
	if (to_fd >= 0) {
		created = 1;
	} else if (errno == EEXIST && !(flags & (COPYFILE_EXCL | COPYFILE_CLONE))) {
		to_fd = open(to, oflags | O_CREAT, sb.st_mode & ALLPERMS);
	}
	if (to_fd < 0)
		goto fail;

	/* Check the opened descriptors before truncating in case a path changed. */
	if (fstat(from_fd, &sb) < 0 || fstat(to_fd, &dst) < 0)
		goto fail;
	if (sb.st_dev == dst.st_dev && sb.st_ino == dst.st_ino) {
		close(from_fd);
		close(to_fd);
		return 0;
	}
	if (data) {
		if (S_ISREG(dst.st_mode) && ftruncate(to_fd, 0) < 0)
			goto fail;
		if (copy_data(from_fd, to_fd, copied) < 0)
			goto fail;
	}
	if ((flags & COPYFILE_STAT) || (flags & COPYFILE_CLONE))
		copy_stat(&sb, to, to_fd);

	close(from_fd);
	close(to_fd);
	from_fd = to_fd = -1;

	if ((flags & COPYFILE_XATTR) || (flags & COPYFILE_CLONE))
		copy_xattrs(from, -1, to, -1, nofollow);

	if (flags & COPYFILE_MOVE)
		(void)unlink(from);

	return 0;

fail:
	{
		int saved = errno;

		if (from_fd >= 0)
			close(from_fd);
		if (to_fd >= 0)
			close(to_fd);
		if (created)
			(void)unlink(to);
		errno = saved;
	}
	return -1;
}
