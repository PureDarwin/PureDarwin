#include <sys/stat.h>

/* arm64 only has the 64-bit inode calls, under their plain names */
#if !defined(__arm64__)
extern int pd_fstat_inode64(int fd, struct stat *sb) __asm("_fstat$INODE64");

int
fstat(int fd, struct stat *sb)
{
    return pd_fstat_inode64(fd, sb);
}
#endif
