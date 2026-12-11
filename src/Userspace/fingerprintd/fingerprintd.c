// fingerprintd - the fingerprint service: the one process that talks to a fingerprint reader
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// It finds the reader through IOKit, opens it as root, then runs as _fingerprintd for good. The
// reader itself is driven by a backend (fp_backend.h); everything else is decided here:
// - verify: root callers only (loginwindow), a pause after each no-match, and after five in a
//   row the account is locked out of fingerprints until its password is typed correctly
// - enroll: a person for themselves with their password, or root for anyone
// - delete and list: a person for themselves, root for anyone
// - info: anyone, the reader's name, kind and the sentence to show the user
// Any doubt about the reader's answer is a failure, never a match.

#include "fp_backends.h"
#include "fp_client.h"
#include "fp_crypto.h"
#include "fp_policy.h"
#include "pdaccounts_client.h"
#include "store.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define SERVICE_USER "_fingerprintd"
#define VERIFY_LIMIT_MS 25000
#define ENROLL_LIMIT_MS 120000
#define VERIFY_GAP_MS 2000
#define NOMATCH_PAUSE_S 2
#define IDLE_CHECK_MS 30000
#define RECENT 64

static const struct fp_backend *be;
static int dev_broken, dev_wedged;
// Starts in a row where the reader didn't answer, kept across restarts in a root-owned file opened before
// dropping root. Each failed try is a USB transfer that times out, and on a shared EHCI controller that
// stalls everything else on it, the mouse too, so after FAILED_TRIES_MAX the reader is left alone until it
// goes away.
#define FAILED_TRIES_FILE "/var/run/fingerprintd.failed"
#define FAILED_TRIES_MAX 2
static int failed_fd = -1, failed_tries;

static void failed_tries_save(int n)
{
	char buf[16];
	int len = snprintf(buf, sizeof(buf), "%d\n", n);

	failed_tries = n;
	if (failed_fd < 0)
		return;
	if (ftruncate(failed_fd, 0) == 0)
		(void)pwrite(failed_fd, buf, (size_t)len, 0);
}
// the machine secret and the pinned key, in locked memory
static struct {
	uint8_t secret[FP_SECRET_LEN];
	uint8_t pin[FP_PIN_MAX];
	size_t pin_len;
} M;

static struct {
	uid_t uid;
	int64_t at;
} recent[RECENT];

typedef struct {
	int fd;
	uid_t uid;
	pdac_message *m;
} request;

static int64_t
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void
say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void
say(const char *fmt, ...)
{
	va_list ap;
	time_t t = time(NULL);
	char when[32];

	strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", localtime(&t));
	fprintf(stderr, "%s fingerprintd: ", when);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

static void
reply(request *r, int ok, const char *result, const char *message)
{
	pdac_item items[3] = { { "status", ok ? "ok" : "error", 0 }, { "message", message ? message : "", 0 },
		{ "result", result ? result : "", 0 } };

	pdac_write(r->fd, items, 3);
}

static void
progress(void *ctx, int what, int sample)
{
	request *r = ctx;
	char line[256];

	if (what == FP_P_TOUCH && sample > 0)
		snprintf(line, sizeof(line), "Sample %d of %d. %s", sample, be->caps->enroll_samples, be->caps->prompt);
	else if (what == FP_P_TOUCH)
		snprintf(line, sizeof(line), "%s", be->caps->prompt);
	else if (what == FP_P_AGAIN)
		snprintf(line, sizeof(line), "%s", be->caps->again);
	else
		return;
	pdac_item item = { "progress", line, 0 };
	pdac_write(r->fd, &item, 1);
}

// the caller hung up or sent more: either way it no longer waits for this operation
static int
caller_gone(void *ctx)
{
	request *r = ctx;
	struct pollfd p = { r->fd, POLLIN, 0 };

	return poll(&p, 1, 0) > 0;
}

static int
target(request *r, uid_t *uid, char *name, size_t len)
{
	const char *user = pdac_get(r->m, "user");
	struct passwd *pw;

	if (user != NULL && *user) {
		if ((pw = getpwnam(user)) == NULL)
			return -1;
		if (r->uid != 0 && pw->pw_uid != r->uid)
			return -1;
	} else if ((pw = getpwuid(r->uid)) == NULL) {
		return -1;
	}
	*uid = pw->pw_uid;
	strlcpy(name, pw->pw_name, len);
	return 0;
}

static void
ctx_for(const struct fp_user *u, struct fp_ctx *c)
{
	memcpy(c->secret, M.secret, FP_SECRET_LEN);
	memcpy(c->user, u->userid, FP_USER_LEN);
	memcpy(c->pin, M.pin, FP_PIN_MAX);
	c->pin_len = M.pin_len;
}

// only match-on-chip readers are served so far
static int
device_ready(request *r)
{
	if (be != NULL && be->caps->match == FP_MATCH_ON_CHIP && !dev_broken && !be->lost())
		return 1;
	reply(r, 0, "unavailable", "The fingerprint reader is not available.");
	return 0;
}

// a record made with another reader can't be checked on this one
static int
ours(const struct fp_user *u)
{
	return be != NULL && strcmp(u->backend, be->caps->name) == 0;
}

static void
after_device(enum fp_result res)
{
	uint8_t pin[FP_PIN_MAX];
	size_t n;

	// trust on first use: the first key an operation went through with is the reader's from then on
	if (M.pin_len == 0 && res != FP_R_PIN && be->session_pin != NULL && (n = be->session_pin(pin)) > 0) {
		if (store_pin(be->caps->name, pin, n) == 0) {
			memcpy(M.pin, pin, n);
			M.pin_len = n;
			say("pinned the reader's key");
		} else {
			say("the reader's key could not be saved");
		}
	}
	if (res == FP_R_PIN)
		say("refused the reader: its key is not the one pinned in %s/machine.%s", FP_DIR, be->caps->name);
	// a failure the reader can't be trusted after: the next start opens it fresh
	if (res == FP_R_DEVICE || res == FP_R_WEDGED) {
		dev_broken = 1;
		if (res == FP_R_WEDGED) {
			dev_wedged = 1;
			say("the reader needs to be powered off and on again");
		}
	}
}

static int
password_ok(const char *name, const char *password)
{
	pdac_item items[3] = { { "op", "verify_password", 0 }, { "user", name, 0 }, { "password", password, 0 } };
	char message[256];

	return password != NULL && *password && pdac_call(items, 3, message, sizeof(message)) == 0;
}

static void
op_enroll(request *r)
{
	const char *label = pdac_get(r->m, "label"), *password = pdac_get(r->m, "password");
	struct fp_user u;
	struct fp_ctx c;
	struct fp_hooks hooks = { r, progress, caller_gone };
	struct fp_finger f = { .ref_len = 0 };
	char name[256];
	uid_t uid;
	enum fp_result res;
	int have;

	if (target(r, &uid, name, sizeof(name)) != 0)
		return reply(r, 0, NULL, "You can enroll a finger only for your own account.");
	if (label == NULL || !store_label_ok(label))
		return reply(r, 0, NULL, "Name the finger with letters, digits, spaces, '-' or '_'.");
	if (r->uid != 0 && !password_ok(name, password))
		return reply(r, 0, NULL, "The password is incorrect.");
	if ((have = store_load(uid, &u)) < 0)
		return reply(r, 0, NULL, "The fingerprint record could not be read.");
	if (!device_ready(r))
		return;
	// a record from another reader is replaced; its fingers can't be used here anyway
	if (have == 0 && ours(&u) && u.count >= FP_MAX_FINGERS)
		return reply(r, 0, NULL, "This account already has a finger enrolled. Remove it first.");
	if ((have == 1 || !ours(&u)) && store_new(&u, be->caps->name) != 0)
		return reply(r, 0, NULL, "No random data for a new record.");
	ctx_for(&u, &c);
	say("enroll for uid %u by uid %u", (unsigned)uid, (unsigned)r->uid);
	res = be->enroll(&c, &hooks, ENROLL_LIMIT_MS, f.ref, &f.ref_len);
	fpc_wipe(&c, sizeof(c));
	after_device(res);
	say("enroll for uid %u: result %d", (unsigned)uid, res);
	if (res != FP_R_DONE || f.ref_len == 0 || f.ref_len > FP_REF_MAX) {
		const char *why = res == FP_R_BADSAMPLE ? "The finger could not be read. Try again." :
		    res == FP_R_TIMEOUT ? "The time for enrolling ran out." :
		    res == FP_R_CANCELLED ? "Enrolling was cancelled." :
		    res == FP_R_PIN ? "The fingerprint reader is not the one this computer trusts." :
		    "The fingerprint reader failed.";
		return reply(r, 0, NULL, why);
	}
	strlcpy(f.label, label, sizeof(f.label));
	u.f[u.count++] = f;
	u.fails = 0;
	if (store_save(uid, &u) != 0)
		return reply(r, 0, NULL, "The finger was read but the record could not be saved.");
	reply(r, 1, "done", NULL);
}

static int
too_soon(uid_t uid)
{
	int64_t t = now_ms();
	int slot = 0;

	for (int i = 0; i < RECENT; i++) {
		if (recent[i].uid == uid && recent[i].at != 0) {
			if (t - recent[i].at < VERIFY_GAP_MS)
				return 1;
			slot = i;
			break;
		}
		if (recent[i].at < recent[slot].at)
			slot = i;
	}
	recent[slot].uid = uid;
	recent[slot].at = t;
	return 0;
}

static void
op_verify(request *r)
{
	struct fp_user u;
	struct fp_ctx c;
	struct fp_hooks hooks = { r, NULL, caller_gone };
	char name[256];
	uid_t uid;
	enum fp_result res;
	const char *word;
	int have, save;

	if (r->uid != 0)
		return reply(r, 0, NULL, "Only the system may check a fingerprint.");
	if (target(r, &uid, name, sizeof(name)) != 0)
		return reply(r, 0, NULL, "There is no such user.");
	have = store_load(uid, &u);
	if ((word = fp_verify_gate(&u, have, be ? be->caps->name : NULL)) != NULL)
		return reply(r, have < 0 ? 0 : 1, word, strcmp(word, "locked") == 0 ? "Too many tries. Use the password." : NULL);
	if (too_soon(uid))
		return reply(r, 1, "busy", NULL);
	if (!device_ready(r))
		return;
	ctx_for(&u, &c);
	res = be->verify(&c, u.f[0].ref, u.f[0].ref_len, &hooks, VERIFY_LIMIT_MS);
	fpc_wipe(&c, sizeof(c));
	after_device(res);
	say("verify for uid %u: result %d", (unsigned)uid, res);
	word = fp_verify_outcome(&u, res, &save);
	if (save && store_save(uid, &u) != 0)
		say("the failure count for uid %u could not be saved", (unsigned)uid);
	if (res == FP_R_NOMATCH)
		sleep(NOMATCH_PAUSE_S);
	reply(r, 1, word, NULL);
}

static void
op_reset(request *r)
{
	struct fp_user u;
	char name[256];
	uid_t uid;

	if (r->uid != 0)
		return reply(r, 0, NULL, "Only the system may do that.");
	if (target(r, &uid, name, sizeof(name)) != 0)
		return reply(r, 0, NULL, "There is no such user.");
	if (store_load(uid, &u) == 0 && u.fails != 0) {
		u.fails = 0;
		store_save(uid, &u);
	}
	reply(r, 1, NULL, NULL);
}

static void
op_delete(request *r)
{
	char name[256];
	uid_t uid;

	if (target(r, &uid, name, sizeof(name)) != 0)
		return reply(r, 0, NULL, "You can remove only your own fingerprint.");
	if (store_remove(uid) != 0)
		return reply(r, 0, NULL, "The fingerprint record could not be removed.");
	say("record of uid %u removed by uid %u", (unsigned)uid, (unsigned)r->uid);
	reply(r, 1, NULL, be != NULL && be->caps->match == FP_MATCH_ON_CHIP ?
	    "This computer no longer accepts that finger. The template stays in the reader's memory." :
	    "This computer no longer accepts that finger.");
}

static void
op_list(request *r)
{
	struct fp_user u;
	char name[256];
	uid_t uid;
	int have, usable;

	if (target(r, &uid, name, sizeof(name)) != 0)
		return reply(r, 0, NULL, "You can see only your own fingerprint.");
	have = store_load(uid, &u);
	if (have < 0)
		return reply(r, 0, NULL, "The fingerprint record could not be read.");
	usable = have == 0 && u.count > 0 && ours(&u);
	pdac_item items[3] = { { "status", "ok", 0 }, { "label", usable ? u.f[0].label : "", 0 },
		{ "locked", usable && u.fails >= FP_LOCKOUT ? "yes" : "no", 0 } };
	pdac_write(r->fd, items, 3);
}

static void
op_info(request *r)
{
	int up = be != NULL && !dev_broken && !be->lost();
	pdac_item items[6] = { { "status", "ok", 0 }, { "reader", be ? be->caps->name : "", 0 },
		{ "available", up ? "yes" : "no", 0 },
		{ "sensor", be == NULL ? "" : be->caps->sensor == FP_SENSOR_SWIPE ? "swipe" : "press", 0 },
		{ "prompt", be ? be->caps->prompt : "", 0 }, { "samples", "", 0 } };
	char samples[16];

	snprintf(samples, sizeof(samples), "%d", be ? be->caps->enroll_samples : 0);
	items[5].value = samples;
	pdac_write(r->fd, items, 6);
}

static void
serve(int fd)
{
	pdac_message m;
	request r = { .fd = fd, .m = &m };
	struct timeval tv = { 10, 0 };
	gid_t gid;
	const char *op;

	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (getpeereid(fd, &r.uid, &gid) != 0 || pdac_read(fd, &m) != 0)
		return;
	op = pdac_get(&m, "op");
	if (op == NULL)
		reply(&r, 0, NULL, "The request names no operation.");
	else if (strcmp(op, "verify") == 0)
		op_verify(&r);
	else if (strcmp(op, "enroll") == 0)
		op_enroll(&r);
	else if (strcmp(op, "delete") == 0)
		op_delete(&r);
	else if (strcmp(op, "list") == 0)
		op_list(&r);
	else if (strcmp(op, "reset") == 0)
		op_reset(&r);
	else if (strcmp(op, "info") == 0)
		op_info(&r);
	else
		reply(&r, 0, NULL, "The fingerprint service doesn't know that operation.");
	pdac_free(&m);
}

static int
drop_to(const struct passwd *pw)
{
	gid_t g = pw->pw_gid;

	if (setgroups(1, &g) != 0 || setgid(pw->pw_gid) != 0 || setuid(pw->pw_uid) != 0)
		return -1;
	// for good: getting root back must fail
	if (setuid(0) == 0 || seteuid(0) == 0 || getuid() != pw->pw_uid || geteuid() != pw->pw_uid)
		return -1;
	return 0;
}

// the service that carries FingerprintBackend = name, or 0
static uint32_t
lookup(const char *name, void *ctx)
{
	CFMutableDictionaryRef match, props;
	CFStringRef value;

	(void)ctx;
	match = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	props = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	value = CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	if (match == NULL || props == NULL || value == NULL) {
		if (match)
			CFRelease(match);
		if (props)
			CFRelease(props);
		if (value)
			CFRelease(value);
		return 0;
	}
	CFDictionarySetValue(props, CFSTR(FP_BACKEND_PROPERTY), value);
	CFDictionarySetValue(match, CFSTR(kIOPropertyMatchKey), props);
	CFRelease(props);
	CFRelease(value);
	// takes match
	return IOServiceGetMatchingService(MACH_PORT_NULL, match);
}

static int
reader_present(void)
{
	uint32_t s;

	if (fp_pick(fp_backends, lookup, NULL, &s) == NULL)
		return 0;
	IOObjectRelease(s);
	return 1;
}

int
main(void)
{
	struct sockaddr_un sun = { .sun_family = AF_UNIX };
	struct rlimit none = { 0, 0 };
	struct passwd *pw;
	const struct fp_backend *found;
	uint32_t service = 0;
	int s;

	signal(SIGPIPE, SIG_IGN);
	setrlimit(RLIMIT_CORE, &none);
	umask(077);
	if (getuid() != 0) {
		say("must be started as root by launchd");
		return 1;
	}
	if (fpc_selftest() != 0) {
		say("the crypto self test failed, not starting");
		return 1;
	}
	if (mlock(&M, sizeof(M)) != 0)
		say("the machine secret could not be locked in memory");
	if ((pw = getpwnam(SERVICE_USER)) == NULL || pw->pw_uid == 0) {
		say("the %s user is missing, not starting", SERVICE_USER);
		return 1;
	}
	if (store_open(FP_DIR, pw->pw_uid, pw->pw_gid) != 0) {
		say("%s can't be used, errno %d", FP_DIR, errno);
		return 1;
	}
	if ((found = fp_pick(fp_backends, lookup, NULL, &service)) != NULL) {
		if (found->open(service) == 0)
			be = found;
		else
			say("the %s reader would not open", found->caps->name);
		IOObjectRelease(service);
	}
	strlcpy(sun.sun_path, FP_SOCKET, sizeof(sun.sun_path));
	unlink(FP_SOCKET);
	if ((s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0 || bind(s, (struct sockaddr *)&sun, sizeof(sun)) != 0 ||
	    chmod(FP_SOCKET, 0666) != 0 || listen(s, 8) != 0) {
		say("can't listen on %s, errno %d", FP_SOCKET, errno);
		return 1;
	}
	if ((failed_fd = open(FAILED_TRIES_FILE, O_RDWR | O_CREAT | O_CLOEXEC, 0600)) >= 0) {
		char buf[16] = "";

		if (pread(failed_fd, buf, sizeof(buf) - 1, 0) > 0)
			failed_tries = atoi(buf);
	}
	if (drop_to(pw) != 0) {
		say("can't give up root, not starting");
		return 1;
	}
	if (be != NULL && store_machine(be->caps->name, M.secret, M.pin, &M.pin_len) != 0) {
		say("the machine record can't be read or made");
		return 1;
	}
	if (be != NULL && be->hello() != 0) {
		say("the reader did not answer");
		dev_broken = 1;
		failed_tries_save(failed_tries + 1);
		if (failed_tries >= FAILED_TRIES_MAX)
			say("the reader did not answer %d times, leaving it alone until it goes away", failed_tries);
	} else if (be != NULL)
		failed_tries_save(0);
	if (be == NULL)
		say("running as %s, no reader", SERVICE_USER);
	else
		say("running as %s, %s reader %s", SERVICE_USER, be->caps->name, dev_broken ? "not available" : "ready");
	for (;;) {
		struct pollfd p = { s, POLLIN, 0 };
		int fd;

		// readers open only as root: when one comes, goes or fails, start over through launchd;
		// a reader that needs a power cycle is left alone until it goes away
		// a reader that goes away gets a fresh count when it comes back
		if (be != NULL && be->lost())
			failed_tries_save(0);
		if ((be == NULL && reader_present()) || (be != NULL && (be->lost() || (dev_broken && !dev_wedged && failed_tries < FAILED_TRIES_MAX)))) {
			say("the reader changed, restarting");
			sleep(2);
			return 0;
		}
		if (poll(&p, 1, IDLE_CHECK_MS) <= 0)
			continue;
		if ((fd = accept(s, NULL, NULL)) < 0)
			continue;
		serve(fd);
		close(fd);
	}
}
