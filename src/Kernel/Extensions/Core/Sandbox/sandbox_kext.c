/*
 * sandbox_kext.c - MACF policy enforcing the profiles libsandbox compiles.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <mach/mach_types.h>
#include <mach/kmod.h>
#include <sys/types.h>
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <sys/proc.h>
#include <sys/proc_private.h>
#include <sys/kauth.h>
#include <sys/vnode.h>
#include <sys/fcntl.h>
#include <sys/ioctl.h>
#include <sys/fsctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <sys/socketvar.h>
#include <sys/kpi_socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <sys/sys_domain.h>
#include <sys/kern_control.h>
#include <bsm/audit.h>
#include <kern/locks.h>
#include <libkern/OSAtomic.h>
#include <IOKit/IOLib.h>
#include <security/mac_policy.h>
#include <sys/sysctl.h>
#include <libkern/libkern.h>
#include <pexpert/pexpert.h>

#include "sandbox_profile.h"

extern struct label *mac_cred_label(kauth_cred_t cred);
extern int kauth_proc_label_update(struct proc *p, struct label *label);
extern int vfs_getattr(mount_t mp, struct vfs_attr *vfa, vfs_context_t ctx);

kern_return_t sandbox_kext_start(kmod_info_t *ki, void *data);
kern_return_t sandbox_kext_stop(kmod_info_t *ki, void *data);

struct sb_kprofile {
	SInt32 refs;
	uint32_t version;
	uint32_t default_action;
	uint32_t rule_count;
	uint32_t strings_size;
	vm_size_t alloc_size;
	const struct sb_rule *rules;
	const char *strings;
	uint8_t blob[];
};

enum sb_context { SB_CTX_PATH, SB_CTX_UNIX, SB_CTX_INET };

/* what one check is about */
struct sb_subject {
	enum sb_context ctx;
	const char *path;
	size_t length;
	bool loopback;
	int protocol;
	uint32_t port;      /* host order, 0 when there is none */
	int vtype;          /* enum vtype, -1 when there is no vnode yet */
	uint64_t command;   /* fcntl or ioctl command */
};

static int sb_slot = -1;
static lck_grp_t *sb_lock_group;
static lck_mtx_t *sb_apply_lock;
static struct sb_kprofile *sb_pending;
static SInt32 sb_denials_logged;
static mac_policy_handle_t sb_handle;

/* kauth_proc_label_update() passes this to our cred_label_update hook. */
static char sb_marker_storage;
#define SB_MARKER ((struct label *)&sb_marker_storage)

#define SB_REGEX_BUDGET 4096

// stands in for an Apple compiled profile: the process counts as sandboxed for sandbox_check(),
// nothing is enforced; the reference it starts with is never dropped, so it is never freed
static struct sb_kprofile sb_apple_profile = { .refs = 1, .default_action = SB_ACTION_ALLOW };
static SInt32 sb_check_logged;
// security.mac.sandbox.log_lookups or the sb_log_lookups boot-arg: name each Mach and XPC lookup a profile denies
static int sb_log_lookups;

static void
sb_profile_retain(struct sb_kprofile *kp)
{
	OSIncrementAtomic(&kp->refs);
}

static void
sb_profile_release(struct sb_kprofile *kp)
{
	if (OSDecrementAtomic(&kp->refs) == 0) {
		IOFree(kp, kp->alloc_size);
	}
}

static struct sb_kprofile *
sb_cred_profile(kauth_cred_t cred)
{
	struct label *label;

	if (cred == NULL || sb_slot < 0) {
		return NULL;
	}
	label = mac_cred_label(cred);
	return label ? (struct sb_kprofile *)mac_label_get(label, sb_slot) : NULL;
}

// only PD's own profiles have rules to apply
static bool
sb_cred_enforced(kauth_cred_t cred)
{
	struct sb_kprofile *kp = sb_cred_profile(cred);

	return kp != NULL && kp != &sb_apple_profile;
}

static bool
sb_filter_is_address(uint32_t filter)
{
	return filter == SB_FILTER_IP || filter == SB_FILTER_IP_LOCALHOST ||
	       (filter >= SB_FILTER_TCP && filter <= SB_FILTER_UDP_LOCALHOST);
}

/*
 * Version 6 additions: rule flags, the explicit-only ops and their filters. Every rule in an AND chain
 * covers the same ops with the same action as the rule ending it, and only file, exec and network ops
 * can be chained: the signal and Mach lookup checks read single rules.
 */
static int
sb_rule_check_strict(const struct sb_kprofile *kp, uint32_t i, uint32_t *chain)
{
	const struct sb_rule *r = &kp->rules[i];
	const uint32_t chainable = SB_OP_FILE_ALL | SB_OP_PROCESS_EXEC | SB_OP_NETWORK_ALL | SB_OP_EXPLICIT_ONLY |
	    SB_OP_SYSTEM_SOCKET;

	if (kp->version < SB_PROFILE_VERSION_STRICT) {
		return (r->flags != 0 ||
		    (r->ops & (SB_OP_EXPLICIT_ONLY | SB_OP_MACH_REGISTER | SB_OP_SYSTEM_SOCKET)) != 0) ? EINVAL : 0;
	}
	if ((r->ops & ~(SB_OP_ALL | SB_OP_IOKIT_OPEN | SB_OP_EXPLICIT_ONLY | SB_OP_MACH_REGISTER |
	    SB_OP_SYSTEM_SOCKET)) != 0) {
		return EINVAL;
	}
	// system-socket rules stand alone and take only the domain filter, the socket hook has no path
	if ((r->ops & SB_OP_SYSTEM_SOCKET) != 0 && r->ops != SB_OP_SYSTEM_SOCKET && r->filter != SB_FILTER_ANY) {
		return EINVAL;
	}
	if (r->ops == SB_OP_SYSTEM_SOCKET && r->filter != SB_FILTER_ANY && r->filter != SB_FILTER_SOCKET_DOMAIN) {
		return EINVAL;
	}
	if (r->filter == SB_FILTER_SOCKET_DOMAIN && r->ops != SB_OP_SYSTEM_SOCKET) {
		return EINVAL;
	}
	if ((r->flags & ~(SB_RULE_AND | SB_RULE_NOT)) != 0) {
		return EINVAL;
	}
	if ((r->ops & SB_OP_EXPLICIT_ONLY) != 0 && (r->ops & ~SB_OP_EXPLICIT_ONLY) != 0) {
		return EINVAL; /* ioctl and fcntl rules stand alone, their default differs */
	}
	if (r->filter == SB_FILTER_FCNTL_COMMAND && r->ops != SB_OP_SYSTEM_FCNTL) {
		return EINVAL;
	}
	if (r->filter == SB_FILTER_IOCTL_COMMAND && r->ops != SB_OP_FILE_IOCTL) {
		return EINVAL;
	}
	if (r->ops == SB_OP_SYSTEM_FCNTL && r->filter != SB_FILTER_ANY && r->filter != SB_FILTER_FCNTL_COMMAND) {
		return EINVAL; /* the fcntl hook has no path to match */
	}
	if (r->filter == SB_FILTER_VNODE_TYPE && (r->ops & ~(SB_OP_FILE_ALL | SB_OP_PROCESS_EXEC | SB_OP_FILE_IOCTL)) != 0) {
		return EINVAL;
	}
	if ((r->flags & SB_RULE_AND) != 0 || *chain != 0) {
		const struct sb_rule *tail;
		uint32_t j = i;

		if ((r->ops & ~chainable) != 0) {
			return EINVAL;
		}
		while (j < kp->rule_count && (kp->rules[j].flags & SB_RULE_AND) != 0) {
			j++;
		}
		if (j >= kp->rule_count) {
			return EINVAL;
		}
		tail = &kp->rules[j];
		if (tail->ops != r->ops || tail->action != r->action) {
			return EINVAL;
		}
	}
	if ((r->flags & SB_RULE_AND) != 0) {
		if (++*chain >= SB_MAX_CHAIN) {
			return EINVAL;
		}
	} else {
		*chain = 0;
	}
	return 0;
}

static int
sb_profile_load(user_addr_t addr, uint64_t size, struct sb_kprofile **out)
{
	const struct sb_profile_header *header;
	struct sb_kprofile *kp;
	uint64_t rules_size;
	vm_size_t alloc;
	int error;

	if (size < sizeof(*header) || size > SB_PROFILE_MAX_SIZE) {
		return EINVAL;
	}
	alloc = sizeof(*kp) + (vm_size_t)size;
	kp = IOMallocZero(alloc);
	if (kp == NULL) {
		return ENOMEM;
	}
	kp->alloc_size = alloc;
	kp->refs = 1;

	error = copyin(addr, kp->blob, (size_t)size);
	if (error != 0) {
		goto fail;
	}

	error = EINVAL;
	header = (const struct sb_profile_header *)kp->blob;
	if (header->magic != SB_PROFILE_MAGIC ||
	    (header->version != SB_PROFILE_VERSION && header->version != SB_PROFILE_VERSION_SIGNAL &&
	    header->version != SB_PROFILE_VERSION_MACH && header->version != SB_PROFILE_VERSION_TRANSPORT &&
	    header->version != SB_PROFILE_VERSION_STRICT) ||
	    header->default_action > SB_ACTION_DENY) {
		goto fail;
	}
	rules_size = (uint64_t)header->rule_count * sizeof(struct sb_rule);
	if (sizeof(*header) + rules_size + header->strings_size != size) {
		goto fail;
	}
	kp->version = header->version;
	kp->default_action = header->default_action;
	kp->rule_count = header->rule_count;
	kp->strings_size = header->strings_size;
	kp->rules = (const struct sb_rule *)(kp->blob + sizeof(*header));
	kp->strings = (const char *)(kp->blob + sizeof(*header) + rules_size);

	uint32_t chain = 0;

	for (uint32_t i = 0; i < kp->rule_count; i++) {
		const struct sb_rule *r = &kp->rules[i];

		bool xpc = r->filter == SB_FILTER_XPC_SERVICE_NAME || r->filter == SB_FILTER_XPC_SERVICE_REGEX;

		if (sb_rule_check_strict(kp, i, &chain) != 0) {
			goto fail;
		}
		if (r->filter == SB_FILTER_VNODE_TYPE || r->filter == SB_FILTER_FCNTL_COMMAND ||
		    r->filter == SB_FILTER_IOCTL_COMMAND || r->filter == SB_FILTER_SOCKET_DOMAIN) {
			continue;
		}

		if (r->filter == SB_FILTER_PORT) {
			if (r->action > SB_ACTION_DENY || kp->version < SB_PROFILE_VERSION_TRANSPORT || r->ops == 0 ||
			    (r->ops & ~SB_OP_NETWORK_ALL) != 0 || r->str_offset == 0 || r->str_offset > UINT16_MAX ||
			    !sb_filter_is_address(r->str_length)) {
				goto fail;
			}
			continue;
		}

		if (r->action > SB_ACTION_DENY || (r->filter > SB_FILTER_MAX && !xpc &&
		    (kp->version < SB_PROFILE_VERSION_STRICT || r->filter > SB_FILTER_MAX_STRICT ||
		    r->filter == SB_FILTER_IOKIT_CONNECTION)) ||
		    ((r->ops & SB_OP_SIGNAL) != 0 && kp->version < SB_PROFILE_VERSION_SIGNAL) ||
		    ((r->ops & SB_OP_MACH_LOOKUP) != 0 && kp->version < SB_PROFILE_VERSION_MACH)) {
			goto fail;
		}
		if (r->filter == SB_FILTER_SIGNAL_SELF || r->filter == SB_FILTER_SIGNAL_SAME_SANDBOX) {
			if (kp->version < SB_PROFILE_VERSION_SIGNAL || r->ops != SB_OP_SIGNAL) {
				goto fail;
			}
			continue;
		}
		if ((r->filter == SB_FILTER_MACH_GLOBAL_NAME || r->filter == SB_FILTER_MACH_LOCAL_NAME) &&
		    (kp->version < SB_PROFILE_VERSION_MACH || r->ops == 0 ||
		    (r->ops & ~(SB_OP_MACH_LOOKUP | SB_OP_MACH_REGISTER)) != 0)) {
			goto fail;
		}
		// XPC service names are matched only for lookups libxpc makes, see sb_mach_lookup_denied
		if (xpc && (kp->version < SB_PROFILE_VERSION_MACH || r->ops != SB_OP_MACH_LOOKUP)) {
			goto fail;
		}
		if (r->filter >= SB_FILTER_TCP && r->filter <= SB_FILTER_UDP_LOCALHOST) {
			if (kp->version < SB_PROFILE_VERSION_TRANSPORT || r->ops == 0 ||
			    (r->ops & ~SB_OP_NETWORK_ALL) != 0) {
				goto fail;
			}
			continue;
		}
		if (r->filter == SB_FILTER_ANY || r->filter == SB_FILTER_IP ||
		    r->filter == SB_FILTER_IP_LOCALHOST) {
			continue;
		}
		if ((uint64_t)r->str_offset + r->str_length >= kp->strings_size ||
		    kp->strings[r->str_offset + r->str_length] != '\0') {
			goto fail;
		}
	}
	if (chain != 0) {
		goto fail; /* the last rule cannot continue a chain */
	}
	*out = kp;
	return 0;

fail:
	IOFree(kp, alloc);
	return error;
}

/* A small regex subset: ^ $ . [] [^] * + ? and \ escapes, no groups or alternation. */
static const char *
sb_re_class_end(const char *re)
{
	const char *p = re + 1;

	if (*p == '^') {
		p++;
	}
	if (*p == ']') {
		p++;
	}
	while (*p != '\0' && *p != ']') {
		if (*p == '\\' && p[1] != '\0') {
			p++;
		}
		p++;
	}
	return *p == ']' ? p : NULL;
}

static bool
sb_re_class_match(const char *re, const char *end, unsigned char ch)
{
	const char *p = re + 1;
	bool negate = false, matched = false;

	if (*p == '^') {
		negate = true;
		p++;
	}
	while (p < end) {
		unsigned char lo = (unsigned char)*p;

		if (lo == '\\' && p + 1 < end) {
			lo = (unsigned char)*++p;
		}
		if (p + 2 < end && p[1] == '-') {
			unsigned char hi = (unsigned char)p[2];

			if (ch >= lo && ch <= hi) {
				matched = true;
			}
			p += 3;
		} else {
			if (ch == lo) {
				matched = true;
			}
			p++;
		}
	}
	return negate ? !matched : matched;
}

static size_t
sb_re_atom_length(const char *re)
{
	if (*re == '[') {
		const char *end = sb_re_class_end(re);

		return end ? (size_t)(end - re + 1) : 0;
	}
	if (*re == '\\') {
		return re[1] != '\0' ? 2 : 0;
	}
	return 1;
}

static bool
sb_re_atom_match1(const char *re, size_t length, char ch)
{
	if (*re == '[') {
		return sb_re_class_match(re, re + length - 1, (unsigned char)ch);
	}
	if (*re == '\\') {
		return re[1] == ch;
	}
	return *re == '.' || *re == ch;
}

static char
sb_lower(char ch)
{
	return ch >= 'A' && ch <= 'Z' ? (char)(ch - 'A' + 'a') : ch;
}

static char
sb_upper(char ch)
{
	return ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch;
}

/* fold: either ASCII case of ch matches, see sb_chain_matches */
static bool
sb_re_atom_match(const char *re, size_t length, char ch, bool fold)
{
	if (ch == '\0') {
		return false;
	}
	if (sb_re_atom_match1(re, length, ch)) {
		return true;
	}
	return fold && (sb_re_atom_match1(re, length, sb_lower(ch)) || sb_re_atom_match1(re, length, sb_upper(ch)));
}

static bool
sb_re_match_here(const char *re, const char *text, unsigned *budget, bool fold)
{
	size_t length;
	char quantifier;

	if (*budget == 0) {
		return false;
	}
	(*budget)--;

	if (*re == '\0') {
		return true;
	}
	if (re[0] == '$' && re[1] == '\0') {
		return *text == '\0';
	}
	length = sb_re_atom_length(re);
	if (length == 0) {
		return false;
	}
	quantifier = re[length];
	if (quantifier == '*' || quantifier == '+' || quantifier == '?') {
		const char *rest = re + length + 1;
		size_t count = 0, minimum = (quantifier == '+') ? 1 : 0;

		while (text[count] != '\0' && sb_re_atom_match(re, length, text[count], fold) &&
		    (quantifier != '?' || count < 1)) {
			count++;
		}
		for (;;) {
			if (count >= minimum && sb_re_match_here(rest, text + count, budget, fold)) {
				return true;
			}
			if (count == 0 || *budget == 0) {
				return false;
			}
			count--;
		}
	}
	return sb_re_atom_match(re, length, *text, fold) && sb_re_match_here(re + length, text + 1, budget, fold);
}

/* 1 matches, 0 does not, -1 the step budget ran out before an answer */
static int
sb_regex_match3(const char *re, const char *text, bool fold)
{
	unsigned budget = SB_REGEX_BUDGET;

	if (*re == '^') {
		if (sb_re_match_here(re + 1, text, &budget, fold)) {
			return 1;
		}
		return budget == 0 ? -1 : 0;
	}
	for (const char *t = text;; t++) {
		if (sb_re_match_here(re, t, &budget, fold)) {
			return 1;
		}
		if (budget == 0) {
			return -1;
		}
		if (*t == '\0') {
			return 0;
		}
	}
}

static bool
sb_regex_match(const char *re, const char *text)
{
	return sb_regex_match3(re, text, false) == 1;
}

static bool
sb_path_eq(const char *a, const char *b, size_t n, bool fold)
{
	if (!fold) {
		return memcmp(a, b, n) == 0;
	}
	for (size_t i = 0; i < n; i++) {
		if (sb_lower(a[i]) != sb_lower(b[i])) {
			return false;
		}
	}
	return true;
}

static bool
sb_rule_matches(const struct sb_kprofile *kp, const struct sb_rule *r, enum sb_context ctx,
    const char *path, size_t length, bool loopback, int protocol, bool fold)
{
	const char *s = kp->strings + r->str_offset;
	size_t n = r->str_length;

	switch (r->filter) {
	case SB_FILTER_ANY:
		return true;
	case SB_FILTER_LITERAL:
		return ctx != SB_CTX_INET && length == n && sb_path_eq(path, s, n, fold);
	case SB_FILTER_UNIX_LITERAL:
		return ctx == SB_CTX_UNIX && length == n && sb_path_eq(path, s, n, fold);
	case SB_FILTER_SUBPATH:
		if (ctx == SB_CTX_INET) {
			return false;
		}
		if (n == 1 && s[0] == '/') {
			return path[0] == '/';
		}
		return length >= n && sb_path_eq(path, s, n, fold) && (length == n || path[n] == '/');
	case SB_FILTER_REGEX:
		return ctx != SB_CTX_INET && sb_regex_match3(s, path, fold) == 1;
	case SB_FILTER_IP:
		return ctx == SB_CTX_INET;
	case SB_FILTER_IP_LOCALHOST:
		return ctx == SB_CTX_INET && loopback;
	case SB_FILTER_TCP:
		return ctx == SB_CTX_INET && protocol == IPPROTO_TCP;
	case SB_FILTER_TCP_LOCALHOST:
		return ctx == SB_CTX_INET && protocol == IPPROTO_TCP && loopback;
	case SB_FILTER_UDP:
		return ctx == SB_CTX_INET && protocol == IPPROTO_UDP;
	case SB_FILTER_UDP_LOCALHOST:
		return ctx == SB_CTX_INET && protocol == IPPROTO_UDP && loopback;
	default:
		return false;
	}
}

/*
 * A rule's filter against a subject: 1 matches, 0 does not, -1 cannot tell (a vnode-type filter
 * for a name that has no vnode yet). The caller resolves -1 toward the safe side.
 */
static int
sb_filter_value(const struct sb_kprofile *kp, const struct sb_rule *r, const struct sb_subject *sj, bool fold)
{
	switch (r->filter) {
	case SB_FILTER_VNODE_TYPE:
		if (sj->ctx != SB_CTX_PATH || sj->vtype < 0) {
			return -1;
		}
		return (uint32_t)sj->vtype == r->str_offset;
	case SB_FILTER_FCNTL_COMMAND:
	case SB_FILTER_IOCTL_COMMAND:
	case SB_FILTER_SOCKET_DOMAIN:
		return sj->command == (uint64_t)r->str_offset;
	case SB_FILTER_PORT: {
		struct sb_rule address = { .filter = (uint8_t)r->str_length };

		return sj->port == r->str_offset &&
		       sb_rule_matches(kp, &address, sj->ctx, sj->path, sj->length, sj->loopback, sj->protocol, fold);
	}
	case SB_FILTER_REGEX:
		// a regex that runs out of steps is undecided, which never allows more
		if (sj->ctx == SB_CTX_INET) {
			return 0;
		}
		return sb_regex_match3(kp->strings + r->str_offset, sj->path, fold);
	default:
		return sb_rule_matches(kp, r, sj->ctx, sj->path, sj->length, sj->loopback, sj->protocol, fold);
	}
}

/*
 * Whether the chain ending at rules[end] and starting at rules[start] matches. An unknown
 * conjunct counts as matching for a deny chain and as not matching for an allow chain,
 * so not knowing never allows more.
 */
static bool
sb_chain_matches(const struct sb_kprofile *kp, uint32_t start, uint32_t end, const struct sb_subject *sj)
{
	bool deny = kp->rules[end].action == SB_ACTION_DENY;

	for (uint32_t j = start; j <= end; j++) {
		const struct sb_rule *r = &kp->rules[j];
		// case-insensitive volumes (HFS+, APFS, FAT) take any spelling of a name, and vn_getpath
		// returns the one used in the lookup: a path filter matches without regard to ASCII case
		// when that makes the chain more restrictive (deny conjuncts, and NOT conjuncts of allows),
		// and exactly otherwise. No volume lookup needed, a different case never allows more.
		bool fold = deny != ((r->flags & SB_RULE_NOT) != 0);
		int v = sb_filter_value(kp, r, sj, fold);

		if (v < 0) {
			v = deny;
		} else if (r->flags & SB_RULE_NOT) {
			v = !v;
		}
		if (!v) {
			return false;
		}
	}
	return true;
}

static const char *
sb_op_name(uint32_t op)
{
	switch (op) {
	case SB_OP_FILE_READ_DATA: return "file-read-data";
	case SB_OP_FILE_READ_METADATA: return "file-read-metadata";
	case SB_OP_FILE_WRITE_DATA: return "file-write-data";
	case SB_OP_FILE_WRITE_CREATE: return "file-write-create";
	case SB_OP_FILE_WRITE_UNLINK: return "file-write-unlink";
	case SB_OP_FILE_WRITE_SETUGID: return "file-write-setugid";
	case SB_OP_FILE_WRITE_ATTR: return "file-write-attr";
	case SB_OP_PROCESS_EXEC: return "process-exec";
	case SB_OP_NETWORK_OUTBOUND: return "network-outbound";
	case SB_OP_NETWORK_INBOUND: return "network-inbound";
	case SB_OP_FILE_IOCTL: return "file-ioctl";
	case SB_OP_SYSTEM_FCNTL: return "system-fcntl";
	default: return "unknown";
	}
}

static int
sb_decide_subject(kauth_cred_t cred, uint32_t op, const struct sb_subject *sj)
{
	const struct sb_kprofile *kp = sb_cred_profile(cred);
	uint32_t action, start = 0;

	if (kp == NULL) {
		return 0;
	}
	action = (op & SB_OP_EXPLICIT_ONLY) != 0 ? SB_ACTION_ALLOW : kp->default_action;
	for (uint32_t i = 0; i < kp->rule_count; i++) {
		const struct sb_rule *r = &kp->rules[i];

		if (r->flags & SB_RULE_AND) {
			continue; /* a conjunct, checked with the rule ending its chain */
		}
		if ((r->ops & op) != 0 && sb_chain_matches(kp, start, i, sj)) {
			action = r->action;
		}
		start = i + 1;
	}
	if (action == SB_ACTION_ALLOW) {
		return 0;
	}
	if (OSIncrementAtomic(&sb_denials_logged) <= 1000) {
		char name[MAXCOMLEN + 1];

		proc_selfname(name, sizeof(name));
		printf("Sandbox: %s(%d) deny %s %s\n", name, proc_selfpid(), sb_op_name(op),
		    sj->ctx == SB_CTX_INET ? "(ip)" : sj->path);
	}
	return EPERM;
}

static int
sb_decide(kauth_cred_t cred, uint32_t op, enum sb_context ctx, const char *path,
    size_t length, bool loopback, int protocol)
{
	struct sb_subject sj = { .ctx = ctx, .path = path, .length = length, .loopback = loopback,
		                 .protocol = protocol, .vtype = -1 };

	return sb_decide_subject(cred, op, &sj);
}

static int
sb_decide_inet(kauth_cred_t cred, uint32_t op, bool loopback, int protocol, in_port_t port)
{
	struct sb_subject sj = { .ctx = SB_CTX_INET, .path = "", .loopback = loopback, .protocol = protocol,
		                 .port = ntohs(port), .vtype = -1 };

	return sb_decide_subject(cred, op, &sj);
}

static int
sb_decide_ops(kauth_cred_t cred, uint32_t ops, const char *path, size_t length, int vtype)
{
	struct sb_subject sj = { .ctx = SB_CTX_PATH, .path = path, .length = length, .vtype = vtype };

	for (uint32_t bit = 1; bit <= SB_OP_SYSTEM_FCNTL; bit <<= 1) {
		if ((ops & bit) != 0) {
			int error = sb_decide_subject(cred, bit, &sj);

			if (error != 0) {
				return error;
			}
		}
	}
	return 0;
}

/*
 * Names a case-insensitive volume takes for an ASCII one. HFS+ compares names ignoring
 * default-ignorable code points (U+200C in ".g‌it" is ".git" to it), and case folding and
 * normalization map a few non-ASCII code points to ASCII (U+017F long s to s, U+212A Kelvin to k,
 * fullwidth forms). Path rules compare bytes, so such a spelling of an excluded name (.git, .codex
 * ...) would slip past a deny rule. On a volume that does not report VOL_CAP_FMT_CASE_SENSITIVE an
 * enforced profile refuses any path with a component made only of ASCII and such code points, at
 * least one of them non-ASCII. Ordinary non-ASCII names (any other letter, CJK, accents) pass.
 */
static bool
sb_cp_ignorable(uint32_t c)
{
	return c == 0x00ad || c == 0x034f || c == 0x061c || (c >= 0x115f && c <= 0x1160) ||
	       (c >= 0x17b4 && c <= 0x17b5) || (c >= 0x180b && c <= 0x180f) || (c >= 0x200b && c <= 0x200f) ||
	       (c >= 0x202a && c <= 0x202e) || (c >= 0x2060 && c <= 0x206f) || c == 0x3164 ||
	       (c >= 0xfe00 && c <= 0xfe0f) || c == 0xfeff || c == 0xffa0 || (c >= 0xfff0 && c <= 0xfff8) ||
	       (c >= 0x1bca0 && c <= 0x1bca3) || (c >= 0x1d173 && c <= 0x1d17a) || (c >= 0xe0000 && c <= 0xe0fff);
}

/* code points case folding, canonical or compatibility decomposition turn into ASCII */
static bool
sb_cp_to_ascii(uint32_t c)
{
	return c == 0x00a0 || c == 0x0130 || c == 0x0131 || c == 0x017f || c == 0x037e || c == 0x1fef ||
	       (c >= 0x2000 && c <= 0x200a) || (c >= 0x2024 && c <= 0x2026) || c == 0x202f || c == 0x205f ||
	       c == 0x212a || c == 0x3000 || (c >= 0xff01 && c <= 0xff5e);
}

/* one UTF-8 sequence at s (n bytes left): its length, *c = 0xffffffff when malformed */
static size_t
sb_utf8_next(const unsigned char *s, size_t n, uint32_t *c)
{
	size_t len = s[0] >= 0xf0 ? 4 : s[0] >= 0xe0 ? 3 : s[0] >= 0xc0 ? 2 : 1;

	*c = 0xffffffff;
	if (len == 1 || len > n) {
		return 1;
	}
	uint32_t v = s[0] & (0x7f >> len);
	for (size_t i = 1; i < len; i++) {
		if ((s[i] & 0xc0) != 0x80) {
			return 1;
		}
		v = (v << 6) | (s[i] & 0x3f);
	}
	*c = v;
	return len;
}

static bool
sb_path_has_ascii_alias(const char *path, size_t length)
{
	const unsigned char *p = (const unsigned char *)path;
	size_t i = 0;

	while (i < length && p[i] < 0x80) {
		i++;
	}
	if (i == length) {
		return false; /* the usual case: plain ASCII */
	}
	for (i = 0; i < length;) {
		bool non_ascii = false, alias = true;

		while (i < length && p[i] != '/') {
			uint32_t c;

			if (p[i] < 0x80) {
				i++;
				continue;
			}
			i += sb_utf8_next(p + i, length - i, &c);
			non_ascii = true;
			if (!sb_cp_ignorable(c) && !sb_cp_to_ascii(c)) {
				alias = false;
			}
		}
		if (non_ascii && alias) {
			return true;
		}
		i++;
	}
	return false;
}

static bool
sb_mount_case_sensitive(mount_t mp)
{
	struct vfs_attr va;

	if (mp == NULL) {
		return false;
	}
	VFSATTR_INIT(&va);
	VFSATTR_WANTED(&va, f_capabilities);
	if (vfs_getattr(mp, &va, vfs_context_current()) != 0 || !VFSATTR_IS_SUPPORTED(&va, f_capabilities)) {
		return false;
	}
	return (va.f_capabilities.valid[VOL_CAPABILITIES_FORMAT] & VOL_CAP_FMT_CASE_SENSITIVE) != 0 &&
	       (va.f_capabilities.capabilities[VOL_CAPABILITIES_FORMAT] & VOL_CAP_FMT_CASE_SENSITIVE) != 0;
}

static int sb_deny_if_enforced(kauth_cred_t cred, const char *what);

/* the caller has checked the profile is enforced */
static int
sb_check_alias(kauth_cred_t cred, struct vnode *vp, const char *path, size_t length)
{
	if (!sb_path_has_ascii_alias(path, length) || (vp != NULL && sb_mount_case_sensitive(vnode_mount(vp)))) {
		return 0;
	}
	return sb_deny_if_enforced(cred, "name with an ASCII alias on a case-insensitive volume");
}

static int
sb_check_vnode(kauth_cred_t cred, struct vnode *vp, uint32_t ops)
{
	char path[MAXPATHLEN];
	int length = sizeof(path);

	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	if (vp == NULL || vn_getpath(vp, path, &length) != 0 || length < 1) {
		path[0] = '\0';
		length = 1;
	}
	if (sb_check_alias(cred, vp, path, (size_t)length - 1) != 0) {
		return EPERM;
	}
	return sb_decide_ops(cred, ops, path, (size_t)length - 1, vp != NULL ? (int)vnode_vtype(vp) : -1);
}

static int
sb_check_name(kauth_cred_t cred, struct vnode *dvp, struct componentname *cnp, uint32_t ops)
{
	char path[MAXPATHLEN];
	int length = sizeof(path);
	size_t used;

	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	if (dvp == NULL || vn_getpath(dvp, path, &length) != 0 || length < 1) {
		path[0] = '\0';
		length = 1;
	}
	used = (size_t)length - 1;
	if (cnp != NULL && cnp->cn_nameptr != NULL) {
		size_t namelen = (size_t)cnp->cn_namelen;

		if (used + 1 + namelen + 1 > sizeof(path)) {
			return ENAMETOOLONG;
		}
		if (used == 0 || path[used - 1] != '/') {
			path[used++] = '/';
		}
		memcpy(path + used, cnp->cn_nameptr, namelen);
		used += namelen;
		path[used] = '\0';
	}
	if (sb_check_alias(cred, dvp, path, used) != 0) {
		return EPERM;
	}
	return sb_decide_ops(cred, ops, path, used, -1);
}

/* the protocol through the socket KPI: SOCK_PROTO is private to xnu and missing from the kext headers */
static int
sb_sock_proto(socket_t so)
{
	int proto = 0;

	if (sock_gettype(so, NULL, NULL, &proto) != 0) {
		return 0;
	}
	return proto;
}

static int
sb_check_sockaddr(kauth_cred_t cred, socket_t so, struct sockaddr *sa, uint32_t op)
{
	if (sa == NULL || !sb_cred_enforced(cred)) {
		return 0;
	}
	switch (sa->sa_family) {
	case AF_UNIX: {
		struct sockaddr_un *sun = (struct sockaddr_un *)sa;
		char path[sizeof(sun->sun_path) + 1];
		size_t offset = offsetof(struct sockaddr_un, sun_path), max = 0, n = 0;

		if (sun->sun_len > offset) {
			max = sun->sun_len - offset;
		}
		if (max > sizeof(sun->sun_path)) {
			max = sizeof(sun->sun_path);
		}
		while (n < max && sun->sun_path[n] != '\0') {
			path[n] = sun->sun_path[n];
			n++;
		}
		path[n] = '\0';
		return sb_decide(cred, op, SB_CTX_UNIX, path, n, false, 0);
	}
	case AF_INET: {
		struct sockaddr_in *sin = (struct sockaddr_in *)sa;
		bool loopback = (ntohl(sin->sin_addr.s_addr) >> 24) == IN_LOOPBACKNET;

		return sb_decide_inet(cred, op, loopback, sb_sock_proto(so), sin->sin_port);
	}
	case AF_INET6: {
		struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)sa;
		bool loopback = IN6_IS_ADDR_LOOPBACK(&sin6->sin6_addr) ||
		    (IN6_IS_ADDR_V4MAPPED(&sin6->sin6_addr) && sin6->sin6_addr.s6_addr[12] == IN_LOOPBACKNET);

		return sb_decide_inet(cred, op, loopback, sb_sock_proto(so), sin6->sin6_port);
	}
	default:
		// vsock, AF_SYSTEM and the rest leave the machine or reach the kernel: they count as
		// remote network, allowed only by a rule allowing any address
		return sb_decide(cred, op, SB_CTX_INET, "(other family)", 0, false, sb_sock_proto(so));
	}
}

/*
 * Families other than unix, inet and inet6 are checked at socket(): some (AF_SYSTEM, AF_ROUTE,
 * AF_NDRV) talk to the kernel without a connect or bind to check. AF_SYSTEM with SYSPROTO_EVENT
 * only reads kernel event notifications and is always allowed. For the rest, the last
 * system-socket rule (version 6) matching the domain decides; with none, the socket counts as
 * network-outbound to a remote address.
 */
static int
sb_socket_check_create(kauth_cred_t cred, int domain, int type, int protocol)
{
	const struct sb_kprofile *kp;
	struct sb_subject sj = { .ctx = SB_CTX_INET, .path = "", .vtype = -1, .command = (uint32_t)domain };
	int action = -1;
	uint32_t start = 0;

	if (!sb_cred_enforced(cred) || domain == AF_UNIX || domain == AF_INET || domain == AF_INET6) {
		return 0;
	}
	if (domain == AF_SYSTEM && protocol == SYSPROTO_EVENT) {
		return 0;
	}
	kp = sb_cred_profile(cred);
	for (uint32_t i = 0; kp->version >= SB_PROFILE_VERSION_STRICT && i < kp->rule_count; i++) {
		const struct sb_rule *r = &kp->rules[i];

		if (r->flags & SB_RULE_AND) {
			continue;
		}
		if ((r->ops & SB_OP_SYSTEM_SOCKET) != 0 && sb_chain_matches(kp, start, i, &sj)) {
			action = r->action;
		}
		start = i + 1;
	}
	if (action == SB_ACTION_ALLOW) {
		return 0;
	}
	if (action == SB_ACTION_DENY) {
		return sb_deny_if_enforced(cred, "system-socket");
	}
	return sb_decide(cred, SB_OP_NETWORK_OUTBOUND, SB_CTX_INET, "(other family)", 0, false, protocol);
}

static void
sb_cred_label_associate(kauth_cred_t parent, kauth_cred_t child)
{
	struct sb_kprofile *kp = sb_cred_profile(parent);

	if (kp != NULL) {
		sb_profile_retain(kp);
		mac_label_set(mac_cred_label(child), sb_slot, (intptr_t)kp);
	}
}

static void
sb_cred_label_update(kauth_cred_t cred, struct label *newlabel)
{
	struct sb_kprofile *old;

	if (newlabel != SB_MARKER || sb_pending == NULL) {
		return;
	}
	old = sb_cred_profile(cred);
	sb_profile_retain(sb_pending);
	mac_label_set(mac_cred_label(cred), sb_slot, (intptr_t)sb_pending);
	if (old != NULL) {
		sb_profile_release(old);
	}
}

static void
sb_cred_label_destroy(struct label *label)
{
	struct sb_kprofile *kp = (struct sb_kprofile *)mac_label_get(label, sb_slot);

	if (kp != NULL) {
		sb_profile_release(kp);
	}
}

// extension issue args { class, 0, path, flags, token buffer, pid, pid version }, every path
// is allowed so the token only has to be well formed: key;flags;0;0;0;class len;class;1;dev;inode;path
static int
sb_extension_issue(user_addr_t arg)
{
	uint64_t w[8] = { 0 };
	char cls[128], path[MAXPATHLEN], tok[64 + 8 + 3 * 9 + 17 + sizeof(cls) + 3 + 9 + 17 + MAXPATHLEN + 1];
	size_t clen = 0, plen = 0;
	int n;

	if (copyin(arg, w, sizeof(w)) != 0 || w[4] == 0) {
		return EINVAL;
	}
	if (copyinstr(w[0], cls, sizeof(cls), &clen) != 0 || copyinstr(w[2], path, sizeof(path), &plen) != 0) {
		return EINVAL;
	}
	n = snprintf(tok, sizeof(tok),
	    "%016llx%016llx%016llx%016llx;00;00000000;00000000;00000000;%016zx;%s;01;%08x;%016llx;%s",
	    (unsigned long long)w[5], (unsigned long long)w[6], 0x5044ULL, (unsigned long long)plen,
	    strlen(cls), cls, 0x1000004u, 0ULL, path);
	if (n <= 0 || (size_t)n >= sizeof(tok)) {
		return ENAMETOOLONG;
	}
	return copyout(tok, w[4], (size_t)n + 1);
}

// libsystem_secinit consumes the container token at launch and traps unless a handle comes back;
// tokens grant nothing here, so any token gets the next handle (Apple's are small and start at 1)
static int
sb_extension_consume(struct proc *p, user_addr_t arg)
{
	static SInt32 sb_next_handle;
	char name[MAXCOMLEN + 1] = "";
	char tail[64] = "";
	uint64_t w[3];
	int64_t handle;
	int error;

	if (copyin(arg, w, sizeof(w)) != 0 || w[0] == 0 || w[2] == 0)
		return EINVAL;

	// the token ends in the path it grants, which is what the log needs
	if (w[1] > 1 && w[1] < 4096) {
		uint64_t n = w[1] - 1 < sizeof(tail) - 1 ? w[1] - 1 : sizeof(tail) - 1;

		(void)copyin(w[0] + w[1] - 1 - n, tail, n);
	}
	handle = OSIncrementAtomic(&sb_next_handle) + 1;
	error = copyout(&handle, w[2], sizeof(handle));
	proc_name(proc_pid(p), name, sizeof(name));
	IOLog("Sandbox: %s[%d] extension consume len %llu token ...%s -> handle %lld at 0x%llx (%d)\n", name,
	    proc_pid(p), (unsigned long long)w[1], tail, (long long)handle, (unsigned long long)w[2], error);
	return error;
}

static bool sb_rule_is_default(const struct sb_kprofile *kp, const struct sb_rule *r);

/*
 * mach-lookup (op SB_OP_MACH_LOOKUP) or mach-register (SB_OP_MACH_REGISTER, version 6) of a
 * service. The (deny default) / (allow default) rule covers both, in rule order.
 */
static bool
sb_mach_lookup_denied(kauth_cred_t cred, uint32_t op, uint32_t type, const char *service, size_t len)
{
	const struct sb_kprofile *kp = sb_cred_profile(cred);
	uint32_t action;

	if (kp == NULL || kp->version < SB_PROFILE_VERSION_MACH) {
		return false;
	}
	if (op == SB_OP_MACH_REGISTER && kp->version < SB_PROFILE_VERSION_STRICT) {
		return false; /* older profiles never had a rule for it, as before */
	}
	action = kp->default_action;
	for (uint32_t i = 0; i < kp->rule_count; i++) {
		const struct sb_rule *r = &kp->rules[i];

		if ((r->ops & op) == 0) {
			if (op == SB_OP_MACH_REGISTER && sb_rule_is_default(kp, r)) {
				action = r->action;
			}
			continue;
		}
		if (r->filter == SB_FILTER_ANY ||
		    (((type == 2 && r->filter == SB_FILTER_MACH_GLOBAL_NAME) ||
		    (type == 3 && r->filter == SB_FILTER_MACH_LOCAL_NAME) ||
		    (type == 12 && r->filter == SB_FILTER_XPC_SERVICE_NAME && op == SB_OP_MACH_LOOKUP)) &&
		    r->str_length == len && memcmp(kp->strings + r->str_offset, service, len) == 0) ||
		    (type == 12 && r->filter == SB_FILTER_XPC_SERVICE_REGEX && op == SB_OP_MACH_LOOKUP &&
		    sb_regex_match(kp->strings + r->str_offset, service))) {
			action = r->action;
		}
	}
	return action == SB_ACTION_DENY;
}

#define SB_CHECK_FILTER_PATH 1 /* SANDBOX_FILTER_PATH */

static const struct {
	const char *name;
	uint32_t ops;
} sb_check_file_ops[] = {
	{ "file-read-data", SB_OP_FILE_READ_DATA },
	{ "file-read-metadata", SB_OP_FILE_READ_METADATA },
	{ "file-read*", SB_OP_FILE_READ_ALL },
	{ "file-write-data", SB_OP_FILE_WRITE_DATA },
	{ "file-write-create", SB_OP_FILE_WRITE_CREATE },
	{ "file-write-unlink", SB_OP_FILE_WRITE_UNLINK },
	{ "file-write*", SB_OP_FILE_WRITE_ALL },
	{ "process-exec", SB_OP_PROCESS_EXEC },
};

/*
 * The profile's (allow default) or (deny default): the compiler writes it as a rule with no filter
 * covering every operation, the header's default only applies when there is none. The last one wins.
 * Version 6 keeps every bit of SB_OP_ALL in it, so only a rule covering all of them counts: an
 * unfiltered (allow file* process-exec network*) is not a default. Older versions mask out the
 * signal and lookup bits they lack, so there the file, exec and network ones are required.
 */
#define SB_DEFAULT_OPS (SB_OP_FILE_ALL | SB_OP_PROCESS_EXEC | SB_OP_NETWORK_ALL)
static bool
sb_rule_is_default(const struct sb_kprofile *kp, const struct sb_rule *r)
{
	uint32_t need = kp->version >= SB_PROFILE_VERSION_STRICT ? SB_OP_ALL : SB_DEFAULT_OPS;

	return r->filter == SB_FILTER_ANY && r->flags == 0 && (r->ops & need) == need;
}

static uint32_t
sb_profile_default(const struct sb_kprofile *kp)
{
	uint32_t action = kp->default_action;

	for (uint32_t i = 0; i < kp->rule_count; i++) {
		if (sb_rule_is_default(kp, &kp->rules[i])) {
			action = kp->rules[i].action;
		}
	}
	return action;
}

/* any rule denying a write or network operation, the default included */
static bool
sb_profile_confines(const struct sb_kprofile *kp)
{
	for (uint32_t i = 0; i < kp->rule_count; i++) {
		if (kp->rules[i].action == SB_ACTION_DENY &&
		    (kp->rules[i].ops & (SB_OP_FILE_WRITE_ALL | SB_OP_NETWORK_ALL)) != 0) {
			return true;
		}
	}
	return kp->default_action == SB_ACTION_DENY;
}

/*
 * A sandbox_check() of an operation other than mach-lookup. File operations with a path are decided
 * by the profile's rules for that path. Anything the profile model has no rules for (job-creation,
 * mach-per-user-lookup, file-mount, signal by pid ...) gets the profile's default action: denied
 * under (deny default), allowed by an allow-default profile and by Apple's compiled profiles, which
 * are not enforced. Unsandboxed processes are always allowed. op is NULL for a by-reference query.
 */
static bool
sb_named_op_denied(kauth_cred_t cred, const char *op, const char *path, size_t path_len)
{
	const struct sb_kprofile *kp = sb_cred_profile(cred);

	if (kp == NULL || kp == &sb_apple_profile) {
		return false;
	}
	if (op != NULL && path != NULL) {
		for (size_t i = 0; i < sizeof(sb_check_file_ops) / sizeof(sb_check_file_ops[0]); i++) {
			if (strcmp(op, sb_check_file_ops[i].name) == 0) {
				return sb_decide_ops(cred, sb_check_file_ops[i].ops, path, path_len, -1) != 0;
			}
		}
	}
	// moving to the user's own launchd keeps the profile: that launchd asks the kext about every
	// lookup, register and job-creation the same way. Without it a sandboxed process sits in pid 1's
	// bootstrap, where a user process cannot register a service at all.
	if (op != NULL && strcmp(op, "mach-per-user-lookup") == 0) {
		return false;
	}
	// a job launchd starts runs outside the sandbox: refused to any profile that keeps writes or
	// the network from the process, whatever its default
	if (op != NULL && strcmp(op, "job-creation") == 0 && sb_profile_confines(kp)) {
		return true;
	}
	return sb_profile_default(kp) == SB_ACTION_DENY;
}

/*
 * The process a check names: the caller for pid 0 or its own pid. With SB_CHECK_PIDVERSION the pid
 * version from the requester's audit token must match too, so a process that reused the pid of
 * an exited requester is not taken for it. NULL when there is no such process.
 */
static proc_t
sb_check_requester(struct proc *p, int pid, uint32_t flags, uint32_t pidversion)
{
	if (pid == 0 || pid == proc_pid(p)) {
		return p;
	}
	if (flags & SB_CHECK_PIDVERSION) {
		audit_token_t token = { .val = { 0 } };

		token.val[5] = (unsigned int)pid;
		token.val[7] = pidversion;
		return proc_find_audit_token(token);
	}
	return proc_find(pid);
}

// sandbox_check(): args { int64 *result, pid, operation or 0, filter type, filter arg, u32 flags
// [, pid version with SB_CHECK_PIDVERSION] }, the answer goes to *result (1 = sandboxed / denied).
// Flag bits ORed into the filter type are taken off it. A requester that is gone (exited, or its pid
// reused under another pid version) is answered 1: an unknown process is never taken as unsandboxed.
static int
sb_apple_check(struct proc *p, user_addr_t arg)
{
	uint64_t w[7] = { 0 };
	uint64_t answer = 0;
	uint32_t flags, type;
	char name[MAXCOMLEN + 1] = "";
	char op[64] = "";
	size_t len = 0;
	kauth_cred_t cred;
	proc_t target;
	int pid;
	bool by_ref;

	if (copyin(arg, w, 6 * sizeof(w[0])) != 0 || w[0] == 0)
		return EINVAL;

	flags = (uint32_t)w[5];
	if ((flags & SB_CHECK_PIDVERSION) && copyin(arg + 6 * sizeof(w[0]), &w[6], sizeof(w[6])) != 0)
		return EINVAL;
	type = (uint32_t)w[3] & SB_CHECK_TYPE_MASK; // no-report and the like ride in the high bits
	by_ref = (flags & SB_CHECK_BY_REFERENCE) != 0;
	pid = (int)w[1];
	if (w[2] != 0 && !by_ref &&
	    copyinstr(w[2], op, sizeof(op), &len) != 0)
		return EINVAL;
	bool mach_lookup = strcmp(op, "mach-lookup") == 0 && (type == 2 || type == 3 || type == 12);
	bool mach_register = strcmp(op, "mach-register") == 0 && (type == 2 || type == 3);
	char service[128]; // BOOTSTRAP_MAX_NAME_LEN, including the terminator.
	size_t service_len = 0;
	if (!by_ref && (mach_lookup || mach_register) &&
	    copyinstr(w[4], service, sizeof(service), &service_len) != 0)
		return EINVAL;
	target = sb_check_requester(p, pid, flags, (uint32_t)w[6]);
	if (target == NULL) {
		answer = 1;
	} else if (!by_ref && (w[2] == 0 || mach_lookup || mach_register)) {
		cred = kauth_cred_proc_ref(target);
		answer = mach_lookup || mach_register ?
		    sb_mach_lookup_denied(cred, mach_lookup ? SB_OP_MACH_LOOKUP : SB_OP_MACH_REGISTER, type, service,
		    service_len - 1) : sb_cred_profile(cred) != NULL;
		if ((mach_lookup || mach_register) && answer != 0 && sb_log_lookups) {
			char tname[MAXCOMLEN + 1] = "";

			proc_name(proc_pid(target), tname, sizeof(tname));
			printf("Sandbox: %s(%d) deny %s %s%s\n", tname, proc_pid(target), op,
			    type == 12 ? "xpc " : (type == 3 ? "local " : ""), service);
		}
		kauth_cred_unref(&cred);
	} else if (w[2] != 0) {
		// every other named operation: launchd's job-creation, per-user lookups and the like,
		// notifyd and diskarbitrationd path checks
		char *path = NULL;
		size_t path_len = 0;

		if (!by_ref && type == SB_CHECK_FILTER_PATH && w[4] != 0) {
			path = IOMalloc(MAXPATHLEN);
			if (path == NULL) {
				answer = 1;
			} else if (copyinstr(w[4], path, MAXPATHLEN, &path_len) != 0) {
				IOFree(path, MAXPATHLEN);
				path = NULL;
				answer = 1;
			}
		}
		if (answer == 0) {
			cred = kauth_cred_proc_ref(target);
			answer = sb_named_op_denied(cred, by_ref ? NULL : op, path, path != NULL ? path_len - 1 : 0);
			kauth_cred_unref(&cred);
		}
		if (path != NULL)
			IOFree(path, MAXPATHLEN);
	}
	if (target != NULL && target != p)
		proc_rele(target);
	if (answer != 0 && OSIncrementAtomic(&sb_check_logged) < 200) {
		proc_name(proc_pid(p), name, sizeof(name));
		IOLog("Sandbox: %s[%d] check pid %d op %s flags 0x%x -> %llu%s\n", name, proc_pid(p), pid,
		    w[2] != 0 ? op : "(sandboxed?)", flags, (unsigned long long)answer,
		    target == NULL ? " (no such process)" : "");
	}
	return copyout(&answer, w[0], sizeof(answer));
}

static int
sb_policy_syscall(struct proc *p, int call, user_addr_t arg)
{
	struct sb_set_profile_args args;
	struct sb_kprofile *kp;
	kauth_cred_t cred;
	bool sandboxed;
	int error;

	if (call == SB_CALL_APPLE_CHECK)
		return sb_apple_check(p, arg);
	if (call == SB_CALL_EXTENSION_ISSUE) {
		return sb_extension_issue(arg);
	}
	if (call == SB_CALL_EXTENSION_CONSUME)
		return sb_extension_consume(p, arg);
	// success with an untouched buffer reads as an empty container path
	if (call == SB_CALL_CONTAINER)
		return ENOENT;
	if (call != SB_CALL_SET_PROFILE) {
		// the other calls have nothing to enforce here. Logged with their argument block:
		// a caller that expects data back gets success and an untouched buffer
		uint64_t w[8] = { 0 };
		char name[MAXCOMLEN + 1] = "";

		proc_name(proc_pid(p), name, sizeof(name));
		if (arg != 0)
			(void)copyin(arg, w, sizeof(w));
		IOLog("Sandbox: %s[%d] call %d arg 0x%llx [%llx %llx %llx %llx %llx %llx %llx %llx]\n", name, proc_pid(p),
		    call, (unsigned long long)arg, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
		return 0;
	}
	error = copyin(arg, &args, sizeof(args));
	if (error != 0) {
		return error;
	}
	cred = kauth_cred_proc_ref(p);
	sandboxed = sb_cred_profile(cred) != NULL;
	kauth_cred_unref(&cred);

	// profiles in another format (Apple's compiled ones) are not enforced, the process is only
	// marked sandboxed so sandbox_check() answers the way libxpc and friends expect
	{
		uint32_t magic = 0;

		if (copyin((user_addr_t)args.profile, &magic, sizeof(magic)) == 0 &&
		    magic != SB_PROFILE_MAGIC) {
			if (sandboxed)
				return 0;
			lck_mtx_lock(sb_apply_lock);
			sb_pending = &sb_apple_profile;
			kauth_proc_label_update(p, SB_MARKER);
			sb_pending = NULL;
			lck_mtx_unlock(sb_apply_lock);
			return 0;
		}
	}

	/* A profile can only ever be narrowed by not being replaced. */
	if (sandboxed) {
		return EPERM;
	}

	error = sb_profile_load((user_addr_t)args.profile, args.size, &kp);
	if (error != 0) {
		return error;
	}
	lck_mtx_lock(sb_apply_lock);
	sb_pending = kp;
	kauth_proc_label_update(p, SB_MARKER);
	sb_pending = NULL;
	lck_mtx_unlock(sb_apply_lock);
	sb_profile_release(kp);
	return 0;
}

static int
sb_vnode_check_open(kauth_cred_t cred, struct vnode *vp, struct label *label, int acc_mode)
{
	uint32_t ops = 0;

	if (acc_mode & FREAD) {
		ops |= SB_OP_FILE_READ_DATA;
	}
	// O_TRUNC needs write permission in xnu too: open1 empties the file after this check, with
	// no truncate hook, whatever the access mode
	if (acc_mode & (FWRITE | O_TRUNC)) {
		ops |= SB_OP_FILE_WRITE_DATA;
	}
	return sb_check_vnode(cred, vp, ops ? ops : SB_OP_FILE_READ_METADATA);
}

static int
sb_vnode_check_access(kauth_cred_t cred, struct vnode *vp, struct label *label, int acc_mode)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_READ_METADATA);
}

static int
sb_vnode_check_create(kauth_cred_t cred, struct vnode *dvp, struct label *dlabel,
    struct componentname *cnp, struct vnode_attr *vap)
{
	return sb_check_name(cred, dvp, cnp, SB_OP_FILE_WRITE_CREATE);
}

static int
sb_vnode_check_link(kauth_cred_t cred, struct vnode *dvp, struct label *dlabel,
    struct vnode *vp, struct label *label, struct componentname *cnp)
{
	/* a second name for a file the sandbox may not write would let the path rules be dodged through it */
	int error = sb_check_vnode(cred, vp, SB_OP_FILE_READ_DATA | SB_OP_FILE_WRITE_DATA);

	if (error == 0) {
		error = sb_check_name(cred, dvp, cnp, SB_OP_FILE_WRITE_CREATE);
	}
	return error;
}

static int
sb_vnode_check_unlink(kauth_cred_t cred, struct vnode *dvp, struct label *dlabel,
    struct vnode *vp, struct label *label, struct componentname *cnp)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_WRITE_UNLINK);
}

static int
sb_vnode_check_rename(kauth_cred_t cred, struct vnode *fdvp, struct label *fdlabel,
    struct vnode *fvp, struct label *flabel, struct componentname *fcnp,
    struct vnode *tdvp, struct label *tdlabel, struct vnode *tvp, struct label *tlabel,
    struct componentname *tcnp)
{
	int error = sb_check_vnode(cred, fvp, SB_OP_FILE_WRITE_UNLINK);

	if (error == 0) {
		error = sb_check_name(cred, tdvp, tcnp, SB_OP_FILE_WRITE_CREATE);
	}
	if (error == 0 && tvp != NULL) {
		error = sb_check_vnode(cred, tvp, SB_OP_FILE_WRITE_UNLINK);
	}
	return error;
}

static int
sb_vnode_check_truncate(kauth_cred_t active_cred, kauth_cred_t file_cred,
    struct vnode *vp, struct label *label)
{
	// ftruncate on a descriptor already open for writing is not checked again by path, as on macOS:
	// Chrome hands its sandboxed GPU process the shader cache that way. truncate(path) passes NOCRED
	if (file_cred != NOCRED)
		return 0;
	return sb_check_vnode(active_cred, vp, SB_OP_FILE_WRITE_DATA);
}

static int
sb_vnode_check_setmode(kauth_cred_t cred, struct vnode *vp, struct label *label, mode_t mode)
{
	uint32_t ops = SB_OP_FILE_WRITE_ATTR;

	if (mode & (S_ISUID | S_ISGID)) {
		ops |= SB_OP_FILE_WRITE_SETUGID;
	}
	return sb_check_vnode(cred, vp, ops);
}

static int
sb_vnode_check_setowner(kauth_cred_t cred, struct vnode *vp, struct label *label,
    uid_t uid, gid_t gid)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_WRITE_ATTR);
}

static int
sb_vnode_check_setflags(kauth_cred_t cred, struct vnode *vp, struct label *label, u_long flags)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_WRITE_ATTR);
}

static int
sb_vnode_check_setutimes(kauth_cred_t cred, struct vnode *vp, struct label *label,
    struct timespec atime, struct timespec mtime)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_WRITE_ATTR);
}

/* The attribute data is not passed here, so a mode set this way is not checked for setugid. */
static int
sb_vnode_check_setattrlist(kauth_cred_t cred, struct vnode *vp, struct label *vlabel,
    struct attrlist *alist)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_WRITE_ATTR);
}

static int
sb_vnode_check_setextattr(kauth_cred_t cred, struct vnode *vp, struct label *label,
    const char *name, struct uio *uio)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_WRITE_ATTR);
}

static int
sb_vnode_check_deleteextattr(kauth_cred_t cred, struct vnode *vp, struct label *vlabel,
    const char *name)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_WRITE_ATTR);
}

static int
sb_vnode_check_setacl(kauth_cred_t cred, struct vnode *vp, struct label *label,
    struct kauth_acl *acl)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_WRITE_ATTR);
}

/*
 * A sandboxed process never gains privilege by exec: root reaches kext loading, sysctl writes,
 * IOKit and launchd's root paths, which have no hook here. A set-user-ID or set-group-ID binary
 * on a mount that honours the bits is refused outright, a failure the caller sees, rather than run
 * without the bits. Unreadable attributes count as set-id.
 */
static bool
sb_vnode_setid(struct vnode *vp)
{
	struct vnode_attr va;
	vfs_context_t ctx = vfs_context_create(NULL);
	int error;

	if ((vfs_flags(vnode_mount(vp)) & MNT_NOSUID) != 0) {
		vfs_context_rele(ctx);
		return false;
	}
	VATTR_INIT(&va);
	VATTR_WANTED(&va, va_mode);
	error = vnode_getattr(vp, &va, ctx);
	vfs_context_rele(ctx);
	if (error != 0 || !VATTR_IS_SUPPORTED(&va, va_mode)) {
		return true;
	}
	return (va.va_mode & (S_ISUID | S_ISGID)) != 0;
}

static int
sb_vnode_check_exec(kauth_cred_t cred, struct vnode *vp, struct vnode *scriptvp,
    struct label *vnodelabel, struct label *scriptlabel, struct label *execlabel,
    struct componentname *cnp, u_int *csflags, void *macpolicyattr, size_t macpolicyattrlen)
{
	int error = sb_check_vnode(cred, vp, SB_OP_PROCESS_EXEC);

	if (error == 0 && scriptvp != NULL) {
		error = sb_check_vnode(cred, scriptvp, SB_OP_PROCESS_EXEC);
	}
	if (error == 0 && sb_cred_enforced(cred) && sb_vnode_setid(vp)) {
		error = sb_deny_if_enforced(cred, "set-id exec");
	}
	return error;
}

static int
sb_vnode_check_stat(struct ucred *active_cred, struct ucred *file_cred,
    struct vnode *vp, struct label *label)
{
	return sb_check_vnode(active_cred, vp, SB_OP_FILE_READ_METADATA);
}

static int
sb_vnode_check_getattrlist(kauth_cred_t cred, struct vnode *vp, struct label *vlabel,
    struct attrlist *alist, uint64_t options)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_READ_METADATA);
}

static int
sb_vnode_check_readlink(kauth_cred_t cred, struct vnode *vp, struct label *label)
{
	return sb_check_vnode(cred, vp, SB_OP_FILE_READ_METADATA);
}

static int
sb_vnode_check_readdir(kauth_cred_t cred, struct vnode *dvp, struct label *dlabel)
{
	return sb_check_vnode(cred, dvp, SB_OP_FILE_READ_DATA);
}

static int
sb_socket_check_connect(kauth_cred_t cred, socket_t so, struct label *socklabel,
    struct sockaddr *addr)
{
	return sb_check_sockaddr(cred, so, addr, SB_OP_NETWORK_OUTBOUND);
}

static int
sb_socket_check_bind(kauth_cred_t cred, socket_t so, struct label *socklabel,
    struct sockaddr *addr)
{
	return sb_check_sockaddr(cred, so, addr, SB_OP_NETWORK_INBOUND);
}

static int
sb_proc_check_signal(kauth_cred_t cred, proc_ident_t instigator,
    proc_ident_t target, int signum)
{
	const struct sb_kprofile *kp = sb_cred_profile(cred);
	bool self, same_sandbox;
	uint32_t action;
	proc_t proc;

	if (kp == NULL || kp->version < SB_PROFILE_VERSION_SIGNAL) {
		return 0;
	}
	proc = proc_find_ident(target);
	if (proc == NULL) {
		return ESRCH;
	}
	self = instigator != NULL ? proc_ident_equal(instigator, target) :
	    proc == current_proc();
	kauth_cred_t target_cred = kauth_cred_proc_ref(proc);
	same_sandbox = sb_cred_profile(target_cred) == kp;
	kauth_cred_unref(&target_cred);
	proc_rele(proc);

	action = kp->default_action;
	for (uint32_t i = 0; i < kp->rule_count; i++) {
		const struct sb_rule *r = &kp->rules[i];

		if ((r->ops & SB_OP_SIGNAL) != 0 &&
		    (r->filter == SB_FILTER_ANY ||
		    (r->filter == SB_FILTER_SIGNAL_SELF && self) ||
		    (r->filter == SB_FILTER_SIGNAL_SAME_SANDBOX && same_sandbox))) {
			action = r->action;
		}
	}
	return action == SB_ACTION_ALLOW ? 0 : EPERM;
}

/* clonefile(2): a copy, so the source is read and the new name created */
static int
sb_vnode_check_clone(kauth_cred_t cred, struct vnode *dvp, struct label *dlabel,
    struct vnode *vp, struct label *label, struct componentname *cnp)
{
	int error = sb_check_vnode(cred, vp, SB_OP_FILE_READ_DATA);

	if (error == 0) {
		error = sb_check_name(cred, dvp, cnp, SB_OP_FILE_WRITE_CREATE);
	}
	return error;
}

static int
sb_vnode_check_copyfile(kauth_cred_t cred, struct vnode *dvp, struct label *dlabel,
    struct vnode *tvp, struct label *tlabel, struct vnode *fvp, struct label *flabel,
    struct componentname *cnp, mode_t mode, int flags)
{
	int error = sb_check_vnode(cred, fvp, SB_OP_FILE_READ_DATA);

	if (error == 0) {
		error = sb_check_name(cred, dvp, cnp, SB_OP_FILE_WRITE_CREATE);
	}
	if (error == 0 && tvp != NULL) {
		error = sb_check_vnode(cred, tvp, SB_OP_FILE_WRITE_UNLINK);
	}
	return error;
}

/* exchangedata(2) and the swap behind it rewrite both files */
static int
sb_vnode_check_exchangedata(kauth_cred_t cred, struct vnode *v1, struct label *vl1,
    struct vnode *v2, struct label *vl2)
{
	int error = sb_check_vnode(cred, v1, SB_OP_FILE_WRITE_DATA);

	if (error == 0) {
		error = sb_check_vnode(cred, v2, SB_OP_FILE_WRITE_DATA);
	}
	return error;
}

static int
sb_vnode_check_ioctl(kauth_cred_t cred, struct vnode *vp, struct label *label, unsigned long cmd)
{
	char path[MAXPATHLEN];
	int length = sizeof(path);
	struct sb_subject sj = { .ctx = SB_CTX_PATH, .command = (uint32_t)cmd };

	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	if (vp == NULL || vn_getpath(vp, path, &length) != 0 || length < 1) {
		path[0] = '\0';
		length = 1;
	}
	sj.path = path;
	sj.length = (size_t)length - 1;
	sj.vtype = vp != NULL ? (int)vnode_vtype(vp) : -1;
	// pushing input into a terminal (TIOCSTI) or taking over the console (TIOCCONS) lets a
	// sandboxed command type into the shell it shares a tty with: refused whatever the profile says.
	// Other ioctls stay explicit-only, termios and window size work under (deny default).
	// TIOCSPGRP (tcsetpgrp) and TIOCSCTTY would let a background sandboxed command take the
	// foreground of the user's terminal and read what is typed there: refused the same way. A
	// sandboxed shell runs without job control (see sandbox-exec -t to detach from the terminal).
	if (sj.vtype == VCHR && (cmd == TIOCSTI || cmd == TIOCCONS || cmd == TIOCSPGRP || cmd == TIOCSCTTY)) {
		return sb_deny_if_enforced(cred, cmd == TIOCSTI ? "file-ioctl TIOCSTI" : cmd == TIOCCONS ?
		    "file-ioctl TIOCCONS" : cmd == TIOCSPGRP ? "file-ioctl TIOCSPGRP" : "file-ioctl TIOCSCTTY");
	}
	return sb_decide_subject(cred, SB_OP_FILE_IOCTL, &sj);
}

static int
sb_file_check_fcntl(kauth_cred_t cred, struct fileglob *fg, struct label *label, int cmd, user_long_t arg)
{
	struct sb_subject sj = { .ctx = SB_CTX_PATH, .path = "", .vtype = -1, .command = (uint32_t)cmd };

	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	return sb_decide_subject(cred, SB_OP_SYSTEM_FCNTL, &sj);
}

/*
 * AF_UNIX connect and bind by the socket file's resolved path: the sockaddr checked in connect and bind
 * is what the caller typed, relative or through a symlink, this is where it really leads
 */
static int
sb_vnode_check_uipc_connect(kauth_cred_t cred, struct vnode *vp, struct label *label, socket_t so)
{
	char path[MAXPATHLEN];
	int length = sizeof(path);

	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	if (vp == NULL || vn_getpath(vp, path, &length) != 0 || length < 1) {
		path[0] = '\0';
		length = 1;
	}
	return sb_decide(cred, SB_OP_NETWORK_OUTBOUND, SB_CTX_UNIX, path, (size_t)length - 1, false, 0);
}

static int
sb_vnode_check_uipc_bind(kauth_cred_t cred, struct vnode *dvp, struct label *dlabel,
    struct componentname *cnp, struct vnode_attr *vap)
{
	char path[MAXPATHLEN];
	int length = sizeof(path);
	size_t used;
	int error;

	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	/* the socket file is created too */
	error = sb_check_name(cred, dvp, cnp, SB_OP_FILE_WRITE_CREATE);
	if (error != 0) {
		return error;
	}
	if (dvp == NULL || vn_getpath(dvp, path, &length) != 0 || length < 1) {
		path[0] = '\0';
		length = 1;
	}
	used = (size_t)length - 1;
	if (cnp != NULL && cnp->cn_nameptr != NULL) {
		size_t namelen = (size_t)cnp->cn_namelen;

		if (used + 1 + namelen + 1 > sizeof(path)) {
			return ENAMETOOLONG;
		}
		if (used == 0 || path[used - 1] != '/') {
			path[used++] = '/';
		}
		memcpy(path + used, cnp->cn_nameptr, namelen);
		used += namelen;
		path[used] = '\0';
	}
	return sb_decide(cred, SB_OP_NETWORK_INBOUND, SB_CTX_UNIX, path, used, false, 0);
}

/* sendto(2) and sendmsg(2) name their destination here instead of in connect(2) */
static int
sb_socket_check_send(kauth_cred_t cred, socket_t so, struct label *socklabel, struct sockaddr *addr)
{
	return sb_check_sockaddr(cred, so, addr, SB_OP_NETWORK_OUTBOUND);
}

/*
 * Debugging, task ports and thread injection: a sandboxed process reaches only processes
 * in the very same sandbox, never one outside it (its unsandboxed parent above all), whatever
 * the profile says. This holds for every profile version.
 */
static int
sb_check_target_proc(kauth_cred_t cred, proc_t target)
{
	const struct sb_kprofile *kp = sb_cred_profile(cred);
	kauth_cred_t target_cred;
	bool same;

	if (kp == NULL || kp == &sb_apple_profile) {
		return 0;
	}
	if (target == NULL) {
		return EPERM;
	}
	target_cred = kauth_cred_proc_ref(target);
	same = sb_cred_profile(target_cred) == kp;
	kauth_cred_unref(&target_cred);
	if (!same && OSIncrementAtomic(&sb_denials_logged) <= 1000) {
		char name[MAXCOMLEN + 1];

		proc_selfname(name, sizeof(name));
		printf("Sandbox: %s(%d) deny process access to pid %d\n", name, proc_selfpid(), proc_pid(target));
	}
	return same ? 0 : EPERM;
}

static int
sb_check_target(kauth_cred_t cred, struct proc_ident *pident)
{
	proc_t target;
	int error;

	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	if (pident == NULL) {
		return EPERM; /* a corpse or a token without a process */
	}
	target = proc_find_ident(pident);
	if (target == NULL) {
		return ESRCH;
	}
	error = sb_check_target_proc(cred, target);
	proc_rele(target);
	return error;
}

static int
sb_proc_check_debug(kauth_cred_t cred, struct proc_ident *pident)
{
	return sb_check_target(cred, pident);
}

static int
sb_proc_check_get_task_with_flavor(kauth_cred_t cred, struct proc_ident *pident, mach_task_flavor_t flavor)
{
	return sb_check_target(cred, pident);
}

static int
sb_proc_check_expose_task_with_flavor(kauth_cred_t cred, struct proc_ident *pident, mach_task_flavor_t flavor)
{
	return sb_check_target(cred, pident);
}

static int
sb_proc_check_task_id_token_get_task(kauth_cred_t cred, struct proc_ident *pident, mach_task_flavor_t flavor)
{
	return sb_check_target(cred, pident);
}

static int
sb_proc_check_get_task_special_port(kauth_cred_t cred, struct proc_ident *pident, int which)
{
	return sb_check_target(cred, pident);
}

static int
sb_proc_check_set_task_special_port(kauth_cred_t cred, struct proc_ident *pident, int which, struct ipc_port *port)
{
	return sb_check_target(cred, pident);
}

static int
sb_proc_check_remote_thread_create(kauth_cred_t cred, struct proc *proc, int flavor,
    thread_state_t new_state, mach_msg_type_number_t new_state_count)
{
	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	return sb_check_target_proc(cred, proc);
}

/* mounts and chroot change what the paths the rules name refer to: never from inside a sandbox */
static int
sb_deny_if_enforced(kauth_cred_t cred, const char *what)
{
	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	if (OSIncrementAtomic(&sb_denials_logged) <= 1000) {
		char name[MAXCOMLEN + 1];

		proc_selfname(name, sizeof(name));
		printf("Sandbox: %s(%d) deny %s\n", name, proc_selfpid(), what);
	}
	return EPERM;
}

static int
sb_mount_check_mount(kauth_cred_t cred, struct vnode *vp, struct label *vlabel,
    struct componentname *cnp, const char *vfc_name)
{
	return sb_deny_if_enforced(cred, "mount");
}

static int
sb_mount_check_remount(kauth_cred_t cred, struct mount *mp, struct label *mlabel, uint64_t flags)
{
	return sb_deny_if_enforced(cred, "remount");
}

static int
sb_mount_check_remount_with_flags(kauth_cred_t cred, struct mount *mp, struct label *mlabel, int *flagsp)
{
	return sb_deny_if_enforced(cred, "remount");
}

static int
sb_mount_check_umount(kauth_cred_t cred, struct mount *mp, struct label *mlabel)
{
	return sb_deny_if_enforced(cred, "unmount");
}

static int
sb_mount_check_snapshot_revert(kauth_cred_t cred, struct mount *mp, const char *name)
{
	return sb_deny_if_enforced(cred, "snapshot revert");
}

/*
 * fsctl and ffsctl hand commands a filesystem does not know to its VNOP_IOCTL, past the vnode
 * ioctl hook, and this hook sees only the mount. Under a sandbox only commands that move data out
 * (_IOR) and the few known safe ones pass: FSIOC_CAS_BSDFLAGS goes through chflags and its
 * own hook, the seek-hole calls only read.
 */
static int
sb_mount_check_fsctl(kauth_cred_t cred, struct mount *mp, struct label *label, unsigned long cmd)
{
	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	if ((cmd & IOC_DIRMASK) == IOC_OUT || cmd == FSIOC_CAS_BSDFLAGS || cmd == FSIOC_FIOSEEKHOLE ||
	    cmd == FSIOC_FIOSEEKDATA || cmd == IOCBASECMD(FSIOC_FIOSEEKHOLE) || cmd == IOCBASECMD(FSIOC_FIOSEEKDATA)) {
		return 0;
	}
	return sb_deny_if_enforced(cred, "fsctl");
}

/* an NECP descriptor sets up network flows without a connect to check: network-outbound, remote */
static int
sb_necp_check_open(kauth_cred_t cred, int flags)
{
	if (!sb_cred_enforced(cred)) {
		return 0;
	}
	return sb_decide(cred, SB_OP_NETWORK_OUTBOUND, SB_CTX_INET, "(necp)", 0, false, 0);
}

static int
sb_vnode_check_chroot(kauth_cred_t cred, struct vnode *dvp, struct label *dlabel, struct componentname *cnp)
{
	return sb_deny_if_enforced(cred, "chroot");
}

static struct mac_policy_ops sb_ops = {
	.mpo_cred_label_associate = sb_cred_label_associate,
	.mpo_cred_label_destroy = sb_cred_label_destroy,
	.mpo_cred_label_update = sb_cred_label_update,
	.mpo_policy_syscall = sb_policy_syscall,
	.mpo_proc_check_signal = sb_proc_check_signal,
	.mpo_socket_check_bind = sb_socket_check_bind,
	.mpo_socket_check_connect = sb_socket_check_connect,
	.mpo_vnode_check_access = sb_vnode_check_access,
	.mpo_vnode_check_create = sb_vnode_check_create,
	.mpo_vnode_check_deleteextattr = sb_vnode_check_deleteextattr,
	.mpo_vnode_check_exec = sb_vnode_check_exec,
	.mpo_vnode_check_getattrlist = sb_vnode_check_getattrlist,
	.mpo_vnode_check_link = sb_vnode_check_link,
	.mpo_vnode_check_open = sb_vnode_check_open,
	.mpo_vnode_check_readdir = sb_vnode_check_readdir,
	.mpo_vnode_check_readlink = sb_vnode_check_readlink,
	.mpo_vnode_check_rename = sb_vnode_check_rename,
	.mpo_vnode_check_setacl = sb_vnode_check_setacl,
	.mpo_vnode_check_setattrlist = sb_vnode_check_setattrlist,
	.mpo_vnode_check_setextattr = sb_vnode_check_setextattr,
	.mpo_vnode_check_setflags = sb_vnode_check_setflags,
	.mpo_vnode_check_setmode = sb_vnode_check_setmode,
	.mpo_vnode_check_setowner = sb_vnode_check_setowner,
	.mpo_vnode_check_setutimes = sb_vnode_check_setutimes,
	.mpo_vnode_check_stat = sb_vnode_check_stat,
	.mpo_vnode_check_truncate = sb_vnode_check_truncate,
	.mpo_vnode_check_unlink = sb_vnode_check_unlink,
	.mpo_vnode_check_clone = sb_vnode_check_clone,
	.mpo_vnode_check_copyfile = sb_vnode_check_copyfile,
	.mpo_vnode_check_exchangedata = sb_vnode_check_exchangedata,
	.mpo_vnode_check_swap = sb_vnode_check_exchangedata,
	.mpo_vnode_check_ioctl = sb_vnode_check_ioctl,
	.mpo_vnode_check_chroot = sb_vnode_check_chroot,
	.mpo_file_check_fcntl = sb_file_check_fcntl,
	.mpo_socket_check_send = sb_socket_check_send,
	.mpo_vnode_check_uipc_connect = sb_vnode_check_uipc_connect,
	.mpo_vnode_check_uipc_bind = sb_vnode_check_uipc_bind,
	.mpo_proc_check_debug = sb_proc_check_debug,
	.mpo_proc_check_get_task_with_flavor = sb_proc_check_get_task_with_flavor,
	.mpo_proc_check_expose_task_with_flavor = sb_proc_check_expose_task_with_flavor,
	.mpo_proc_check_task_id_token_get_task = sb_proc_check_task_id_token_get_task,
	.mpo_proc_check_get_task_special_port = sb_proc_check_get_task_special_port,
	.mpo_proc_check_set_task_special_port = sb_proc_check_set_task_special_port,
	.mpo_proc_check_remote_thread_create = sb_proc_check_remote_thread_create,
	.mpo_mount_check_mount = sb_mount_check_mount,
	.mpo_mount_check_remount = sb_mount_check_remount,
	.mpo_mount_check_remount_with_flags = sb_mount_check_remount_with_flags,
	.mpo_mount_check_umount = sb_mount_check_umount,
	.mpo_mount_check_snapshot_revert = sb_mount_check_snapshot_revert,
	.mpo_mount_check_fsctl = sb_mount_check_fsctl,
	.mpo_socket_check_create = sb_socket_check_create,
	.mpo_necp_check_open = sb_necp_check_open,
};

static struct mac_policy_conf sb_policy = {
	.mpc_name = SB_POLICY_NAME,
	.mpc_fullname = "PureDarwin Sandbox",
	.mpc_labelnames = NULL,
	.mpc_labelname_count = 0,
	.mpc_ops = &sb_ops,
	/* Credentials keep pointers into this kext, so it can never unload. */
	.mpc_loadtime_flags = 0,
	.mpc_field_off = &sb_slot,
	.mpc_runtime_flags = 0,
};

// security.mac.sandbox: the atomic-file code in Security names its temp files after the
// sentinel and gives up on a keychain when the lookup fails
SYSCTL_DECL(_security_mac);
SYSCTL_NODE(_security_mac, OID_AUTO, sandbox, CTLFLAG_RW | CTLFLAG_LOCKED, 0, "Sandbox");
static char sb_sentinel[16];
static int sb_audio_active;
SYSCTL_STRING(_security_mac_sandbox, OID_AUTO, sentinel, CTLFLAG_RD | CTLFLAG_LOCKED,
    sb_sentinel, 0, "Sandbox extension sentinel");
SYSCTL_INT(_security_mac_sandbox, OID_AUTO, audio_active, CTLFLAG_RD | CTLFLAG_LOCKED,
    &sb_audio_active, 0, "Audio active");
SYSCTL_INT(_security_mac_sandbox, OID_AUTO, log_lookups, CTLFLAG_RW | CTLFLAG_LOCKED,
    &sb_log_lookups, 0, "Log denied Mach and XPC lookups");

kern_return_t
sandbox_kext_start(kmod_info_t *ki, void *data)
{
	int error;

	sb_lock_group = lck_grp_alloc_init("Sandbox", LCK_GRP_ATTR_NULL);
	sb_apply_lock = lck_mtx_alloc_init(sb_lock_group, LCK_ATTR_NULL);

	error = mac_policy_register(&sb_policy, &sb_handle, data);
	if (error != 0) {
		printf("Sandbox: policy registration failed (%d)\n", error);
		return KERN_FAILURE;
	}
	printf("Sandbox: policy registered (label slot %d)\n", sb_slot);

	snprintf(sb_sentinel, sizeof(sb_sentinel), ".sb-%08x", (uint32_t)random());
	sysctl_register_oid(&sysctl__security_mac_sandbox);
	sysctl_register_oid(&sysctl__security_mac_sandbox_sentinel);
	sysctl_register_oid(&sysctl__security_mac_sandbox_audio_active);
	sysctl_register_oid(&sysctl__security_mac_sandbox_log_lookups);
	if (!PE_parse_boot_argn("sb_log_lookups", &sb_log_lookups, sizeof(sb_log_lookups))) {
		sb_log_lookups = 0;
	}
	return KERN_SUCCESS;
}

kern_return_t
sandbox_kext_stop(kmod_info_t *ki, void *data)
{
	return KERN_FAILURE;
}
