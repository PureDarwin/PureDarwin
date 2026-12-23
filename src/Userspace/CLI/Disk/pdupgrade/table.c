// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// table.c - changes to a GPT that a power cut can't break
// gpt(8) writes the header and then the table over the old one, and between the two the kernel finds no partitions. Here
// the new table goes to free space first. One write of the header's sector makes it the table, then it is copied to its
// usual place and another write of that sector points back there. At every moment the header names a whole table
//   table gap RAWDISK                             the largest free space, start and size in blocks, and the block size
//   table add RAWDISK [NAME TYPE MIB]...          partitions into it one after the other, MIB 0 for the rest. Prints
//                                                 the number of each. TYPE is efi, linux or data
//   table type RAWDISK INDEX TYPE
//   table find RAWDISK NAME                       the number of the partition with that name
//   table settle RAWDISK                          finish a change that was cut off
#include <fcntl.h>
#include <sys/ioctl.h>
#include "helper.h"
#ifdef __APPLE__
#include <sys/disk.h>
#endif

static const uint8_t kinds[3][16] = {
	{ 0x28, 0x73, 0x2a, 0xc1, 0x1f, 0xf8, 0xd2, 0x11, 0xba, 0x4b, 0x00, 0xa0, 0xc9, 0x3e, 0xc9, 0x3b },
	{ 0xaf, 0x3d, 0xc6, 0x0f, 0x83, 0x84, 0x72, 0x47, 0x8e, 0x79, 0x3d, 0x69, 0xd8, 0x47, 0x7d, 0xe4 },
	{ 0xa2, 0xa0, 0xd0, 0xeb, 0xe5, 0xb9, 0x33, 0x44, 0x87, 0xc0, 0x68, 0xb6, 0xb7, 0x26, 0x99, 0xc7 },
};

static const char *disk;
static int fd, writes, stop_after = -1;
static uint32_t bs = 512, count, size, table_blocks;
static uint64_t blocks, mib;
static uint8_t *header, *table;

static uint32_t get32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t get64(const uint8_t *p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }

static uint32_t crc(const uint8_t *p, size_t n)
{
	uint32_t c = ~0u;

	while (n-- > 0) {
		c ^= *p++;
		for (int i = 0; i < 8; i++)
			c = c >> 1 ^ (0xedb88320 & -(c & 1));
	}
	return ~c;
}

static void *room(size_t n)
{
	void *p = calloc(1, n);

	if (p == NULL)
		die("read", disk);
	return p;
}

static void read_at(uint64_t block, uint8_t *p, uint32_t n)
{
	if (pread(fd, p, (size_t)n * bs, (off_t)(block * bs)) != (ssize_t)((size_t)n * bs))
		die("read", disk);
}

static void barrier(void)
{
#ifdef __APPLE__
	if (ioctl(fd, DKIOCSYNCHRONIZECACHE) != 0 && errno != ENOTTY && errno != ENOTSUP)
		die("flush", disk);
#else
	fsync(fd);
#endif
}

static void write_at(uint64_t block, const uint8_t *p, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		// a test stops here, as if the power went
		if (stop_after == writes)
			_exit(99);
		if (pwrite(fd, p + (size_t)i * bs, bs, (off_t)((block + i) * bs)) != (ssize_t)bs)
			die("write", disk);
		writes++;
	}
	barrier();
}

static uint8_t *entry(uint32_t i) { return table + (size_t)i * size; }
static int used(uint32_t i) { static const uint8_t none[16]; return memcmp(entry(i), none, 16) != 0; }

static void open_disk(const char *name, int change)
{
	uint8_t probe[4096];

	disk = name;
	if ((fd = open(name, change ? O_RDWR : O_RDONLY)) < 0)
		die("open", name);
#ifdef __APPLE__
	if (ioctl(fd, DKIOCGETBLOCKSIZE, &bs) != 0 || ioctl(fd, DKIOCGETBLOCKCOUNT, &blocks) != 0)
		die("read the size of", name);
#else
	blocks = (uint64_t)lseek(fd, 0, SEEK_END) / bs;
#endif
	if (bs < 512 || bs > sizeof probe)
		fail("the block size is not usable on", name);
	mib = (1 << 20) / bs;
	header = room(bs);
	read_at(1, header, 1);
	uint32_t len = get32(header + 12), sum = get32(header + 16);
	if (memcmp(header, "EFI PART", 8) != 0 || len < 92 || len > bs)
		fail("there is no GPT on", name);
	put32(header + 16, 0);
	if (crc(header, len) != sum)
		fail("the GPT is damaged on", name);
	count = get32(header + 80);
	size = get32(header + 84);
	if (count == 0 || count > 1024 || size < 128 || size > 1024)
		fail("the GPT is damaged on", name);
	table_blocks = (count * size + bs - 1) / bs;
	table = room((size_t)table_blocks * bs);
	read_at(get64(header + 72), table, table_blocks);
	if (crc(table, (size_t)count * size) != get32(header + 88))
		fail("the partition table is damaged on", name);
}

// the largest free space between or behind the partitions, whole MiB, without the last MiB, which holds the second
// table and leaves room for a third. Space before the first partition can hold a BIOS loader
static void gap(uint64_t *start, uint64_t *length, uint64_t end)
{
	*start = *length = 0;
	for (uint32_t i = 0; i < count; i++) {
		uint64_t at, to = end;

		if (!used(i))
			continue;
		at = (get64(entry(i) + 40) + mib) / mib * mib;
		for (uint32_t k = 0; k < count; k++)
			if (used(k) && get64(entry(k) + 40) >= at && get64(entry(k) + 32) < to)
				to = get64(entry(k) + 32);
		if (to > at && to - at > *length) {
			*start = at;
			*length = to - at;
		}
	}
}

static uint64_t usable_end(void)
{
	return (blocks - table_blocks - 1) / mib * mib - mib;
}

static void put_header(uint64_t where)
{
	put64(header + 72, where);
	put32(header + 88, crc(table, (size_t)count * size));
	put32(header + 16, 0);
	put32(header + 16, crc(header, get32(header + 12)));
	write_at(1, header, 1);
}

// the changed table to the disk
static void commit(void)
{
	uint64_t last = blocks - 1, spare, length;
	uint8_t *second = room(bs), *mbr = room(bs);

	gap(&spare, &length, blocks - table_blocks - 1);
	if (length < table_blocks)
		fail("there is no free space to change the table on", disk);
	// from the end of the free space, the second table may be at the end of a smaller image in it
	spare += length - table_blocks;
	if (get64(header + 72) != 2)
		fail("the last change was cut off on", disk);
	put64(header + 32, last);
	put64(header + 48, last - table_blocks - 1);
	write_at(spare, table, table_blocks);
	put_header(spare);
	write_at(2, table, table_blocks);
	put_header(2);

	// only now the second one, until here the old one is whole
	memcpy(second, header, bs);
	put64(second + 24, last);
	put64(second + 32, 1);
	put64(second + 72, last - table_blocks);
	put32(second + 16, 0);
	put32(second + 16, crc(second, get32(second + 12)));
	write_at(last - table_blocks, table, table_blocks);
	write_at(last, second, 1);

	// the protective MBR covers the disk
	read_at(0, mbr, 1);
	if (mbr[446 + 4] == 0xee && get32(mbr + 446 + 8) == 1) {
		uint32_t whole = blocks - 1 > 0xffffffff ? 0xffffffff : (uint32_t)(blocks - 1);

		if (get32(mbr + 446 + 12) != whole) {
			put32(mbr + 446 + 12, whole);
			write_at(0, mbr, 1);
		}
	}
}

static const uint8_t *kind(const char *name)
{
	if (strcmp(name, "efi") == 0)
		return kinds[0];
	if (strcmp(name, "linux") == 0)
		return kinds[1];
	if (strcmp(name, "data") == 0)
		return kinds[2];
	fail("there is no partition type", name);
}

static uint32_t add(const char *name, const char *type, uint64_t start, uint64_t length)
{
	uint32_t i;
	uint8_t *e;
	int r;

	for (i = 0; i < count && used(i); i++)
		;
	if (i == count)
		fail("the partition table is full on", disk);
	e = entry(i);
	memset(e, 0, size);
	memcpy(e, kind(type), 16);
	if ((r = open("/dev/urandom", O_RDONLY)) < 0 || read(r, e + 16, 16) != 16)
		die("read", "/dev/urandom");
	close(r);
	e[16 + 7] = (e[16 + 7] & 0x0f) | 0x40;
	e[16 + 8] = (e[16 + 8] & 0x3f) | 0x80;
	put64(e + 32, start);
	put64(e + 40, start + length - 1);
	for (int k = 0; name[k] && k < 36; k++)
		e[56 + 2 * k] = (uint8_t)name[k];
	return i + 1;
}

static int is_named(uint32_t i, const char *name)
{
	size_t n = strlen(name);

	for (size_t k = 0; k < 36; k++) {
		if (entry(i)[56 + 2 * k] != (k < n ? (uint8_t)name[k] : 0) || entry(i)[57 + 2 * k] != 0)
			return 0;
		if (k >= n)
			break;
	}
	return 1;
}

int cmd_table(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[0] : "";
	uint64_t start, length;

#ifdef TEST_STOP
	if (getenv("STOP_AFTER") != NULL)
		stop_after = atoi(getenv("STOP_AFTER"));
#endif
	if (strcmp(cmd, "gap") == 0 && argc == 2) {
		open_disk(argv[1], 0);
		gap(&start, &length, usable_end());
		printf("%llu %llu %u\n", (unsigned long long)start, (unsigned long long)length, bs);
	} else if (strcmp(cmd, "find") == 0 && argc == 3) {
		open_disk(argv[1], 0);
		for (uint32_t i = 0; i < count; i++)
			if (used(i) && is_named(i, argv[2]))
				printf("%u\n", i + 1);
	} else if (strcmp(cmd, "settle") == 0 && argc == 2) {
		open_disk(argv[1], 1);
		if (get64(header + 72) != 2) {
			write_at(2, table, table_blocks);
			put_header(2);
		}
		// a change names the end of the disk as the place of the second table before that is written. A disk with a
		// smaller image on it has its second table elsewhere and is left alone
		uint8_t *second = room(bs);
		read_at(blocks - 1, second, 1);
		if (get64(header + 32) == blocks - 1 && (memcmp(second, "EFI PART", 8) != 0 || get32(second + 88) != get32(header + 88)))
			commit();
	} else if (strcmp(cmd, "type") == 0 && argc == 4) {
		uint32_t i = (uint32_t)atoi(argv[2]) - 1;

		open_disk(argv[1], 1);
		if (i >= count || !used(i))
			fail("there is no such partition on", disk);
		if (memcmp(entry(i), kind(argv[3]), 16) != 0) {
			memcpy(entry(i), kind(argv[3]), 16);
			commit();
		}
	} else if (strcmp(cmd, "add") == 0 && argc >= 5 && (argc - 2) % 3 == 0) {
		uint32_t made[16];
		int n = 0;

		open_disk(argv[1], 1);
		gap(&start, &length, usable_end());
		for (int i = 2; i < argc && n < 16; i += 3) {
			uint64_t want = strtoull(argv[i + 2], NULL, 10) * mib;

			if (want == 0)
				want = length;
			if (want == 0 || want > length)
				fail("there is not enough free space on", disk);
			made[n++] = add(argv[i], argv[i + 1], start, want);
			start += want;
			length -= want;
		}
		commit();
		for (int i = 0; i < n; i++)
			printf("%u\n", made[i]);
	} else {
		return 2;
	}
	if (close(fd) != 0)
		die("write", disk);
	return 0;
}
