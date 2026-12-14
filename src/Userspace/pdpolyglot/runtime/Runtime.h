// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: runs x86_64 Darwin programs on arm64 PureDarwin through FEXCore.
#pragma once

#include <cstddef>
#include <cstdint>

namespace FEXCore::Context {
class Context;
}
namespace FEXCore::HLE {
class SyscallHandler;
}

namespace pdpolyglot {

// Where the x86_64 dyld, libSystem and friends live. Absolute guest paths are
// looked up under this root first.
constexpr const char* X86Root = "/usr/libexec/pdpolyglot/x86_64";

// x86_64 commpage, osfmk/i386/cpu_capabilities.h
constexpr uint64_t X86CommpageBase = 0x00007fffffe00000ULL;
constexpr size_t X86CommpageSize = 0x2000;

extern FEXCore::Context::Context* CTX;
extern bool Verbose;

void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
[[noreturn]] void Die(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Rewrites an absolute guest path to its x86_64 root copy when one exists.
// Returns the path to hand to the host, buf or path itself.
const char* MapGuestPath(const char* path, char* buf, size_t bufSize);

FEXCore::HLE::SyscallHandler* CreateSyscallHandler();

} // namespace pdpolyglot
