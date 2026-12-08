# PureDarwin: replaces mesa's EL0 read of CTR_EL0 in src/util/cache_ops_aarch64.c with the Darwin
# version in cache_ops_darwin_ctr.c, under __APPLE__
import sys

path, repl = sys.argv[1], open(sys.argv[2]).read()
s = open(path).read()
a = """static uint32_t
get_ctr_el0(void)
{
   uint32_t ctr_el0;
   __asm("mrs\\t%x0, ctr_el0" : "=r"(ctr_el0));
   return ctr_el0;
}
"""
assert s.count(a) == 1, "cache_ops_aarch64.c: get_ctr_el0 changed"
s = s.replace(a, "#ifdef __APPLE__\n" + repl + "#else\n" + a + "#endif\n")
open(path, "w").write(s)
