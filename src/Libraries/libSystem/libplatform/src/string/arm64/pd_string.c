// arm64 memmove/memcpy, memset, bzero and memset_pattern{4,8,16} for PureDarwin's libplatform: 16-byte NEON
// vector moves (ldr/str q, ldp/stp q in the 64-byte loops) with overlapping head and tail stores, the bulk of
// a copy or fill stored 16-byte aligned. The generic C memmove this replaces copied a word per iteration, and a
// byte per iteration when source and destination were differently aligned, built without optimisation: on the
// X13s it moved 3.5 GB/s where plain loads and stores reach 20-77 GB/s (glupload).
//
// Like Apple's and glibc's arm64 routines these make unaligned accesses, which normal memory allows, cached or
// write-combined; device memory does not, and is not copied with memcpy.

#include <platform/string.h>

#include <stdint.h>

#if _PLATFORM_OPTIMIZED_MEMMOVE

// 16-byte vectors without <arm_neon.h> (libplatform builds -nostdinc), unaligned
typedef unsigned char v16 __attribute__((vector_size(16), aligned(1)));

// unaligned scalar accesses
typedef uint64_t u64u __attribute__((aligned(1)));
typedef uint32_t u32u __attribute__((aligned(1)));
typedef uint16_t u16u __attribute__((aligned(1)));

// clang must not turn these loops back into calls to the functions they implement
#define PD_NO_BUILTIN __attribute__((no_builtin("memcpy", "memmove", "memset")))

// n < 16, any overlap: the loads all happen before the stores
static inline PD_NO_BUILTIN void
move_small(unsigned char *d, const unsigned char *s, size_t n)
{
	if (n >= 8) {
		uint64_t a = *(const u64u *)s;
		uint64_t b = *(const u64u *)(s + n - 8);

		*(u64u *)d = a;
		*(u64u *)(d + n - 8) = b;
	} else if (n >= 4) {
		uint32_t a = *(const u32u *)s;
		uint32_t b = *(const u32u *)(s + n - 4);

		*(u32u *)d = a;
		*(u32u *)(d + n - 4) = b;
	} else if (n >= 2) {
		uint16_t a = *(const u16u *)s;
		uint16_t b = *(const u16u *)(s + n - 2);

		*(u16u *)d = a;
		*(u16u *)(d + n - 2) = b;
	} else if (n) {
		*d = *s;
	}
}

PD_NO_BUILTIN void *
_platform_memmove(void *dst, const void *src, size_t n)
{
	unsigned char *d = dst;
	const unsigned char *s = src;

	if (n < 16) {
		move_small(d, s, n);
		return dst;
	}
	if (n <= 64) {
		// up to four vectors, all loaded before any is stored, so any overlap is fine
		v16 a = *(const v16 *)s, b = *(const v16 *)(s + n - 16);
		if (n > 32) {
			v16 c = *(const v16 *)(s + 16), e = *(const v16 *)(s + n - 32);

			*(v16 *)(d + 16) = c;
			*(v16 *)(d + n - 32) = e;
		}
		*(v16 *)d = a;
		*(v16 *)(d + n - 16) = b;
		return dst;
	}
	if ((uintptr_t)d - (uintptr_t)s >= n) {
		// forward is safe: no overlap, or the destination starts below the source. The first 16 bytes and
		// the last 64 are saved first; the bulk is stored from the first 16-byte boundary of the destination
		v16 head = *(const v16 *)s;
		v16 t0 = *(const v16 *)(s + n - 64), t1 = *(const v16 *)(s + n - 48);
		v16 t2 = *(const v16 *)(s + n - 32), t3 = *(const v16 *)(s + n - 16);
		unsigned char *end = d + n - 64;
		size_t skip = 16 - ((uintptr_t)d & 15);
		unsigned char *dp = d + skip;
		const unsigned char *sp = s + skip;

		while (dp < end) {
			v16 a = *(const v16 *)sp, b = *(const v16 *)(sp + 16);
			v16 c = *(const v16 *)(sp + 32), e = *(const v16 *)(sp + 48);

			*(v16 *)dp = a;
			*(v16 *)(dp + 16) = b;
			*(v16 *)(dp + 32) = c;
			*(v16 *)(dp + 48) = e;
			dp += 64, sp += 64;
		}
		*(v16 *)d = head;
		*(v16 *)end = t0;
		*(v16 *)(end + 16) = t1;
		*(v16 *)(end + 32) = t2;
		*(v16 *)(end + 48) = t3;
		return dst;
	}

	// the destination overlaps the source from above: copy downwards. The last 16 bytes and the first 64
	// are saved first; the bulk is stored down from the last 16-byte boundary of the destination
	v16 tail = *(const v16 *)(s + n - 16);
	v16 h0 = *(const v16 *)s, h1 = *(const v16 *)(s + 16);
	v16 h2 = *(const v16 *)(s + 32), h3 = *(const v16 *)(s + 48);
	size_t skip = ((uintptr_t)(d + n) & 15) ? ((uintptr_t)(d + n) & 15) : 16;
	unsigned char *dp = d + n - skip;
	const unsigned char *sp = s + n - skip;
	unsigned char *start = d + 64;

	while (dp > start) {
		v16 a = *(const v16 *)(sp - 16), b = *(const v16 *)(sp - 32);
		v16 c = *(const v16 *)(sp - 48), e = *(const v16 *)(sp - 64);

		*(v16 *)(dp - 16) = a;
		*(v16 *)(dp - 32) = b;
		*(v16 *)(dp - 48) = c;
		*(v16 *)(dp - 64) = e;
		dp -= 64, sp -= 64;
	}
	*(v16 *)(d + n - 16) = tail;
	*(v16 *)d = h0;
	*(v16 *)(d + 16) = h1;
	*(v16 *)(d + 32) = h2;
	*(v16 *)(d + 48) = h3;
	return dst;
}

// fills n bytes with a 16-byte pattern v, the pattern restarting at d
static inline PD_NO_BUILTIN void
fill16(unsigned char *d, v16 v, size_t n)
{
	unsigned char *end = d + (n & ~(size_t)15);
	unsigned char tail[16];

	while (d < end) {
		*(v16 *)d = v;
		d += 16;
	}
	*(v16 *)tail = v;
	for (size_t i = 0; i < (n & 15); i++) {
		d[i] = tail[i];
	}
}

PD_NO_BUILTIN void *
_platform_memset(void *b, int c, size_t len)
{
	unsigned char *d = b;
	v16 v = (v16){ 0 } + (unsigned char)c;

	if (len < 16) {
		if (len >= 8) {
			uint64_t w = 0x0101010101010101ull * (unsigned char)c;

			*(u64u *)d = w;
			*(u64u *)(d + len - 8) = w;
		} else {
			for (size_t i = 0; i < len; i++) {
				d[i] = (unsigned char)c;
			}
		}
		return b;
	}
	// overlapping head and tail stores, the bulk from the first 16-byte boundary, 64 bytes a pass
	*(v16 *)d = v;
	*(v16 *)(d + len - 16) = v;
	unsigned char *p = d + 16 - ((uintptr_t)d & 15);
	unsigned char *end = d + len - 16;

	while (end - p >= 64) {
		*(v16 *)p = v;
		*(v16 *)(p + 16) = v;
		*(v16 *)(p + 32) = v;
		*(v16 *)(p + 48) = v;
		p += 64;
	}
	while (p < end) {
		*(v16 *)p = v;
		p += 16;
	}
	return b;
}

// a w-byte pattern repeated across 16 bytes
static inline v16
pattern(const void *p, size_t w)
{
	v16 v;

	for (size_t i = 0; i < 16; i++) {
		v[i] = ((const unsigned char *)p)[i % w];
	}
	return v;
}

void
_platform_bzero(void *s, size_t n)
{
	_platform_memset(s, 0, n);
}

void
_platform_memset_pattern4(void *b, const void *pattern4, size_t len)
{
	fill16(b, pattern(pattern4, 4), len);
}

void
_platform_memset_pattern8(void *b, const void *pattern8, size_t len)
{
	fill16(b, pattern(pattern8, 8), len);
}

void
_platform_memset_pattern16(void *b, const void *pattern16, size_t len)
{
	fill16(b, *(const v16 *)pattern16, len);
}

#if VARIANT_STATIC
void *
memmove(void *dst, const void *src, size_t n)
{
	return _platform_memmove(dst, src, n);
}

void *
memcpy(void *dst, const void *src, size_t n)
{
	return _platform_memmove(dst, src, n);
}

void *
memset(void *b, int c, size_t len)
{
	return _platform_memset(b, c, len);
}

void
bzero(void *s, size_t n)
{
	_platform_bzero(s, n);
}

void
__bzero(void *s, size_t n)
{
	_platform_bzero(s, n);
}

void
memset_pattern4(void *b, const void *pattern4, size_t len)
{
	_platform_memset_pattern4(b, pattern4, len);
}

void
memset_pattern8(void *b, const void *pattern8, size_t len)
{
	_platform_memset_pattern8(b, pattern8, len);
}

void
memset_pattern16(void *b, const void *pattern16, size_t len)
{
	_platform_memset_pattern16(b, pattern16, len);
}
#endif

#endif
