/* PureDarwin: Darwin keeps SCTLR_EL1.UCT clear, as Apple's kernel does, so an EL0 read of CTR_EL0
 * traps (SIGILL). Its answer for the line size is hw.cachelinesize, which
 * the kernel reads from CCSIDR. Both fields mesa uses, CWG and DminLine, are built from it. */
#include <sys/sysctl.h>

static uint32_t
get_ctr_el0(void)
{
   uint64_t line = 0;
   size_t len = sizeof(line);
   uint32_t words_log2 = 0;

   if (sysctlbyname("hw.cachelinesize", &line, &len, NULL, 0) != 0 || line < 4)
      line = 64;
   while ((4ull << words_log2) < line && words_log2 < 15)
      words_log2++;
   return (words_log2 << 24) | (words_log2 << 16);
}
