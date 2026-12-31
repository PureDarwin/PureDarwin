#!/usr/bin/env bash
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Source edits that let FEXCore build for arm64 Darwin. Run from the FEX source root.
set -e
sed -i 's/elseif (NOT (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))/elseif (NOT (WIN32 OR APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))/' CMakeLists.txt
# raw Linux system calls go through the Darwin emulation in pd_fex_compat.c
grep -rlZ 'syscall(SYS_' FEXCore FEXHeaderUtils | xargs -0 sed -i -E 's/(::)?\bsyscall\(SYS_/pd_linux_syscall(SYS_/g'
# Darwin's pthread_rwlock_t is 200 bytes and pushes the thread state past its two pages; nothing uses this lock
sed -i 's|^  std::shared_mutex ObjectCacheRefCounter {};|#ifndef __APPLE__\n&\n#endif|' FEXCore/include/FEXCore/Debug/InternalThreadState.h
grep -q '#ifndef __APPLE__' FEXCore/include/FEXCore/Debug/InternalThreadState.h
# Darwin's uint64_t is unsigned long long, not size_t's unsigned long
sed -i 's|auto BytesToWrite = std::min(AlignUp|auto BytesToWrite = std::min<uint64_t>(AlignUp|' FEXCore/Source/Interface/Core/CodeCache.cpp
sed -i 's|WaitPred<std::less_equal<>, size_t>(reinterpret_cast<size_t\*>(&BufferOffset)|WaitPred<std::less_equal<>, uint64_t>(reinterpret_cast<uint64_t*>(\&BufferOffset)|' FEXCore/Source/Interface/Core/CodeCache.cpp
grep -q 'WaitPred<std::less_equal<>, uint64_t>' FEXCore/Source/Interface/Core/CodeCache.cpp
# PureDarwin keeps W^X for ordinary mappings: JIT code buffers must be MAP_JIT, which may be RWX
sed -i 's/PROT_READ | PROT_WRITE | (Execute ? PROT_EXEC : 0), MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)/PROT_READ | PROT_WRITE | (Execute ? PROT_EXEC : 0), MAP_PRIVATE | MAP_ANONYMOUS | PD_MAP_JIT(Execute), -1, 0)/' FEXCore/include/FEXCore/Utils/AllocatorHooks.h
test "$(grep -c 'PD_MAP_JIT(Execute)' FEXCore/include/FEXCore/Utils/AllocatorHooks.h)" = 2
# The first layer is always the MetaLayer Initialize() just added. dynamic_cast across FEXCore's
# hidden-visibility type_info returns null on Darwin, so cast statically
sed -i 's|Meta = dynamic_cast<MetaLayer\*>(ConfigLayers.begin()->second.get());|Meta = static_cast<MetaLayer*>(ConfigLayers.begin()->second.get());|' FEXCore/Source/Interface/Config/Config.cpp
grep -q 'Meta = static_cast<MetaLayer\*>' FEXCore/Source/Interface/Config/Config.cpp
# fextl containers allocate with alignment 1; Darwin's aligned_alloc refuses alignments below a pointer
sed -i 's|^  return ::aligned_alloc(a, s);|  return ::aligned_alloc(a < sizeof(void*) ? sizeof(void*) : a, (s + sizeof(void*) - 1) \& ~(sizeof(void*) - 1));|' FEXCore/Source/Utils/AllocatorHooks.cpp
grep -q 'aligned_alloc(a < sizeof(void\*)' FEXCore/Source/Utils/AllocatorHooks.cpp
# A Darwin guest call can change rip (sigreturn, a signal delivered on the way out), so it ends its block as on Windows
python3 - <<'PY'
p = 'FEXCore/Source/Interface/Core/X86Tables/X86Tables.h'
s = open(p).read()
old = '#ifndef _WIN32\n  constexpr uint32_t DEFAULT_SYSCALL_FLAGS = FLAGS_NO_OVERLAY;'
assert old in s
s = s.replace(old, '#if !defined(_WIN32) && !defined(__APPLE__)\n  constexpr uint32_t DEFAULT_SYSCALL_FLAGS = FLAGS_NO_OVERLAY;')
open(p, 'w').write(s)
PY
# x86_64 Darwin keeps the CPU number in the low 12 bits of the IDT limit and libdispatch indexes
# per-CPU heaps with it: Linux's 0xfff would run off the end, so every thread reports CPU 0
python3 - <<'PY'
p = 'FEXCore/Source/Interface/Core/OpcodeDispatcher.cpp'
s = open(p).read()
old = '  _StoreMemGPRAutoTSO(OpSize::i16Bit, DestAddress, Constant(0xfff));\n  _StoreMemGPRAutoTSO(IDTStoreSize'
assert s.count(old) == 1
s = s.replace(old, '#ifdef __APPLE__\n  _StoreMemGPRAutoTSO(OpSize::i16Bit, DestAddress, Constant(0));\n#else\n  _StoreMemGPRAutoTSO(OpSize::i16Bit, DestAddress, Constant(0xfff));\n#endif\n  _StoreMemGPRAutoTSO(IDTStoreSize')
open(p, 'w').write(s)
PY
