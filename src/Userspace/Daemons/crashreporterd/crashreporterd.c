// crashreporterd.c - receives corpses from the kernel and writes .ips crash reports
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "crashreporterd.h"

#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <mach/mach_vm.h>
#include <mach/ndr.h>
#include <pwd.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>
#include <uuid/uuid.h>

#define REPORT_DIR "/Library/Logs/DiagnosticReports"

// kcdata item types the report reads, from xnu's kern/kcdata.h
#define KCDATA_TYPE_CONTAINER_BEGIN 0x13
#define KCDATA_TYPE_BUFFER_END 0xF19158EDu
#define KCDATA_TYPE_ARRAY_PAD0 0x20
#define CI_PID 0x805
#define CI_PPID 0x806
#define CI_PROC_NAME 0x809
#define CI_PROC_STARTTIME 0x80B
#define CI_EXCEPTION_CODES 0x80E
#define CI_PROC_PATH 0x80F
#define CI_UID 0x812
#define CI_CPUTYPE 0x816
#define CI_CRASHED_THREADID 0x81A
#define CI_EXCEPTION_TYPE 0x838

#define MSGID_RAISE 2405

struct crashinfo {
	int pid, ppid, uid, cputype, etype;
	int64_t codes[2];
	uint64_t crashed_tid;
	int64_t start_sec;
	char name[64];
	char path[1024];
};

#pragma pack(push, 4)
struct exc_request {
	mach_msg_header_t head;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t thread;
	mach_msg_port_descriptor_t task;
	NDR_record_t ndr;
	exception_type_t exception;
	mach_msg_type_number_t code_count;
	int64_t code[2];
};

struct exc_reply {
	mach_msg_header_t head;
	NDR_record_t ndr;
	kern_return_t ret;
};
#pragma pack(pop)

static const char *const exc_names[] = {
	"", "EXC_BAD_ACCESS", "EXC_BAD_INSTRUCTION", "EXC_ARITHMETIC", "EXC_EMULATION", "EXC_SOFTWARE",
	"EXC_BREAKPOINT", "EXC_SYSCALL", "EXC_MACH_SYSCALL", "EXC_RPC_ALERT", "EXC_CRASH", "EXC_RESOURCE",
	"EXC_GUARD", "EXC_CORPSE_NOTIFY",
};

static const char *const sig_names[] = {
	"", "SIGHUP", "SIGINT", "SIGQUIT", "SIGILL", "SIGTRAP", "SIGABRT", "SIGEMT", "SIGFPE", "SIGKILL",
	"SIGBUS", "SIGSEGV", "SIGSYS", "SIGPIPE", "SIGALRM", "SIGTERM",
};

// task_map_corpse_info_64 by hand, libSystem does not export the stub
#define MSGID_MAP_CORPSE_INFO_64 3450

static kern_return_t
map_corpse_info(task_t corpse, mach_vm_address_t *addr, mach_vm_size_t *size)
{
	struct {
		mach_msg_header_t head;
		mach_msg_body_t body;
		mach_msg_port_descriptor_t corpse;
	} __attribute__((packed)) req;
	union {
		struct {
			mach_msg_header_t head;
			NDR_record_t ndr;
			kern_return_t ret;
			uint64_t addr, size;
			mach_msg_trailer_t trailer;
		} __attribute__((packed)) ok;
		uint8_t raw[256];
	} rep;
	mach_port_t reply = mig_get_reply_port();
	kern_return_t kr;

	memset(&req, 0, sizeof(req));
	req.head.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE) | MACH_MSGH_BITS_COMPLEX;
	req.head.msgh_size = sizeof(req);
	req.head.msgh_remote_port = mach_task_self();
	req.head.msgh_local_port = reply;
	req.head.msgh_id = MSGID_MAP_CORPSE_INFO_64;
	req.body.msgh_descriptor_count = 1;
	req.corpse.name = corpse;
	req.corpse.disposition = MACH_MSG_TYPE_COPY_SEND;
	req.corpse.type = MACH_MSG_PORT_DESCRIPTOR;

	// send and receive share one buffer
	memcpy(rep.raw, &req, sizeof(req));
	kr = mach_msg(&rep.ok.head, MACH_SEND_MSG | MACH_RCV_MSG, sizeof(req), sizeof(rep), reply,
	    MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
	if (kr != KERN_SUCCESS)
		return kr;
	if (rep.ok.head.msgh_id != MSGID_MAP_CORPSE_INFO_64 + 100)
		return MIG_REPLY_MISMATCH;
	if (rep.ok.head.msgh_size < offsetof(typeof(rep.ok), trailer)) {
		kr = ((mig_reply_error_t *)&rep)->RetCode;
		return kr ? kr : MIG_TYPE_ERROR;
	}

	*addr = rep.ok.addr, *size = rep.ok.size;
	return rep.ok.ret;
}

static void
parse_kcdata(const uint8_t *b, uint64_t size, struct crashinfo *ci)
{
	uint64_t off = 16;

	// the first item is the buffer header
	while (off + 16 <= size) {
		uint32_t type = *(uint32_t *)(b + off), len = *(uint32_t *)(b + off + 4);
		const uint8_t *d = b + off + 16;

		if (type == KCDATA_TYPE_BUFFER_END || off + 16 + len > size)
			break;

		switch (type) {
		case CI_PID:
			ci->pid = *(int32_t *)d;
			break;
		case CI_PPID:
			ci->ppid = *(int32_t *)d;
			break;
		case CI_UID:
			ci->uid = *(int32_t *)d;
			break;
		case CI_CPUTYPE:
			ci->cputype = *(int32_t *)d;
			break;
		case CI_EXCEPTION_TYPE:
			ci->etype = *(int32_t *)d;
			break;
		case CI_CRASHED_THREADID:
			ci->crashed_tid = *(uint64_t *)d;
			break;
		case CI_PROC_STARTTIME:
			ci->start_sec = *(int64_t *)d;
			break;
		case CI_EXCEPTION_CODES:
			if (len >= 16)
				memcpy(ci->codes, d, 16);

			break;
		case CI_PROC_NAME:
			strlcpy(ci->name, (const char *)d, len + 1 < sizeof(ci->name) ? len + 1 : sizeof(ci->name));
			break;
		case CI_PROC_PATH:
			strlcpy(ci->path, (const char *)d, len + 1 < sizeof(ci->path) ? len + 1 : sizeof(ci->path));
			break;
		}

		off += 16 + ((len + 15) & ~15u);
	}
}

// --- JSON ---

static void
jstr(FILE *f, const char *s)
{
	fputc('"', f);
	for (; s && *s; s++) {
		unsigned char c = (unsigned char)*s;

		if (c == '"' || c == '\\') {
			fprintf(f, "\\%c", c);
		} else if (c == '\n') {
			fputs("\\n", f);
		} else if (c == '\t') {
			fputs("\\t", f);
		} else if (c < 0x20) {
			fprintf(f, "\\u%04x", c);
		} else {
			fputc(c, f);
		}
	}

	fputc('"', f);
}

static const char *
basename_of(const char *p)
{
	const char *s = strrchr(p, '/');

	return s ? s + 1 : p;
}

static void
write_frames(FILE *f, struct cr_task *ct, struct cr_frame *fr, int n)
{
	fputs("[", f);
	for (int i = 0; i < n; i++) {
		fprintf(f, "%s{\"pc\":%llu,\"imageIndex\":%d", i ? "," : "", (unsigned long long)fr[i].pc, fr[i].image);
		if (fr[i].image >= 0)
			fprintf(f, ",\"imageOffset\":%llu", (unsigned long long)(fr[i].pc - ct->images[fr[i].image].base));

		if (fr[i].symbol) {
			fputs(",\"symbol\":", f);
			jstr(f, fr[i].symbol);
			fprintf(f, ",\"symbolLocation\":%llu", (unsigned long long)(fr[i].pc - fr[i].symaddr));
		}

		fputs("}", f);
	}

	fputs("]", f);
}

static int
thread_regs(struct cr_task *ct, thread_t th, struct cr_regs *r, FILE *f)
{
	memset(r, 0, sizeof(*r));
#if defined(__x86_64__)
	x86_thread_state64_t s;
	x86_exception_state64_t es;
	mach_msg_type_number_t cnt = x86_THREAD_STATE64_COUNT;
	static const char *const names[] = { "rax", "rbx", "rcx", "rdx", "rdi", "rsi", "rbp", "rsp",
		"r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", "rip", "rflags" };
	uint64_t *v = (uint64_t *)&s;

	if (thread_get_state(th, x86_THREAD_STATE64, (thread_state_t)&s, &cnt) != KERN_SUCCESS)
		return -1;

	// thread state order to DWARF order
	r->r[0] = s.__rax, r->r[1] = s.__rdx, r->r[2] = s.__rcx, r->r[3] = s.__rbx;
	r->r[4] = s.__rsi, r->r[5] = s.__rdi, r->r[6] = s.__rbp, r->r[7] = s.__rsp;
	r->r[8] = s.__r8, r->r[9] = s.__r9, r->r[10] = s.__r10, r->r[11] = s.__r11;
	r->r[12] = s.__r12, r->r[13] = s.__r13, r->r[14] = s.__r14, r->r[15] = s.__r15;
	r->pc = s.__rip;

	if (f) {
		fputs("{\"flavor\":\"x86_THREAD_STATE\"", f);
		for (int i = 0; i < 18; i++)
			fprintf(f, ",\"%s\":{\"value\":%llu}", names[i], (unsigned long long)v[i]);

		cnt = x86_EXCEPTION_STATE64_COUNT;
		if (thread_get_state(th, x86_EXCEPTION_STATE64, (thread_state_t)&es, &cnt) == KERN_SUCCESS) {
			fprintf(f, ",\"trap\":{\"value\":%u},\"err\":{\"value\":%u},\"cr2\":{\"value\":%llu}",
			    es.__trapno, es.__err, (unsigned long long)es.__faultvaddr);
		}

		fputs("}", f);
	}
#elif defined(__arm64__)
	arm_thread_state64_t s;
	arm_exception_state64_t es;
	mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;

	if (thread_get_state(th, ARM_THREAD_STATE64, (thread_state_t)&s, &cnt) != KERN_SUCCESS)
		return -1;

	for (int i = 0; i < 29; i++)
		r->r[i] = s.__x[i];

	r->r[29] = arm_thread_state64_get_fp(s);
	r->r[30] = arm_thread_state64_get_lr(s);
	r->r[31] = arm_thread_state64_get_sp(s);
	r->pc = arm_thread_state64_get_pc(s);

	if (f) {
		fputs("{\"flavor\":\"ARM_THREAD_STATE64\",\"x\":[", f);
		for (int i = 0; i < 29; i++)
			fprintf(f, "%s{\"value\":%llu}", i ? "," : "", (unsigned long long)r->r[i]);

		fprintf(f, "],\"fp\":{\"value\":%llu},\"lr\":{\"value\":%llu},\"sp\":{\"value\":%llu},\"pc\":{\"value\":%llu},\"cpsr\":{\"value\":%u}",
		    (unsigned long long)r->r[29], (unsigned long long)r->r[30], (unsigned long long)r->r[31],
		    (unsigned long long)r->pc, s.__cpsr);

		cnt = ARM_EXCEPTION_STATE64_COUNT;
		if (thread_get_state(th, ARM_EXCEPTION_STATE64, (thread_state_t)&es, &cnt) == KERN_SUCCESS) {
			fprintf(f, ",\"far\":{\"value\":%llu},\"esr\":{\"value\":%u}",
			    (unsigned long long)es.__far, es.__esr);
		}

		fputs("}", f);
	}
#endif
	(void)ct;

	return 0;
}

// application specific information, every image's __crash_info
static void
write_asi(FILE *f, struct cr_task *ct)
{
	static char buf[16384];
	int first = 1;

	fputs("{", f);
	for (size_t i = 0; i < ct->nimages; i++) {
		struct cr_image *im = &ct->images[i];
		uint64_t a[8];
		static const char *const keys[] = { NULL, "message", "signature", "backtrace", "message2" };
		int any = 0;

		if (!im->crash_info || im->crash_size < 40 || cr_read(ct->task, im->crash_info, a, 40))
			continue;

		for (int k = 1; k < 5; k++) {
			if (!a[k] || cr_read_string(ct->task, a[k], buf, sizeof(buf)) || !buf[0])
				continue;

			if (!any) {
				fprintf(f, "%s", first ? "" : ",");
				jstr(f, basename_of(im->path));
				fputs(":{", f);
			}

			fprintf(f, "%s\"%s\":", any ? "," : "", keys[k]);
			jstr(f, buf);
			any = 1, first = 0;
		}

		if (any)
			fputs("}", f);
	}

	fputs("}", f);
}

// every executable mapping, with its tag and file, so a pc outside the images can be placed:
// JIT code, trampolines and code loaded without dyld all show up here
static void
write_exec_regions(FILE *f, struct cr_task *ct, pid_t pid)
{
	mach_vm_address_t addr = 0;
	int n = 0;

	for (;;) {
		mach_vm_size_t size = 0;
		natural_t depth = 1;
		vm_region_submap_info_data_64_t info;
		mach_msg_type_number_t count = VM_REGION_SUBMAP_INFO_COUNT_64;
		char path[1024] = "";

		if (mach_vm_region_recurse(ct->task, &addr, &size, &depth, (vm_region_recurse_info_t)&info, &count) != KERN_SUCCESS)
			break;
		if (info.is_submap) {
			depth++;
			continue;
		}
		if ((info.protection & VM_PROT_EXECUTE) && n < 512) {
			if (pid > 0)
				proc_regionfilename(pid, addr, path, sizeof(path));
			fprintf(f, "%s\n{\"start\":%llu,\"end\":%llu,\"prot\":%d,\"maxProt\":%d,\"tag\":%u,\"share\":%u,\"path\":",
			    n ? "," : "", (unsigned long long)addr, (unsigned long long)(addr + size), info.protection,
			    info.max_protection, info.user_tag, info.share_mode);
			jstr(f, path);
			fputs("}", f);
			n++;
		}
		addr += size;
	}
}

static void
iso_time(char *buf, size_t n, time_t t, int usec)
{
	struct tm tm;
	char z[8];

	localtime_r(&t, &tm);
	strftime(buf, n, "%Y-%m-%d %H:%M:%S", &tm);
	strftime(z, sizeof(z), "%z", &tm);
	snprintf(buf + strlen(buf), n - strlen(buf), ".%02d %s", usec / 10000, z);
}

static void
sysctl_str(const char *name, char *buf, size_t n)
{
	size_t len = n;

	if (sysctlbyname(name, buf, &len, NULL, 0) != 0)
		strlcpy(buf, "", n);
}

static void
mkdirs_for(const char *dir, uid_t uid, gid_t gid)
{
	char p[1024];

	strlcpy(p, dir, sizeof(p));
	for (char *s = p + 1; ; s++) {
		if (*s == '/' || *s == 0) {
			char c = *s;

			*s = 0;
			if (mkdir(p, 0755) == 0 && uid)
				chown(p, uid, gid);

			*s = c;
			if (!c)
				break;
		}
	}
}

static void
report(task_t task, int notify_type)
{
	struct cr_task ct = { .task = task };
	struct crashinfo ci = { .pid = -1 };
	mach_vm_address_t kaddr = 0;
	mach_vm_size_t ksize = 0;
	thread_act_array_t threads = NULL;
	mach_msg_type_number_t nthreads = 0;
	static struct cr_frame frames[CR_MAX_FRAMES], crashed[CR_MAX_FRAMES];
	int ncrashed = 0, faulting = -1, sig, origexc;
	char *body = NULL, now[64], launch[64], osver[64], osbuild[64], model[64], dir[1024], file[1200];
	size_t bodylen = 0;
	struct timeval tv;
	FILE *f;
	uid_t ouid = 0;
	gid_t ogid = 0;
	uuid_t incident;
	uuid_string_t incident_s;
	int fd;
	kern_return_t kr;

#if defined(__arm64__)
	ct.arm64 = 1;
#endif

	kr = map_corpse_info(task, &kaddr, &ksize);
	if (kr == KERN_SUCCESS) {
		parse_kcdata((const uint8_t *)(uintptr_t)kaddr, ksize, &ci);
		mach_vm_deallocate(mach_task_self(), kaddr, ksize);
	} else {
		fprintf(stderr, "crashreporterd: no corpse info: %s (0x%x)\n", mach_error_string(kr), kr);
	}

	if (ci.pid < 0)
		pid_for_task(task, &ci.pid);
	if (!ci.name[0])
		strlcpy(ci.name, ci.path[0] ? basename_of(ci.path) : "unknown", sizeof(ci.name));

	cr_images_load(&ct);
	task_threads(task, &threads, &nthreads);

	// EXC_CRASH packs the signal and the original exception into code 0
	sig = 0, origexc = ci.etype;
	if (ci.etype == EXC_CRASH) {
		sig = (int)((ci.codes[0] >> 24) & 0xff);
		origexc = (int)((ci.codes[0] >> 20) & 0xf);
	}

	gettimeofday(&tv, NULL);
	iso_time(now, sizeof(now), tv.tv_sec, tv.tv_usec);
	iso_time(launch, sizeof(launch), ci.start_sec, 0);
	sysctl_str("kern.osproductversion", osver, sizeof(osver));
	sysctl_str("kern.osversion", osbuild, sizeof(osbuild));
	sysctl_str("hw.model", model, sizeof(model));
	uuid_generate(incident);
	uuid_unparse_upper(incident, incident_s);

	f = open_memstream(&body, &bodylen);
	if (!f)
		goto out;

	fputs("{\"app_name\":", f);
	jstr(f, ci.name);
	fprintf(f, ",\"timestamp\":\"%s\",\"bug_type\":\"309\",\"os_version\":\"PureDarwin %s (%s)\",\"name\":", now, osver, osbuild);
	jstr(f, ci.name);
	fprintf(f, ",\"incident_id\":\"%s\"}\n", incident_s);

	fprintf(f, "{\n\"incident\":\"%s\",\n\"crashReporterKey\":\"puredarwin\",\n\"modelCode\":", incident_s);
	jstr(f, model);
	fprintf(f, ",\n\"osVersion\":{\"train\":\"PureDarwin %s\",\"build\":\"%s\"},\n\"captureTime\":\"%s\",\n\"procLaunch\":\"%s\",\n",
	    osver, osbuild, now, launch);
	fputs("\"procName\":", f);
	jstr(f, ci.name);
	fputs(",\n\"procPath\":", f);
	jstr(f, ci.path);
	fprintf(f, ",\n\"pid\":%d,\n\"parentPid\":%d,\n\"userID\":%d,\n\"cpuType\":\"%s\",\n",
	    ci.pid, ci.ppid, ci.uid, ct.arm64 ? "ARM-64" : "X86-64");
	fprintf(f, "\"exception\":{\"type\":\"%s\",\"codes\":\"0x%016llx, 0x%016llx\",\"rawCodes\":[%lld,%lld]",
	    origexc > 0 && origexc < 14 ? exc_names[origexc] : "EXC_CRASH",
	    (unsigned long long)(ci.etype == EXC_CRASH ? ci.codes[0] & 0xfffff : ci.codes[0]), (unsigned long long)ci.codes[1],
	    (long long)ci.codes[0], (long long)ci.codes[1]);
	if (ci.etype != origexc)
		fprintf(f, ",\"wrapped\":\"%s\"", ci.etype > 0 && ci.etype < 14 ? exc_names[ci.etype] : "?");

	if (sig > 0 && sig < 16)
		fprintf(f, ",\"signal\":\"%s\"", sig_names[sig]);

	fprintf(f, ",\"notifyType\":%d},\n", notify_type);

	fputs("\"threads\":[", f);
	for (mach_msg_type_number_t i = 0; i < nthreads; i++) {
		thread_identifier_info_data_t id = { 0 };
		thread_extended_info_data_t ext = { 0 };
		mach_msg_type_number_t cnt = THREAD_IDENTIFIER_INFO_COUNT;
		struct cr_regs r;
		int n = 0, trig;

		thread_info(threads[i], THREAD_IDENTIFIER_INFO, (thread_info_t)&id, &cnt);
		cnt = THREAD_EXTENDED_INFO_COUNT;
		thread_info(threads[i], THREAD_EXTENDED_INFO, (thread_info_t)&ext, &cnt);
		trig = ci.crashed_tid ? id.thread_id == ci.crashed_tid : i == 0;

		fprintf(f, "%s\n{\"id\":%llu", i ? "," : "", (unsigned long long)id.thread_id);
		if (ext.pth_name[0]) {
			fputs(",\"name\":", f);
			jstr(f, ext.pth_name);
		}

		if (trig) {
			faulting = (int)i;
			fputs(",\"triggered\":true,\"threadState\":", f);
		}

		if (thread_regs(&ct, threads[i], &r, trig ? f : NULL) == 0)
			n = cr_unwind(&ct, &r, trig ? crashed : frames, CR_MAX_FRAMES);
		else if (trig)
			fputs("{}", f);

		if (trig)
			ncrashed = n;

		fputs(",\"frames\":", f);
		write_frames(f, &ct, trig ? crashed : frames, n);
		fputs("}", f);
	}

	fprintf(f, "\n],\n\"faultingThread\":%d,\n\"usedImages\":[", faulting);
	for (size_t i = 0; i < ct.nimages; i++) {
		struct cr_image *im = &ct.images[i];

		fprintf(f, "%s\n{\"base\":%llu,\"size\":%llu", i ? "," : "",
		    (unsigned long long)im->base, (unsigned long long)(im->end - im->base));
		if (im->has_uuid) {
			uuid_string_t u;

			uuid_unparse_upper(im->uuid, u);
			fprintf(f, ",\"uuid\":\"%s\"", u);
		}

		fputs(",\"path\":", f);
		jstr(f, im->path);
		fputs(",\"name\":", f);
		jstr(f, basename_of(im->path));
		fputs("}", f);
	}

	fputs("\n],\n\"executableRegions\":[", f);
	write_exec_regions(f, &ct, ci.pid);
	fputs("\n],\n\"asi\":", f);
	write_asi(f, &ct);
	fputs("\n}\n", f);
	fclose(f);

	// user processes report into the user's own Library
	strlcpy(dir, REPORT_DIR, sizeof(dir));
	if (ci.uid > 0) {
		struct passwd *pw = getpwuid(ci.uid);

		if (pw && pw->pw_dir && strcmp(pw->pw_dir, "/") && access(pw->pw_dir, F_OK) == 0) {
			snprintf(dir, sizeof(dir), "%s/Library/Logs/DiagnosticReports", pw->pw_dir);
			ouid = pw->pw_uid, ogid = pw->pw_gid;
		}
	}

	mkdirs_for(dir, ouid, ogid);
	{
		struct tm tm;
		char stamp[32];

		localtime_r(&tv.tv_sec, &tm);
		strftime(stamp, sizeof(stamp), "%Y-%m-%d-%H%M%S", &tm);
		snprintf(file, sizeof(file), "%s/%s-%s.ips", dir, ci.name, stamp);
	}

	fd = open(file, O_WRONLY | O_CREAT | O_EXCL, 0644);
	for (int k = 1; fd < 0 && errno == EEXIST && k < 100; k++) {
		char alt[1300];

		snprintf(alt, sizeof(alt), "%.*s-%d.ips", (int)(strlen(file) - 4), file, k);
		fd = open(alt, O_WRONLY | O_CREAT | O_EXCL, 0644);
		if (fd >= 0)
			strlcpy(file, alt, sizeof(file));
	}

	if (fd >= 0) {
		write(fd, body, bodylen);
		if (ouid)
			fchown(fd, ouid, ogid);

		close(fd);
	}

	// the one-line summary
	{
		char top[512] = "";

		for (int i = 0, used = 0; i < ncrashed && i < 3; i++) {
			const char *s = crashed[i].symbol ? crashed[i].symbol : "???";

			used += snprintf(top + used, sizeof(top) - used, "%s%s", i ? " < " : "", s);
			if (used >= (int)sizeof(top))
				break;
		}

		syslog(LOG_ERR, "crash: %s[%d] %s%s%s at %s, report %s", ci.name, ci.pid,
		    origexc > 0 && origexc < 14 ? exc_names[origexc] : "EXC_CRASH",
		    sig > 0 && sig < 16 ? " " : "", sig > 0 && sig < 16 ? sig_names[sig] : "", top,
		    fd >= 0 ? file : "not written");
		fprintf(stderr, "crash: %s[%d] %s%s%s at %s, report %s\n", ci.name, ci.pid,
		    origexc > 0 && origexc < 14 ? exc_names[origexc] : "EXC_CRASH",
		    sig > 0 && sig < 16 ? " " : "", sig > 0 && sig < 16 ? sig_names[sig] : "", top,
		    fd >= 0 ? file : "not written");
	}

out:
	free(body);
	for (mach_msg_type_number_t i = 0; i < nthreads; i++)
		mach_port_deallocate(mach_task_self(), threads[i]);

	if (threads)
		mach_vm_deallocate(mach_task_self(), (mach_vm_address_t)(uintptr_t)threads, nthreads * sizeof(thread_t));

	cr_images_free(&ct);
}

static kern_return_t
claim_corpses(mach_port_t port)
{
	mach_port_t host = mach_host_self(), priv = MACH_PORT_NULL;
	kern_return_t kr;

	kr = host_set_exception_ports(host, EXC_MASK_CORPSE_NOTIFY, port,
	    EXCEPTION_DEFAULT | MACH_EXCEPTION_CODES, THREAD_STATE_NONE);
	if (kr == KERN_SUCCESS)
		return kr;

	// a host port without privilege, ask for the privileged one
	if (host_get_host_priv_port(host, &priv) == KERN_SUCCESS) {
		kr = host_set_exception_ports(priv, EXC_MASK_CORPSE_NOTIFY, port,
		    EXCEPTION_DEFAULT | MACH_EXCEPTION_CODES, THREAD_STATE_NONE);
	}

	return kr;
}

int
main(int argc, char **argv)
{
	mach_port_t port;
	kern_return_t kr;
	union {
		struct exc_request req;
		uint8_t raw[4096];
	} msg;

	(void)argc;
	(void)argv;

	openlog("crashreporterd", LOG_PID, LOG_DAEMON);
	setvbuf(stderr, NULL, _IOLBF, 0);

	if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &port) != KERN_SUCCESS ||
	    mach_port_insert_right(mach_task_self(), port, port, MACH_MSG_TYPE_MAKE_SEND) != KERN_SUCCESS)
		return 1;

	kr = claim_corpses(port);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, "crashreporterd: host_set_exception_ports: %s (%d)\n", mach_error_string(kr), kr);
		return 1;
	}

	fprintf(stderr, "crashreporterd: waiting for corpses\n");

	for (;;) {
		struct exc_reply rep;
		struct exc_request *rq = &msg.req;
		mach_port_t task = MACH_PORT_NULL, thread = MACH_PORT_NULL;
		int type = 0;

		kr = mach_msg(&rq->head, MACH_RCV_MSG | MACH_RCV_LARGE, 0, sizeof(msg), port,
		    MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
		if (kr == MACH_RCV_TOO_LARGE) {
			// drop it, the sender gets nothing back
			mach_msg(&rq->head, MACH_RCV_MSG, 0, 0, port, 0, MACH_PORT_NULL);
			continue;
		}
		if (kr != KERN_SUCCESS)
			continue;

		if (rq->head.msgh_id == MSGID_RAISE && (rq->head.msgh_bits & MACH_MSGH_BITS_COMPLEX) &&
		    rq->body.msgh_descriptor_count == 2) {
			task = rq->task.name, thread = rq->thread.name, type = rq->exception;
		}

		// the kernel thread waits on this, answer before the work
		memset(&rep, 0, sizeof(rep));
		rep.head.msgh_bits = MACH_MSGH_BITS(MACH_MSGH_BITS_REMOTE(rq->head.msgh_bits), 0);
		rep.head.msgh_remote_port = rq->head.msgh_remote_port;
		rep.head.msgh_size = sizeof(rep);
		rep.head.msgh_id = rq->head.msgh_id + 100;
		rep.ndr = NDR_record;
		rep.ret = task ? KERN_SUCCESS : MIG_BAD_ID;
		if (MACH_PORT_VALID(rep.head.msgh_remote_port))
			mach_msg(&rep.head, MACH_SEND_MSG | MACH_SEND_TIMEOUT, sizeof(rep), 0, MACH_PORT_NULL, 1000, MACH_PORT_NULL);

		if (task && type == EXC_CORPSE_NOTIFY)
			report(task, type);

		if (MACH_PORT_VALID(thread))
			mach_port_deallocate(mach_task_self(), thread);
		if (MACH_PORT_VALID(task))
			mach_port_deallocate(mach_task_self(), task);
	}
}
