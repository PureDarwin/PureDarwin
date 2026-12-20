// CoreSymbolication.h - PD's own symbolicator, the subset of calls libproc makes, shaped by those calls
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_CORESYMBOLICATION_H
#define PD_CORESYMBOLICATION_H

#include <stdbool.h>
#include <stdint.h>
#include <mach/mach.h>

#ifdef __cplusplus
extern "C" {
#endif

// a handle is an object pointer plus an index, a symbol is its owner and its slot
typedef struct {
	void *obj;
	uintptr_t idx;
} CSTypeRef;

typedef CSTypeRef CSSymbolicatorRef;
typedef CSTypeRef CSSymbolOwnerRef;
typedef CSTypeRef CSSymbolRef;
typedef CSTypeRef CSRegionRef;

typedef struct {
	uint64_t location;
	uint64_t length;
} CSRange;

typedef struct {
	cpu_type_t cpu_type;
	cpu_subtype_t cpu_subtype;
} CSArchitecture;

typedef struct {
	CSSymbolicatorRef symbolicator;
	union {
		struct { uint32_t value; } ping;
		struct { CSSymbolOwnerRef symbolOwner; } dyldLoad;
	} u;
} CSNotificationData;

typedef void (^CSNotificationBlock)(uint32_t type, CSNotificationData data);
typedef void (^CSSymbolOwnerIterator)(CSSymbolOwnerRef owner);
typedef void (^CSSymbolIterator)(CSSymbolRef symbol);

#define kCSNull ((CSTypeRef){ 0, 0 })
#define kCSNow 0x8000000000000000ULL

enum {
	kCSNotificationPing = 1,
	kCSNotificationInitialized = 0x10,
	kCSNotificationDyldLoad = 0x100,
	kCSNotificationDyldUnload = 0x101,
	kCSNotificationTimeout = 0x1002,
	kCSNotificationTaskExit = 0x1000,
	kCSNotificationFini = 0x80000000,
	kCSNotificationTaskMain = 0x10000,
};

enum {
	kCSSymbolicatorDefaultCreateFlags = 0,
	kCSSymbolicatorTrackDyldActivity = 1,
	kCSSymbolicatorDisallowDsymData = 0x100,
	kCSSymbolicatorUseSlidKernelAddresses = 0x80000000,
};

enum {
	kCSSymbolOwnerDataEmpty = 0x1,
	kCSSymbolOwnerDataFoundDsym = 0x10,
	kCSSymbolOwnerIsAOut = 0x2,
};

extern const CSArchitecture kCSArchitectureArm;
extern const CSArchitecture kCSArchitectureArm64;
extern const CSArchitecture kCSArchitectureArm64_32;

bool CSIsNull(CSTypeRef ref);
void CSRelease(CSTypeRef ref);
bool CSArchitectureIs64Bit(CSArchitecture arch);
bool CSArchitectureMatchesArchitecture(CSArchitecture a, CSArchitecture b);
const char *CSDemangleSymbolName(const char *mangled);

CSSymbolicatorRef CSSymbolicatorCreateWithTaskFlagsAndNotification(task_t task, uint32_t flags, CSNotificationBlock notify);
void CSSymbolicatorSubscribeToTaskMainNotification(CSSymbolicatorRef s);
pid_t CSSymbolicatorGetPid(CSSymbolicatorRef s);
task_t CSSymbolicatorGetTask(CSSymbolicatorRef s);
CSArchitecture CSSymbolicatorGetArchitecture(CSSymbolicatorRef s);
CSSymbolOwnerRef CSSymbolicatorGetAOutSymbolOwner(CSSymbolicatorRef s);
long CSSymbolicatorForeachSymbolOwnerAtTime(CSSymbolicatorRef s, uint64_t time, CSSymbolOwnerIterator it);
long CSSymbolicatorForeachSymbolOwnerWithFlagsAtTime(CSSymbolicatorRef s, uint32_t flags, uint64_t time, CSSymbolOwnerIterator it);
long CSSymbolicatorForeachSymbolOwnerWithPathAtTime(CSSymbolicatorRef s, const char *path, uint64_t time, CSSymbolOwnerIterator it);
long CSSymbolicatorForeachSymbolOwnerWithNameAtTime(CSSymbolicatorRef s, const char *name, uint64_t time, CSSymbolOwnerIterator it);
long CSSymbolicatorForeachSymbolWithNameAtTime(CSSymbolicatorRef s, const char *name, uint64_t time, CSSymbolIterator it);
long CSSymbolicatorForeachSymbolWithMangledNameAtTime(CSSymbolicatorRef s, const char *name, uint64_t time, CSSymbolIterator it);
CSSymbolOwnerRef CSSymbolicatorGetSymbolOwnerWithAddressAtTime(CSSymbolicatorRef s, mach_vm_address_t addr, uint64_t time);
CSSymbolRef CSSymbolicatorGetSymbolWithAddressAtTime(CSSymbolicatorRef s, mach_vm_address_t addr, uint64_t time);

const char *CSSymbolOwnerGetName(CSSymbolOwnerRef o);
const char *CSSymbolOwnerGetPath(CSSymbolOwnerRef o);
mach_vm_address_t CSSymbolOwnerGetBaseAddress(CSSymbolOwnerRef o);
CSArchitecture CSSymbolOwnerGetArchitecture(CSSymbolOwnerRef o);
uintptr_t CSSymbolOwnerGetTransientUserData(CSSymbolOwnerRef o);
void CSSymbolOwnerSetTransientUserData(CSSymbolOwnerRef o, uintptr_t v);
long CSSymbolOwnerForeachSymbol(CSSymbolOwnerRef o, CSSymbolIterator it);
long CSSymbolOwnerForeachSymbolWithName(CSSymbolOwnerRef o, const char *name, CSSymbolIterator it);
long CSSymbolOwnerForeachSymbolWithMangledName(CSSymbolOwnerRef o, const char *name, CSSymbolIterator it);
CSSymbolRef CSSymbolOwnerGetSymbolWithAddress(CSSymbolOwnerRef o, mach_vm_address_t addr);

const char *CSSymbolGetName(CSSymbolRef s);
const char *CSSymbolGetMangledName(CSSymbolRef s);
CSRange CSSymbolGetRange(CSSymbolRef s);
CSSymbolOwnerRef CSSymbolGetSymbolOwner(CSSymbolRef s);
bool CSSymbolIsFunction(CSSymbolRef s);
bool CSSymbolIsDyldStub(CSSymbolRef s);
bool CSSymbolIsUnnamed(CSSymbolRef s);
bool CSSymbolIsObjcMethod(CSSymbolRef s);
bool CSSymbolIsThumb(CSSymbolRef s);
bool CSSymbolIsArm(CSSymbolRef s);

#ifdef __cplusplus
}
#endif

#endif
