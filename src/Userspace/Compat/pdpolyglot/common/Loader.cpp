// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: logging, guest paths, and loading a guest Mach-O and its dyld the way
// the kernel would for a native one. Shared by both directions.

#include "Common.h"

#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <mach/machine.h>

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <algorithm>

namespace pdpolyglot {

const GuestArch* Guest;
bool Verbose;

void Log(const char* fmt, ...) {
  if (!Verbose) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "pdpolyglot: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
}

void Die(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "pdpolyglot: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  _exit(127);
}

const char* MapGuestPath(const char* path, char* buf, size_t bufSize) {
  if (!path || path[0] != '/') {
    return path;
  }
  // already inside the root, or the root itself
  const char* root = Guest->Root;
  size_t rootLen = strlen(root);
  if (strncmp(path, root, rootLen) == 0 && (path[rootLen] == '/' || path[rootLen] == '\0')) {
    return path;
  }
  if (snprintf(buf, bufSize, "%s%s", root, path) >= (int)bufSize) {
    return path;
  }
  struct stat st;
  if (lstat(buf, &st) != 0) {
    return path;
  }
  return buf;
}

uint64_t SysctlU64(const char* name, uint64_t fallback) {
  uint64_t v64 = 0;
  size_t len = sizeof(v64);
  if (sysctlbyname(name, &v64, &len, nullptr, 0) != 0) {
    return fallback;
  }
  if (len == sizeof(uint32_t)) {
    uint32_t v32;
    memcpy(&v32, &v64, sizeof(v32));
    return v32;
  }
  return v64;
}

namespace {

// Finds the guest image in a thin or fat file, the plain subtype before arm64e. Returns its file offset and size.
bool FindGuestSlice(int fd, off_t& off, off_t& size) {
  struct stat st;
  if (fstat(fd, &st) != 0) {
    return false;
  }
  uint32_t magic;
  if (pread(fd, &magic, sizeof(magic), 0) != sizeof(magic)) {
    return false;
  }
  if (magic == MH_MAGIC_64) {
    off = 0;
    size = st.st_size;
    return true;
  }
  if (magic == FAT_CIGAM || magic == FAT_CIGAM_64) {
    fat_header fh;
    pread(fd, &fh, sizeof(fh), 0);
    uint32_t n = OSSwapBigToHostInt32(fh.nfat_arch);
    bool is64 = magic == FAT_CIGAM_64;
    bool found = false;
    for (uint32_t i = 0; i < n && i < 32; i++) {
      if (is64) {
        fat_arch_64 fa;
        pread(fd, &fa, sizeof(fa), sizeof(fh) + i * sizeof(fa));
        bool plain = (OSSwapBigToHostInt32(fa.cpusubtype) & ~CPU_SUBTYPE_MASK) != CPU_SUBTYPE_ARM64E;
        if ((cpu_type_t)OSSwapBigToHostInt32(fa.cputype) == Guest->CpuType && (plain || !found)) {
          off = OSSwapBigToHostInt64(fa.offset);
          size = OSSwapBigToHostInt64(fa.size);
          found = true;
          if (plain) {
            break;
          }
        }
      } else {
        fat_arch fa;
        pread(fd, &fa, sizeof(fa), sizeof(fh) + i * sizeof(fa));
        bool plain = (OSSwapBigToHostInt32(fa.cpusubtype) & ~CPU_SUBTYPE_MASK) != CPU_SUBTYPE_ARM64E;
        if ((cpu_type_t)OSSwapBigToHostInt32(fa.cputype) == Guest->CpuType && (plain || !found)) {
          off = OSSwapBigToHostInt32(fa.offset);
          size = OSSwapBigToHostInt32(fa.size);
          found = true;
          if (plain) {
            break;
          }
        }
      }
    }
    return found;
  }
  return false;
}

int ProtFromVM(vm_prot_t p) {
  int prot = 0;
  if (p & VM_PROT_READ) {
    prot |= PROT_READ;
  }
  if (p & VM_PROT_WRITE) {
    prot |= PROT_WRITE;
  }
  if (p & VM_PROT_EXECUTE) {
    prot |= PROT_EXEC;
  }
  // The translator reads guest code, the host CPU never runs it: readable is what
  // matters, and W^X forbids writable+executable file mappings
  if (prot != 0) {
    prot |= PROT_READ;
  }
  if ((prot & PROT_WRITE) && (prot & PROT_EXEC)) {
    prot &= ~PROT_EXEC;
  }
  return prot;
}

// LC_UNIXTHREAD: cmd, cmdsize, flavor, count, then the thread state. The entry pc
// is register 16 of x86_THREAD_STATE64 (rip) and 32 of ARM_THREAD_STATE64 (pc)
bool UnixThreadEntry(const load_command* lc, uint64_t& pc) {
  auto* words = reinterpret_cast<const uint32_t*>(lc);
  size_t index;
  if (words[2] == 4 /* x86_THREAD_STATE64 */) {
    index = 16;
  } else if (words[2] == 6 /* ARM_THREAD_STATE64 */) {
    index = 32;
  } else {
    return false;
  }
  if (16 + (index + 1) * 8 > lc->cmdsize) {
    return false;
  }
  memcpy(&pc, reinterpret_cast<const uint8_t*>(lc) + 16 + index * 8, sizeof(pc));
  return true;
}

} // namespace

LoadedImage MapMachO(const char* path, uint32_t wantType) {
  LoadedImage img {};
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    Die("cannot open %s: %s", path, strerror(errno));
  }
  off_t sliceOff = 0, sliceSize = 0;
  if (!FindGuestSlice(fd, sliceOff, sliceSize)) {
    Die("%s: no %s image", path, Guest->Machine);
  }
  mach_header_64 mh;
  if (pread(fd, &mh, sizeof(mh), sliceOff) != sizeof(mh) || mh.magic != MH_MAGIC_64 || mh.cputype != Guest->CpuType) {
    Die("%s: not a %s Mach-O", path, Guest->Machine);
  }
  if (mh.filetype != wantType) {
    Die("%s: unexpected Mach-O file type %u", path, mh.filetype);
  }
  std::vector<uint8_t> cmds(mh.sizeofcmds);
  if (pread(fd, cmds.data(), cmds.size(), sliceOff + sizeof(mh)) != (ssize_t)cmds.size()) {
    Die("%s: short load commands", path);
  }

  // span of everything but __PAGEZERO
  uint64_t lo = UINT64_MAX, hi = 0;
  for (size_t off = 0, i = 0; i < mh.ncmds && off + sizeof(load_command) <= cmds.size(); i++) {
    auto* lc = reinterpret_cast<load_command*>(cmds.data() + off);
    if (lc->cmd == LC_SEGMENT_64) {
      auto* sc = reinterpret_cast<segment_command_64*>(lc);
      if (sc->initprot != 0 || sc->maxprot != 0) {
        lo = std::min<uint64_t>(lo, sc->vmaddr);
        hi = std::max<uint64_t>(hi, sc->vmaddr + sc->vmsize);
      }
    }
    off += lc->cmdsize;
  }
  if (lo >= hi) {
    Die("%s: no segments", path);
  }
  // 4K is the finest either host maps, and arm64's 16K segments are 4K aligned too
  lo &= ~0xFFFULL;
  hi = (hi + 0xFFF) & ~0xFFFULL;

  // Non-PIE executables want their link address, PIE ones and dyld go anywhere
  bool fixed = mh.filetype == MH_EXECUTE && !(mh.flags & MH_PIE);
  void* want = fixed ? reinterpret_cast<void*>(lo) : reinterpret_cast<void*>(0x100000000ULL);
  void* base = mmap(want, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANON | (fixed ? MAP_FIXED : 0), -1, 0);
  if (base == MAP_FAILED) {
    Die("%s: cannot reserve %llu bytes: %s", path, (unsigned long long)(hi - lo), strerror(errno));
  }
  img.Base = reinterpret_cast<uint64_t>(base);
  img.Size = hi - lo;
  img.Slide = img.Base - lo;

  for (size_t off = 0, i = 0; i < mh.ncmds && off + sizeof(load_command) <= cmds.size(); i++) {
    auto* lc = reinterpret_cast<load_command*>(cmds.data() + off);
    if (lc->cmd == LC_SEGMENT_64) {
      auto* sc = reinterpret_cast<segment_command_64*>(lc);
      if (sc->initprot == 0 && sc->maxprot == 0) {
        off += lc->cmdsize;
        continue;
      }
      uint64_t addr = sc->vmaddr + img.Slide;
      int prot = ProtFromVM(sc->initprot);
      uint64_t fileMapped = (sc->filesize + 0xFFF) & ~0xFFFULL;
      if (sc->filesize) {
        void* r = mmap(reinterpret_cast<void*>(addr), fileMapped, prot | PROT_READ, MAP_PRIVATE | MAP_FIXED, fd, sliceOff + sc->fileoff);
        if (r == MAP_FAILED) {
          Die("%s: cannot map %.16s: %s", path, sc->segname, strerror(errno));
        }
        // the rest of a partial last page is zero fill
        if ((sc->filesize & 0xFFF) && (prot & PROT_WRITE)) {
          memset(reinterpret_cast<void*>(addr + sc->filesize), 0, fileMapped - sc->filesize);
        }
        if (sc->fileoff == 0) {
          img.Header = addr;
        }
      }
      if (sc->vmsize > fileMapped) {
        void* r = mmap(reinterpret_cast<void*>(addr + fileMapped), sc->vmsize - fileMapped, prot, MAP_PRIVATE | MAP_FIXED | MAP_ANON, -1, 0);
        if (r == MAP_FAILED) {
          Die("%s: cannot zero fill %.16s: %s", path, sc->segname, strerror(errno));
        }
      }
      Log("%s: %.16s at 0x%llx size 0x%llx prot %d", path, sc->segname, (unsigned long long)addr, (unsigned long long)sc->vmsize, prot);
    } else if (lc->cmd == LC_UNIXTHREAD) {
      uint64_t pc;
      if (UnixThreadEntry(lc, pc)) {
        img.Entry = pc + img.Slide;
      }
    } else if (lc->cmd == LC_MAIN) {
      img.EntryOff = reinterpret_cast<entry_point_command*>(lc)->entryoff;
    } else if (lc->cmd == LC_LOAD_DYLINKER) {
      auto* dc = reinterpret_cast<dylinker_command*>(lc);
      img.Dylinker = reinterpret_cast<const char*>(lc) + dc->name.offset;
    }
    off += lc->cmdsize;
  }
  close(fd);
  if (!img.Header) {
    Die("%s: no segment maps the Mach-O header", path);
  }
  return img;
}

GuestStack AllocateStack(uint64_t size) {
  void* r = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (r == MAP_FAILED) {
    Die("cannot allocate the guest stack");
  }
  return {reinterpret_cast<uint64_t>(r), size};
}

uint64_t BuildStack(const GuestStack& stack, uint64_t mainHeader, const std::vector<std::string>& args, char** envp,
                    const std::vector<std::string>& apple) {
  uint64_t top = stack.Lo + stack.Size;

  std::vector<std::string> env;
  for (char** e = envp; e && *e; e++) {
    env.emplace_back(*e);
  }

  // strings first, at the top
  uint64_t sp = top;
  auto pushString = [&](const std::string& s) {
    sp -= s.size() + 1;
    memcpy(reinterpret_cast<void*>(sp), s.c_str(), s.size() + 1);
    return sp;
  };
  std::vector<uint64_t> argPtrs, envPtrs, applePtrs;
  for (auto& s : apple) {
    applePtrs.push_back(pushString(s));
  }
  for (auto& s : env) {
    envPtrs.push_back(pushString(s));
  }
  for (auto& s : args) {
    argPtrs.push_back(pushString(s));
  }
  sp &= ~0xFULL;

  size_t words = 1 + 1 + argPtrs.size() + 1 + envPtrs.size() + 1 + applePtrs.size() + 1;
  sp -= words * 8;
  sp &= ~0xFULL;
  auto* w = reinterpret_cast<uint64_t*>(sp);
  size_t i = 0;
  w[i++] = mainHeader;
  w[i++] = argPtrs.size();
  for (auto p : argPtrs) {
    w[i++] = p;
  }
  w[i++] = 0;
  for (auto p : envPtrs) {
    w[i++] = p;
  }
  w[i++] = 0;
  for (auto p : applePtrs) {
    w[i++] = p;
  }
  w[i++] = 0;
  return sp;
}

std::vector<std::string> GuestAppleStrings(const char* program, char** hostApple) {
  std::vector<std::string> out;
  out.push_back(std::string("executable_path=") + program);
  for (char** a = hostApple; a && *a; a++) {
    // these describe the runtime binary, its stack or its CPU, not the guest's
    if (strncmp(*a, "executable_path=", 16) == 0 || strncmp(*a, "executable_file=", 16) == 0 || strncmp(*a, "dyld_file=", 10) == 0 ||
        strncmp(*a, "executable_cdhash=", 18) == 0 || strncmp(*a, "main_stack=", 11) == 0 || strncmp(*a, "pfz=", 4) == 0) {
      continue;
    }
    out.emplace_back(*a);
  }
  return out;
}

} // namespace pdpolyglot
