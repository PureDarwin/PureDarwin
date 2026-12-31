// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: guest mach time and the host kernel's.
//
// A guest counts mach_absolute_time in nanoseconds (its timebase is 1/1, see ForwardMach),
// read from the counter without a system call. The host kernel counts in its own timebase.
// Every deadline or interval a guest hands the kernel in mach units is converted here:
// kevent timers with NOTE_MACHTIME, mach_wait_until and the mk_timer traps.

#include "Common.h"
#include "Threads.h"

#include <string.h>
#include <sys/event.h>

#include <mach/mach.h>
#include <mach/mach_time.h>

#include <vector>

namespace pdpolyglot {
namespace {

mach_timebase_info_data_t HostBase() {
  static mach_timebase_info_data_t base = [] {
    mach_timebase_info_data_t b {};
    mach_timebase_info(&b);
    if (!b.numer || !b.denom) {
      b.numer = b.denom = 1;
    }
    return b;
  }();
  return base;
}

uint64_t NsToHost(uint64_t ns) {
  auto b = HostBase();
  return (uint64_t)((unsigned __int128)ns * b.denom / b.numer);
}

uint64_t HostToNs(uint64_t abs) {
  auto b = HostBase();
  return (uint64_t)((unsigned __int128)abs * b.numer / b.denom);
}

// The guest's own clock, as the x86_64 commpage describes it: the raw counter in nanoseconds
uint64_t GuestNow() {
#if defined(__arm64__)
  uint64_t count, freq;
  __asm__ volatile("isb\n mrs %0, cntvct_el0" : "=r"(count));
  __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
  if (freq) {
    return (uint64_t)((unsigned __int128)count * 1000000000ULL / freq);
  }
#endif
  return HostToNs(mach_absolute_time());
}

uint64_t DeadlineToHost(uint64_t guest, bool continuous) {
  if (guest == 0 || guest == UINT64_MAX) {
    return guest;
  }
  const int64_t delta = (int64_t)(guest - GuestNow());
  const uint64_t now = continuous ? mach_continuous_time() : mach_absolute_time();
  if (delta <= 0) {
    // already due
    return now;
  }
  return now + NsToHost((uint64_t)delta);
}

uint64_t DeadlineToGuest(uint64_t host) {
  if (host == 0 || host == UINT64_MAX) {
    return host;
  }
  const int64_t delta = (int64_t)(host - mach_absolute_time());
  const uint64_t now = GuestNow();
  return delta <= 0 ? now : now + HostToNs((uint64_t)delta);
}

// The timer fields of one change, which kevent_qos_s and kevent64_s keep in different places
void ConvertTimer(int16_t filter, uint32_t fflags, int64_t* data, uint64_t* leeway) {
  if (filter == EVFILT_TIMER) {
    Log("kevent timer: fflags 0x%x data %lld leeway %llu, guest now %llu", fflags, (long long)*data,
        (unsigned long long)(leeway ? *leeway : 0), (unsigned long long)GuestNow());
  }
  if (filter != EVFILT_TIMER || !(fflags & (NOTE_MACHTIME | NOTE_MACH_CONTINUOUS_TIME))) {
    return;
  }
  if (fflags & NOTE_ABSOLUTE) {
    *data = (int64_t)DeadlineToHost((uint64_t)*data, fflags & NOTE_MACH_CONTINUOUS_TIME);
  } else {
    *data = (int64_t)NsToHost((uint64_t)*data);
  }
  if ((fflags & NOTE_LEEWAY) && leeway) {
    *leeway = NsToHost(*leeway);
  }
}

bool NeedsConversion(int16_t filter, uint32_t fflags) {
  return filter == EVFILT_TIMER && ((fflags & (NOTE_MACHTIME | NOTE_MACH_CONTINUOUS_TIME)) || Verbose);
}

// Kernel event structures, sys/event.h
struct KeventQos {
  uint64_t Ident;
  int16_t Filter;
  uint16_t Flags;
  int32_t Qos;
  uint64_t Udata;
  uint32_t Fflags;
  uint32_t Xflags;
  int64_t Data;
  uint64_t Ext[4];
};
static_assert(sizeof(KeventQos) == 72);

struct Kevent64 {
  uint64_t Ident;
  int16_t Filter;
  uint16_t Flags;
  uint32_t Fflags;
  int64_t Data;
  uint64_t Udata;
  uint64_t Ext[2];
};
static_assert(sizeof(Kevent64) == 48);

thread_local std::vector<uint8_t> ChangeCopy;

template <typename T>
uint64_t ConvertList(uint64_t list, uint64_t count, bool inPlace, uint64_t leewayExt) {
  auto* src = reinterpret_cast<T*>(list);
  bool any = false;
  for (uint64_t i = 0; i < count && !any; i++) {
    any = NeedsConversion(src[i].Filter, src[i].Fflags);
  }
  if (!any) {
    return list;
  }
  T* dst = src;
  if (!inPlace) {
    // the guest's change list stays as it wrote it
    ChangeCopy.resize(count * sizeof(T));
    memcpy(ChangeCopy.data(), src, count * sizeof(T));
    dst = reinterpret_cast<T*>(ChangeCopy.data());
  }
  for (uint64_t i = 0; i < count; i++) {
    ConvertTimer(dst[i].Filter, dst[i].Fflags, &dst[i].Data, &dst[i].Ext[leewayExt]);
    if (dst[i].Filter == EVFILT_TIMER) {
      Log("  timer ident 0x%llx flags 0x%x -> host data %lld leeway %llu, host now %llu", (unsigned long long)dst[i].Ident, dst[i].Flags,
          (long long)dst[i].Data, (unsigned long long)dst[i].Ext[leewayExt], (unsigned long long)mach_absolute_time());
    }
  }
  return reinterpret_cast<uint64_t>(dst);
}

} // namespace

uint64_t GuestKeventChanges(uint32_t number, uint64_t list, uint64_t count) {
  if (!list || !count || count > 4096) {
    return list;
  }
  // kevent64 is kevent64_s, kevent_qos and kevent_id kevent_qos_s, the leeway in ext[1] of both
  if (number == 369) {
    return ConvertList<Kevent64>(list, count, false, 1);
  }
  return ConvertList<KeventQos>(list, count, false, 1);
}

void GuestKeventReturn(uint64_t list, uint64_t count) {
  if (list && count && count <= 4096) {
    ConvertList<KeventQos>(list, count, true, 1);
  }
}

uint64_t GuestDeadlineToHost(uint64_t deadline) {
  uint64_t host = DeadlineToHost(deadline, false);
  Log("deadline %llu guest (now %llu) -> %llu host (now %llu)", (unsigned long long)deadline, (unsigned long long)GuestNow(),
      (unsigned long long)host, (unsigned long long)mach_absolute_time());
  return host;
}

uint64_t GuestIntervalToHost(uint64_t ns) {
  return NsToHost(ns);
}

uint64_t HostDeadlineToGuest(uint64_t deadline) {
  return DeadlineToGuest(deadline);
}

} // namespace pdpolyglot
