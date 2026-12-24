// pdauthd - keeps the authorizations an administrator granted with their password
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

/*
 * Why this exists. PureDarwin has no kernel-enforced code signing, so a process cannot prove which program it
 * is, and a root XPC service cannot trust its client for who it is. What it can trust is that an administrator
 * agreed, with their password, to this one request. pdauthd is the only place that decides that, and the only
 * process besides the dialog that ever sees the password.
 *
 *   create     a process gets a fresh authorization: a 32-byte random handle, which is also its external form.
 *              The record notes the creator (uid, pid and pid version from the socket's kernel audit token).
 *   authorize  the creator, and only the creator, asks for 1..16 rights. pdauthd itself starts SecurityAgent as
 *              its own user (PDAUTH_AGENT_USER), never the requester's, on a login session's display that pdauthd
 *              connects to itself, with the requester's executable path (from the audit token, proc_pidpath)
 *              and every right it will grant. The name and password come back from the agent to pdauthd on a
 *              pipe the requester never holds; it learns only ok, denied or cancelled. pdauthd checks the name is
 *              in the dslocal group admin and the password against its SALTED-SHA512-PBKDF2 hash, then records
 *              exactly the rights the dialog showed. A root caller may instead send "user" and "password" itself
 *              (for tools that already are root); from anyone else those items are refused.
 *   check      the creator may ask whether its handle carries a right. Any other process must be root (uid 0
 *              in its audit token): the first such process becomes the handle's one redeemer, so a handle
 *              that leaked, or is replayed by another process, is refused.
 *   free       the creator throws the record away.
 *
 * Right names are printable ASCII only. Wrong passwords back off per requester (uid) and target name and per
 * requester over all names (1, 2, 4 ... 30 s), and the requester is locked out for 15 minutes after 10 failures in
 * a row: the requester, not the administrator, so no one can lock an administrator out. Names that are not
 * administrators run the same PBKDF2 against a dummy hash so timing does not tell admins apart. Each connection is
 * served on its own thread with a 10-second deadline for the whole request; a uid holds at most 4 connections
 * (root 32), 64 in all, and dialogs have their own pool (one per uid, 4 in all) so they never starve create and
 * check.
 * Records live only in memory: a restart forgets every grant, which fails closed.
 */

#include "pdaccounts.h"
#include "PDBackdrop.h"
#include "pdauthd.h"

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/message.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_RECORDS 512
#define MAX_PER_UID 32
#define MAX_RIGHTS 16
#define RIGHT_LEN 128
#define GRANT_SECONDS 300
#define UNUSED_SECONDS 600
#define MAX_CONNECTIONS 64
#define MAX_PER_UID_CONNECTIONS 4
#define MAX_ROOT_CONNECTIONS 32
#define MAX_DIALOGS 4
#define REQUEST_SECONDS 10
#define REQUEST_BYTES 16384
#define REQUEST_ITEMS 48
#define AGENT_SECONDS 90
#define AGENT_TRIES 3
#define MAX_ACCOUNTS 256
#define BACKOFF_MAX 30
#define LOCKOUT_FAILURES 10
#define LOCKOUT_SECONDS (15 * 60)

typedef struct {
	uid_t uid;
	pid_t pid;
	int pidversion;
} peer;

typedef struct {
	int used;
	uint8_t handle[PDAUTH_HANDLE_LEN];
	peer owner;
	int redeemed;
	peer redeemer;
	time_t created, granted;
	char admin[256];
	int nrights;
	char rights[MAX_RIGHTS][RIGHT_LEN];
} record;

typedef struct {
	int count;
	char *keys[REQUEST_ITEMS];
	char *values[REQUEST_ITEMS];
	size_t lens[REQUEST_ITEMS];
} request;

typedef struct {
	char name[300];
	int failures;
	time_t next_try, last;
} account;

static record records[MAX_RECORDS];
static account accounts[MAX_ACCOUNTS];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int connections;
static CFMutableDictionaryRef dummy;

static int dialog_begin(uid_t uid);
static void dialog_end(uid_t uid);

static void
wipe(void *p, size_t len)
{
	volatile uint8_t *v = p;
	while (len--)
		*v++ = 0;
}

static int
write_all(int fd, const void *buf, size_t len)
{
	const char *p = buf;
	while (len > 0) {
		ssize_t n = write(fd, p, len);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return -1;
		p += n;
		len -= (size_t)n;
	}
	return 0;
}

static void
reply(int fd, const char *status, const char *message, const void *handle)
{
	const char *keys[3] = { "status", "message", "handle" };
	const void *values[3] = { status, message ? message : "", handle };
	size_t lens[3] = { strlen(status), message ? strlen(message) : 0, PDAUTH_HANDLE_LEN };
	uint32_t n = handle ? 3 : 2;

	if (write_all(fd, &n, sizeof(n)) != 0)
		return;
	for (uint32_t i = 0; i < n; i++) {
		uint32_t kl = (uint32_t)strlen(keys[i]), vl = (uint32_t)lens[i];
		if (write_all(fd, &kl, 4) || write_all(fd, keys[i], kl) || write_all(fd, &vl, 4) || write_all(fd, values[i], vl))
			return;
	}
}

// reads the whole request before the deadline, or nothing: a client that trickles bytes is cut off
static int
read_deadline(int fd, void *buf, size_t len, time_t deadline)
{
	char *p = buf;
	while (len > 0) {
		int left = (int)(deadline - time(NULL));
		struct pollfd pfd = { fd, POLLIN, 0 };
		if (left <= 0 || poll(&pfd, 1, left * 1000) <= 0)
			return -1;
		ssize_t n = read(fd, p, len);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return -1;
		p += n;
		len -= (size_t)n;
	}
	return 0;
}

static void
request_free(request *r)
{
	for (int i = 0; i < r->count; i++) {
		wipe(r->values[i], r->lens[i]);
		free(r->keys[i]);
		free(r->values[i]);
	}
	r->count = 0;
}

static int
read_request(int fd, request *r)
{
	time_t deadline = time(NULL) + REQUEST_SECONDS;
	uint32_t count, len;
	size_t total = 0;

	memset(r, 0, sizeof(*r));
	if (read_deadline(fd, &count, 4, deadline) != 0 || count > REQUEST_ITEMS)
		return -1;
	for (uint32_t i = 0; i < 2 * count; i++) {
		if (read_deadline(fd, &len, 4, deadline) != 0 || len > REQUEST_BYTES || (total += len) > REQUEST_BYTES)
			goto bad;
		char *b = malloc(len + 1);
		if (b == NULL)
			goto bad;
		if (read_deadline(fd, b, len, deadline) != 0) {
			free(b);
			goto bad;
		}
		b[len] = '\0';
		if (i % 2 == 0) {
			r->keys[i / 2] = b;
		} else {
			r->values[i / 2] = b;
			r->lens[i / 2] = len;
			r->count++;
		}
	}
	return 0;
bad:
	if (r->count < REQUEST_ITEMS && r->keys[r->count] && r->values[r->count] == NULL)
		free(r->keys[r->count]);
	request_free(r);
	return -1;
}

static const char *
get_bytes(const request *r, const char *key, size_t *len)
{
	for (int i = 0; i < r->count; i++) {
		if (strcmp(r->keys[i], key) == 0) {
			if (len)
				*len = r->lens[i];
			return r->values[i];
		}
	}
	return NULL;
}

static const char *
get(const request *r, const char *key)
{
	size_t len;
	const char *v = get_bytes(r, key, &len);
	return v && strlen(v) == len ? v : NULL;
}

static int
same_peer(const peer *a, const peer *b)
{
	return a->uid == b->uid && a->pid == b->pid && a->pidversion == b->pidversion;
}

// a right is shown to a person and compared byte for byte: printable ASCII, no spaces at the ends
static int
right_ok(const char *right, size_t len)
{
	if (len == 0 || len >= RIGHT_LEN || strlen(right) != len || right[0] == ' ' || right[len - 1] == ' ')
		return 0;
	for (size_t i = 0; i < len; i++)
		if ((unsigned char)right[i] < 0x20 || (unsigned char)right[i] > 0x7e)
			return 0;
	return 1;
}

// display variables pass to the agent only when they are short, printable and contain no newline
static int
env_ok(const char *v)
{
	if (v == NULL || strlen(v) > 200)
		return 0;
	for (const char *p = v; *p; p++)
		if ((unsigned char)*p < 0x20 || (unsigned char)*p > 0x7e)
			return 0;
	return 1;
}

static void
expire_locked(void)
{
	time_t now = time(NULL);

	for (int i = 0; i < MAX_RECORDS; i++) {
		record *r = &records[i];

		if (!r->used)
			continue;
		if ((r->granted && now - r->granted > GRANT_SECONDS) || (!r->granted && now - r->created > UNUSED_SECONDS) ||
		    (r->owner.pid > 0 && kill(r->owner.pid, 0) != 0 && errno == ESRCH && !r->redeemed))
			wipe(r, sizeof(*r));
	}
}

static record *
find_locked(const request *m)
{
	size_t len = 0;
	const char *h = get_bytes(m, "handle", &len);
	record *found = NULL;

	if (h == NULL || len != PDAUTH_HANDLE_LEN)
		return NULL;
	for (int i = 0; i < MAX_RECORDS; i++) {
		// every record is compared in full, so timing says nothing about how much of a guess was right
		volatile uint8_t diff = 0;

		for (int k = 0; k < PDAUTH_HANDLE_LEN; k++)
			diff |= (uint8_t)(records[i].handle[k] ^ (uint8_t)h[k]);
		if (records[i].used && diff == 0)
			found = &records[i];
	}
	return found;
}

static void
op_create(int fd, const peer *p)
{
	int mine = 0;
	record *slot = NULL;
	uint8_t handle[PDAUTH_HANDLE_LEN];

	pthread_mutex_lock(&lock);
	for (int i = 0; i < MAX_RECORDS; i++) {
		if (records[i].used && records[i].owner.uid == p->uid)
			mine++;
		else if (!records[i].used && slot == NULL)
			slot = &records[i];
	}
	if (slot == NULL || mine >= MAX_PER_UID) {
		pthread_mutex_unlock(&lock);
		reply(fd, "error", "Too many authorizations are open.", NULL);
		return;
	}
	memset(slot, 0, sizeof(*slot));
	do {
		arc4random_buf(slot->handle, sizeof(slot->handle));
	} while (slot->handle[0] == 0 && slot->handle[1] == 0);
	slot->used = 1;
	slot->owner = *p;
	slot->created = time(NULL);
	memcpy(handle, slot->handle, sizeof(handle));
	pthread_mutex_unlock(&lock);
	reply(fd, "ok", NULL, handle);
}

/*
 * Backoff is kept per requester (uid) and target name, plus per requester over all names, so a user who guesses
 * slows and locks out only themselves: no one can lock an administrator out of their own account. Each attempt
 * is reserved before the PBKDF2 runs, in the same critical section as the check, as if it had already failed;
 * success clears it. Concurrent guesses therefore see the reservation and are refused. An entry that is still
 * backing off is never evicted: when the table is full of them, new guesses are refused.
 */
static account *
account_locked(uid_t requester, const char *name)
{
	char key[300];
	time_t now = time(NULL);
	account *free_slot = NULL;

	snprintf(key, sizeof(key), "%u:%s", (unsigned)requester, name);
	for (int i = 0; i < MAX_ACCOUNTS; i++) {
		if (accounts[i].name[0] && strcmp(accounts[i].name, key) == 0)
			return &accounts[i];
		// free, or long past its last failure: reusable
		if (free_slot == NULL && (!accounts[i].name[0] ||
		    (accounts[i].next_try <= now && now - accounts[i].last > LOCKOUT_SECONDS)))
			free_slot = &accounts[i];
	}
	if (free_slot == NULL)
		return NULL;
	memset(free_slot, 0, sizeof(*free_slot));
	strlcpy(free_slot->name, key, sizeof(free_slot->name));
	return free_slot;
}

static time_t
backoff_for(int failures)
{
	if (failures >= LOCKOUT_FAILURES)
		return LOCKOUT_SECONDS;
	int d = 1 << (failures > 1 ? failures - 1 : 0);
	return d < BACKOFF_MAX ? d : BACKOFF_MAX;
}

// reserves one attempt for the requester on name and on all names; 0 when either is backing off or locked out
static int
attempt_reserve(uid_t requester, const char *name, const peer *p)
{
	time_t now = time(NULL);
	int ok = 0;

	pthread_mutex_lock(&lock);
	account *a = account_locked(requester, name), *all = account_locked(requester, "*");
	if (a == NULL || all == NULL) {
		fprintf(stderr, "pdauthd: backoff table full, refused uid %u pid %d\n", p->uid, p->pid);
	} else if (a->next_try > now || all->next_try > now) {
		time_t until = a->next_try > all->next_try ? a->next_try : all->next_try;
		fprintf(stderr, "pdauthd: uid %u is %s for %ld s (%s), refused pid %d\n", requester,
		    (a->failures >= LOCKOUT_FAILURES || all->failures >= LOCKOUT_FAILURES) ? "locked out" : "backing off",
		    (long)(until - now), name, p->pid);
	} else {
		a->failures++;
		all->failures++;
		a->last = all->last = now;
		a->next_try = now + backoff_for(a->failures);
		all->next_try = now + backoff_for(all->failures);
		ok = 1;
	}
	pthread_mutex_unlock(&lock);
	return ok;
}

static void
attempt_settle(uid_t requester, const char *name, int success, const peer *p)
{
	pthread_mutex_lock(&lock);
	account *a = account_locked(requester, name), *all = account_locked(requester, "*");
	if (success) {
		if (a)
			a->failures = 0, a->next_try = 0;
		if (all)
			all->failures = 0, all->next_try = 0;
	} else {
		fprintf(stderr, "pdauthd: wrong name or password for %s from uid %u pid %d, failure %d%s\n", name, p->uid,
		    p->pid, all ? all->failures : -1, all && all->failures >= LOCKOUT_FAILURES ? ", uid locked out" : "");
	}
	pthread_mutex_unlock(&lock);
}

/*
 * The administrator check. 1 when name is an administrator and password is theirs. A name that is not an
 * administrator, or does not exist, costs the same PBKDF2 as a real one.
 */
static int
admin_password_ok(const char *name, const char *password, const peer *p)
{
	if (name == NULL || password == NULL || name[0] == '\0' || strlen(name) >= 256)
		return 0;
	if (!attempt_reserve(p->uid, name, p))
		return 0;
	CFMutableDictionaryRef rec = pda_group_has_member("admin", name) ? pda_copy_user(name) : NULL;
	int ok = pda_check_password(rec ? rec : dummy, password) && rec != NULL;
	if (rec)
		CFRelease(rec);
	attempt_settle(p->uid, name, ok, p);
	return ok;
}

/*
 * Every descriptor pdauthd makes is made close-on-exec while holding fdlock for reading; a fork for the agent holds
 * it for writing. So no fork can happen between a descriptor's creation and its FD_CLOEXEC, and the agent never
 * inherits another request's socket or pipe.
 */
static pthread_rwlock_t fdlock = PTHREAD_RWLOCK_INITIALIZER;

static int
cloexec_pipe(int fds[2])
{
	pthread_rwlock_rdlock(&fdlock);
	int r = pipe(fds);
	if (r == 0) {
		fcntl(fds[0], F_SETFD, FD_CLOEXEC);
		fcntl(fds[1], F_SETFD, FD_CLOEXEC);
	}
	pthread_rwlock_unlock(&fdlock);
	return r;
}

/*
 * The display the dialog goes to, connected by pdauthd (root) itself, never chosen by the requester. Two places
 * count, both under /var/run/user, which only root can write:
 *   /var/run/user/<uid>/wayland-0 in a 0700 directory of <uid>, both owned by <uid>: the requester's own session,
 *     used only for that requester (it already owns that display);
 *   /var/run/user/0/wayland-0 in a root-owned directory no one else can write: the console session's compositor,
 *     which is where a requester without a session of its own is shown.
 * Anything else, a missing socket, or a directory someone else could have put a socket into, means no dialog.
 */
static int
session_display(uid_t requester)
{
	static const char console[] = "/var/run/user/0";
	char own[64], path[PATH_MAX] = "";
	struct stat dsb, ssb, top;

	// /var/run/user is root-owned, and may be world-writable (a console or ssh login makes its own directory in it,
	// and not every filesystem keeps the sticky bit). So nothing in it is trusted by its name: each entry used below
	// must belong to root or the requester, and the socket that answers must be served by root or the requester
	// (checked on the connection), so another user cannot swap in a screen that reads the password.
	if (lstat("/var/run/user", &top) != 0 || !S_ISDIR(top.st_mode) || top.st_uid != 0) {
		fprintf(stderr, "pdauthd: display: /var/run/user unusable (errno %d mode %o uid %u)\n", errno, (unsigned)top.st_mode,
		        (unsigned)top.st_uid);
		return -1;
	}
	snprintf(own, sizeof(own), "/var/run/user/%u", (unsigned)requester);
	if (requester != 0 && lstat(own, &dsb) == 0 && S_ISDIR(dsb.st_mode) && dsb.st_uid == requester &&
	    (dsb.st_mode & 077) == 0) {
		snprintf(path, sizeof(path), "%s/wayland-0", own);
		if (lstat(path, &ssb) != 0 || !S_ISSOCK(ssb.st_mode) || ssb.st_uid != requester)
			path[0] = '\0';
	}
	if (path[0] == '\0' && lstat(console, &dsb) == 0 && S_ISDIR(dsb.st_mode) &&
	    (dsb.st_uid == 0 || dsb.st_uid == requester) && (dsb.st_mode & 022) == 0) {
		snprintf(path, sizeof(path), "%s/wayland-0", console);
		// loginwindow lends the console directory and socket to the person whose session it is: owner is root or the requester
		if (lstat(path, &ssb) != 0 || !S_ISSOCK(ssb.st_mode) || (ssb.st_uid != 0 && ssb.st_uid != requester))
			path[0] = '\0';
	}
	if (path[0] == '\0')
		return -1;

	struct sockaddr_un sun = { .sun_family = AF_UNIX };
	strlcpy(sun.sun_path, path, sizeof(sun.sun_path));
	pthread_rwlock_rdlock(&fdlock);
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd >= 0)
		fcntl(fd, F_SETFD, FD_CLOEXEC);
	pthread_rwlock_unlock(&fdlock);
	if (fd >= 0 && connect(fd, (struct sockaddr *)&sun, sizeof(sun)) == 0) {
		uid_t peer_uid = (uid_t)-1;
		gid_t peer_gid;

		if (getpeereid(fd, &peer_uid, &peer_gid) == 0 && (peer_uid == 0 || peer_uid == requester))
			return fd;
		fprintf(stderr, "pdauthd: display: %s is served by uid %d, not root or the requester\n", path, (int)peer_uid);
	} else {
		fprintf(stderr, "pdauthd: display: connect %s failed, errno %d\n", path, errno);
	}
	if (fd >= 0)
		close(fd);
	return -1;
}

/*
 * Who asks, as the dialog shows it: the requester's short and full name from its dslocal record, found by the uid
 * in its audit token, and the look of its own session (dark mode, accent color, desktop picture) from its own
 * preference files. Nothing here comes from the requesting program. The files belong to the requester, so they are
 * read without following a link, only when the requester owns them, and only a few checked values leave here.
 */
typedef struct {
	char user[80], realname[200], picture[100];
	int dark, accent;
	int backdrop;	// the Dock's small copy of the desktop, -1 without one
} agent_look;

static CFDictionaryRef
own_prefs(const char *home, const char *domain, uid_t uid)
{
	char path[1200];
	struct stat sb;
	UInt8 bytes[65536];
	size_t got = 0;

	snprintf(path, sizeof(path), "%s/Library/Preferences/%s.plist", home, domain);
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return NULL;
	if (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_uid != uid || sb.st_size > (off_t)sizeof(bytes)) {
		close(fd);
		return NULL;
	}
	while (got < sizeof(bytes)) {
		ssize_t n = read(fd, bytes + got, sizeof(bytes) - got);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		got += (size_t)n;
	}
	close(fd);
	CFDataRef data = CFDataCreate(NULL, bytes, (CFIndex)got);
	CFPropertyListRef plist = data ? CFPropertyListCreateWithData(NULL, data, kCFPropertyListImmutable, NULL, NULL) : NULL;
	if (data)
		CFRelease(data);
	if (plist != NULL && CFGetTypeID(plist) != CFDictionaryGetTypeID()) {
		CFRelease(plist);
		plist = NULL;
	}
	return plist;
}

// plain pixels of a fixed size, nothing in them to decode. Above the numbers the agent's descriptors get
static int
own_backdrop(const char *home, uid_t uid)
{
	char path[1200];
	struct stat sb;
	int fd, high = -1;

	snprintf(path, sizeof(path), "%s/" PD_BACKDROP_FILE, home);
	if ((fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)) < 0)
		return -1;
	if (fstat(fd, &sb) == 0 && S_ISREG(sb.st_mode) && sb.st_uid == uid && sb.st_size == PD_BACKDROP_BYTES)
		high = fcntl(fd, F_DUPFD_CLOEXEC, 10);
	close(fd);
	return high;
}

static void
requester_look(uid_t uid, agent_look *look)
{
	char home[1024];

	memset(look, 0, sizeof(*look));
	look->accent = 4;
	look->backdrop = -1;
	if (uid < PDA_FIRST_UID)
		return;
	CFMutableDictionaryRef rec = pda_copy_user_by_uid(uid);
	if (rec == NULL)
		return;
	if (!pda_attr(rec, "name", look->user, sizeof(look->user)) || !pda_valid_name(look->user))
		look->user[0] = '\0';
	// a full name may be any text but control characters, as it would be on screen anyway
	if (pda_attr(rec, "realname", look->realname, sizeof(look->realname))) {
		for (const unsigned char *c = (const unsigned char *)look->realname; *c; c++)
			if (*c < 0x20 || *c == 0x7f) {
				look->realname[0] = '\0';
				break;
			}
	} else {
		look->realname[0] = '\0';
	}
	int have_home = pda_attr(rec, "home", home, sizeof(home)) && home[0] == '/';
	CFRelease(rec);
	if (!have_home)
		return;

	CFDictionaryRef global = own_prefs(home, ".GlobalPreferences", uid);
	if (global != NULL) {
		CFTypeRef style = CFDictionaryGetValue(global, CFSTR("AppleInterfaceStyle"));
		CFTypeRef accent = CFDictionaryGetValue(global, CFSTR("AppleAccentColor"));
		int v = 4;
		look->dark = style != NULL;
		if (accent != NULL && CFGetTypeID(accent) == CFNumberGetTypeID())
			CFNumberGetValue(accent, kCFNumberIntType, &v);
		else if (accent != NULL && CFGetTypeID(accent) == CFStringGetTypeID())
			v = (int)CFStringGetIntValue(accent);
		look->accent = v >= -1 && v <= 6 ? v : 4;
		CFRelease(global);
	}
	look->backdrop = own_backdrop(home, uid);
	// without that one of the system's own pictures, by its bare name: the agent cannot read the requester's files
	CFDictionaryRef dock = own_prefs(home, "org.puredarwin.Dock", uid);
	if (dock != NULL) {
		CFTypeRef pic = CFDictionaryGetValue(dock, CFSTR("DesktopPicture"));
		if (pic != NULL && CFGetTypeID(pic) == CFStringGetTypeID() &&
		    CFStringGetCString(pic, look->picture, sizeof(look->picture), kCFStringEncodingUTF8)) {
			for (const unsigned char *c = (const unsigned char *)look->picture; *c; c++)
				if (*c < 0x20 || *c > 0x7e || *c == '/')
					look->picture[0] = '\0';
			if (look->picture[0] == '.')
				look->picture[0] = '\0';
		}
		CFRelease(dock);
	}
}

// an update leaves the agent's account out where its id is taken already, then the id is somebody else's
static int
agent_account_ok(void)
{
	static const char *const files[] = { "/etc/passwd", PDA_INDEX };
	int found = 0, other = 0;

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		FILE *f = fopen(files[i], "re");
		char *line = NULL;
		size_t cap = 0;
		if (f == NULL)
			continue;
		while (getline(&line, &cap, f) > 0) {
			char *rest = line, *name = strsep(&rest, ":");
			strsep(&rest, ":");
			char *uid = strsep(&rest, ":"), *gid = strsep(&rest, ":");
			if (name[0] == '#' || uid == NULL || gid == NULL || atoi(uid) != PDAUTH_AGENT_UID)
				continue;
			if (strcmp(name, PDAUTH_AGENT_USER) == 0 && atoi(gid) == PDAUTH_AGENT_GID)
				found = 1;
			else
				other = 1;
		}
		free(line);
		fclose(f);
	}
	return found && !other;
}

/*
 * Runs SecurityAgent and reads its answer on a pipe only pdauthd holds. 1 with name and password filled in, 0 for
 * cancel, a closed dialog or no screen.
 *
 * When pdauthd is root, as on a real system, the agent runs as its own user, PDAUTH_AGENT_USER, never as the
 * requester, so no process of the requester can read its memory or descriptors. It gets the session display as a
 * connected socket (WAYLAND_SOCKET) and pdauthd's own bootstrap: nothing of its environment comes from the
 * request or the requesting task. pdlinux runs everything as one user and has no privilege boundary to keep; only
 * there (pdauthd not root) does the agent use the display the request names.
 */
static int
agent_ask(const peer *p, const request *m, const char *client, char **rights, int nrights, int attempt,
    char *name, size_t namelen, char *password, size_t passlen)
{
	static const char *const passthrough[] = { "DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "XAUTHORITY", "PD_X11" };
	char envbuf[8][256];
	char *envp[16];
	int ne = 0, fds[2], display = -1;
	int root = getuid() == 0;

	// the agent's uid and gid are fixed numbers, as the account's are in the image: no directory lookup stands
	// between a request and its dialog (a flat-file account can take minutes to resolve here)
	if (root) {
		if (!agent_account_ok()) {
			fprintf(stderr, "pdauthd: uid %d is not only %s's, no dialog\n", PDAUTH_AGENT_UID, PDAUTH_AGENT_USER);
			return 0;
		}
		if ((display = session_display(p->uid)) < 0) {
			fprintf(stderr, "pdauthd: no login session display for uid %u, no dialog\n", p->uid);
			return 0;
		}
		envp[ne++] = "WAYLAND_SOCKET=4";
		envp[ne++] = "HOME=/var/empty";
		envp[ne++] = "USER=" PDAUTH_AGENT_USER;
	} else {
		for (size_t i = 0; i < sizeof(passthrough) / sizeof(passthrough[0]); i++) {
			char key[64];
			snprintf(key, sizeof(key), "env.%s", passthrough[i]);
			const char *v = get(m, key);
			if (env_ok(v) && v[0]) {
				snprintf(envbuf[ne], sizeof(envbuf[ne]), "%s=%s", passthrough[i], v);
				envp[ne] = envbuf[ne];
				ne++;
			}
		}
	}
	envp[ne++] = "PATH=/usr/bin:/bin:/usr/sbin:/sbin";
	// who asks, for the name field and the face, and the requester's own look; looked up before the fork
	agent_look look;
	char lookbuf[5][300];
	requester_look(p->uid, &look);
	if (look.user[0]) {
		snprintf(lookbuf[0], sizeof(lookbuf[0]), "PDAUTH_USER=%s", look.user);
		envp[ne++] = lookbuf[0];
	}
	if (look.realname[0]) {
		snprintf(lookbuf[1], sizeof(lookbuf[1]), "PDAUTH_REALNAME=%s", look.realname);
		envp[ne++] = lookbuf[1];
	}
	if (look.picture[0]) {
		snprintf(lookbuf[2], sizeof(lookbuf[2]), "PDAUTH_PICTURE=%s", look.picture);
		envp[ne++] = lookbuf[2];
	}
	snprintf(lookbuf[3], sizeof(lookbuf[3]), "PDAUTH_ACCENT=%d", look.accent);
	envp[ne++] = lookbuf[3];
	snprintf(lookbuf[4], sizeof(lookbuf[4]), "PDAUTH_DARK=%d", look.dark);
	envp[ne++] = lookbuf[4];
	if (look.backdrop >= 0)
		envp[ne++] = "PDAUTH_BACKDROP=5";
	envp[ne] = NULL;
	if (cloexec_pipe(fds) != 0) {
		if (look.backdrop >= 0)
			close(look.backdrop);
		if (display >= 0)
			close(display);
		return 0;
	}

	char tries[8];
	snprintf(tries, sizeof(tries), "%d", attempt);
	char *argv[4 + MAX_RIGHTS];
	int na = 0;
	argv[na++] = PDAUTH_AGENT;
	argv[na++] = tries;
	argv[na++] = (char *)client;
	for (int i = 0; i < nrights; i++)
		argv[na++] = rights[i];
	argv[na] = NULL;
	int maxfd = getdtablesize();
	uid_t agent_uid = PDAUTH_AGENT_UID;
	gid_t agent_gid = PDAUTH_AGENT_GID;

	pthread_rwlock_wrlock(&fdlock);
	pid_t child = fork();
	if (child == 0) {
		// the answer pipe on 3, the display on 4, the small desktop on 5, /dev/null on 0 and 1, pdauthd's stderr on 2, nothing else
		if (dup2(fds[1], 3) < 0 || (display >= 0 && dup2(display, 4) < 0) ||
		    (look.backdrop >= 0 && dup2(look.backdrop, 5) < 0))
			_exit(127);
		fcntl(3, F_SETFD, 0);
		if (display >= 0)
			fcntl(4, F_SETFD, 0);
		int null = open("/dev/null", O_RDWR | O_CLOEXEC);
		dup2(null, 0);
		dup2(null, 1);
		// its stderr stays pdauthd's (the console under launchd), so a dialog that cannot start says why
		if (root)
			for (int fd = display >= 0 ? 5 : 4; fd < maxfd; fd++)
				if (fd != 5 || look.backdrop < 0)
					close(fd);
		setsid();
		if (root && (setgroups(1, &agent_gid) != 0 || setgid(agent_gid) != 0 || setuid(agent_uid) != 0 ||
		    setuid(0) == 0 || getuid() != agent_uid))
			_exit(127);
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		execve(PDAUTH_AGENT, argv, envp);
		_exit(127);
	}
	pthread_rwlock_unlock(&fdlock);
	close(fds[1]);
	if (display >= 0)
		close(display);
	if (look.backdrop >= 0)
		close(look.backdrop);
	if (child < 0) {
		close(fds[0]);
		return 0;
	}
	if (root)
		fprintf(stderr, "pdauthd: dialog pid %d as uid %u for uid %u pid %d\n", child, agent_uid, p->uid, p->pid);

	char buf[1024];
	size_t got = 0;
	time_t deadline = time(NULL) + AGENT_SECONDS;
	while (got < sizeof(buf)) {
		int left = (int)(deadline - time(NULL));
		struct pollfd pfd = { fds[0], POLLIN, 0 };
		if (left <= 0 || poll(&pfd, 1, left * 1000) <= 0)
			break;
		ssize_t n = read(fds[0], buf + got, sizeof(buf) - got);
		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		got += (size_t)n;
	}
	close(fds[0]);
	kill(child, SIGKILL);
	int status;
	while (waitpid(child, &status, 0) < 0 && errno == EINTR)
		;

	int ok = 0;
	const char *u = buf, *uend = got ? memchr(buf, '\0', got) : NULL;
	const char *pw2 = uend ? uend + 1 : NULL;
	const char *pend = pw2 && pw2 < buf + got ? memchr(pw2, '\0', got - (size_t)(pw2 - buf)) : NULL;
	if (pend && uend > u && (size_t)(uend - u) < namelen && (size_t)(pend - pw2) < passlen) {
		memcpy(name, u, (size_t)(uend - u) + 1);
		memcpy(password, pw2, (size_t)(pend - pw2) + 1);
		ok = 1;
	}
	wipe(buf, sizeof(buf));
	return ok;
}


// SMJobBless and AuthorizationExecuteWithPrivileges always fail here: no privileged helper installer and no code
// signature check to tie a helper to its app, so granting the right that asks for them achieves nothing
static int
right_unusable(const char *right)
{
	static const char *const unusable[] = {
		"com.apple.ServiceManagement.blesshelper",
		"system.privilege.admin",
	};

	for (size_t i = 0; i < sizeof(unusable) / sizeof(unusable[0]); i++) {
		if (strcmp(right, unusable[i]) == 0)
			return 1;
	}
	return 0;
}

static void
op_authorize(int fd, const peer *p, request *m)
{
	char *rights[MAX_RIGHTS];
	int nrights = 0;
	char name[256], password[512], client[PROC_PIDPATHINFO_MAXSIZE];

	pthread_mutex_lock(&lock);
	record *r = find_locked(m);
	int mine = r != NULL && same_peer(&r->owner, p);
	int room = r ? MAX_RIGHTS - r->nrights : 0;
	pthread_mutex_unlock(&lock);
	if (!mine) {
		reply(fd, "error", "No such authorization.", NULL);
		return;
	}
	for (int i = 0; i < m->count; i++) {
		if (strcmp(m->keys[i], "right") != 0)
			continue;
		if (!right_ok(m->values[i], m->lens[i]) || nrights >= room) {
			reply(fd, "error", "A right name is not acceptable, or too many were asked for.", NULL);
			return;
		}
		rights[nrights++] = m->values[i];
	}
	if (nrights == 0) {
		reply(fd, "error", "No rights were asked for.", NULL);
		return;
	}
	fprintf(stderr, "pdauthd: uid %u pid %d asks for %d right(s), first %s\n", p->uid, p->pid, nrights, rights[0]);
	// rights nothing on this system can use, refused before any dialog so nobody types a password for nothing
	for (int i = 0; i < nrights; i++) {
		if (right_unusable(rights[i])) {
			fprintf(stderr, "pdauthd: refused %s to uid %u pid %d without a dialog, nothing here can use it\n",
			    rights[i], p->uid, p->pid);
			reply(fd, "denied", NULL, NULL);
			return;
		}
	}

	int ok = 0, cancelled = 0;
	const char *user = get(m, "user"), *pass = get(m, "password");
	if (user || pass) {
		// names and passwords from the caller itself: only for callers that are root already
		if (p->uid != 0) {
			fprintf(stderr, "pdauthd: refused a password sent by uid %u pid %d, only root may send one\n", p->uid, p->pid);
			reply(fd, "error", "Only root may send a password.", NULL);
			return;
		}
		ok = admin_password_ok(user, pass, p);
		if (ok)
			strlcpy(name, user, sizeof(name));
	} else {
		if (!dialog_begin(p->uid)) {
			reply(fd, "error", "A dialog is already open.", NULL);
			return;
		}
		if (p->pid <= 0 || proc_pidpath(p->pid, client, sizeof(client)) <= 0)
			strlcpy(client, "(unknown program)", sizeof(client));
		for (int attempt = 0; attempt < AGENT_TRIES && !ok; attempt++) {
			if (!agent_ask(p, m, client, rights, nrights, attempt, name, sizeof(name), password, sizeof(password))) {
				cancelled = 1;
				break;
			}
			ok = admin_password_ok(name, password, p);
			wipe(password, sizeof(password));
		}
		dialog_end(p->uid);
	}
	if (!ok) {
		reply(fd, cancelled ? "cancelled" : "denied", NULL, NULL);
		return;
	}

	pthread_mutex_lock(&lock);
	r = find_locked(m);
	if (r != NULL && same_peer(&r->owner, p) && r->nrights + nrights <= MAX_RIGHTS) {
		for (int i = 0; i < nrights; i++) {
			strlcpy(r->rights[r->nrights++], rights[i], RIGHT_LEN);
			fprintf(stderr, "pdauthd: %s granted %s to uid %u pid %d\n", name, rights[i], p->uid, p->pid);
		}
		strlcpy(r->admin, name, sizeof(r->admin));
		r->granted = time(NULL);
	} else {
		ok = 0;
	}
	pthread_mutex_unlock(&lock);
	reply(fd, ok ? "ok" : "denied", NULL, NULL);
}

static void
op_check(int fd, const peer *p, request *m)
{
	const char *right = get(m, "right");
	const char *status = "denied";
	char admin[256] = "";

	pthread_mutex_lock(&lock);
	record *r = find_locked(m);
	if (r != NULL && right != NULL && r->granted != 0) {
		int allowed = same_peer(&r->owner, p);
		if (!allowed && p->uid == 0) {
			// a handle is redeemed by one root process, the service it was meant for
			if (!r->redeemed) {
				r->redeemed = 1;
				r->redeemer = *p;
			}
			allowed = same_peer(&r->redeemer, p);
			if (!allowed)
				fprintf(stderr, "pdauthd: refused a replay by uid %u pid %d\n", p->uid, p->pid);
		} else if (!allowed) {
			fprintf(stderr, "pdauthd: refused a check by uid %u pid %d, only root redeems a handle\n", p->uid, p->pid);
		}
		for (int i = 0; allowed && i < r->nrights; i++) {
			if (strcmp(r->rights[i], right) == 0) {
				status = "ok";
				strlcpy(admin, r->admin, sizeof(admin));
			}
		}
	}
	pthread_mutex_unlock(&lock);
	reply(fd, status, admin, NULL);
}

static void
op_free(int fd, const peer *p, request *m)
{
	pthread_mutex_lock(&lock);
	record *r = find_locked(m);
	if (r != NULL && same_peer(&r->owner, p))
		wipe(r, sizeof(*r));
	pthread_mutex_unlock(&lock);
	reply(fd, "ok", NULL, NULL);
}

// who asks is what the kernel says about the other end of the socket, nothing the request carries
static int
peer_of(int fd, peer *p)
{
	audit_token_t token;
	socklen_t len = sizeof(token);

	if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERTOKEN, &token, &len) == 0 && len == sizeof(token)) {
		// the audit token's layout: [1] effective uid, [5] pid, [7] pid version
		p->uid = (uid_t)token.val[1];
		p->pid = (pid_t)token.val[5];
		p->pidversion = (int)token.val[7];
		return 0;
	}
	// a kernel without peer tokens (pdlinux): the uid and pid alone, a reused pid is not told apart
	gid_t gid;
	socklen_t plen = sizeof(p->pid);
	if (getpeereid(fd, &p->uid, &gid) != 0)
		return -1;
	// no peer pid either: records bind to the uid alone, which only a kernel without a privilege boundary
	// between users (pdlinux) lacks anyway
	if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &p->pid, &plen) != 0)
		p->pid = -1;
	p->pidversion = -1;
	return 0;
}

/*
 * Connection and dialog accounting. A uid may hold MAX_PER_UID_CONNECTIONS connections (root more, its services
 * check handles), MAX_CONNECTIONS in all. A dialog holds its connection for minutes, so dialogs have their own
 * small pool, one per uid and MAX_DIALOGS in all, and can never take the connections that create and check need.
 */
typedef struct {
	uid_t uid;
	int connections, dialogs;
} usage;

static usage usages[MAX_CONNECTIONS];
static int dialogs;

static usage *
usage_locked(uid_t uid, int make)
{
	usage *free_slot = NULL;
	for (int i = 0; i < MAX_CONNECTIONS; i++) {
		if ((usages[i].connections || usages[i].dialogs) && usages[i].uid == uid)
			return &usages[i];
		if (!usages[i].connections && !usages[i].dialogs && free_slot == NULL)
			free_slot = &usages[i];
	}
	if (make && free_slot) {
		free_slot->uid = uid;
		return free_slot;
	}
	return NULL;
}

static int
dialog_begin(uid_t uid)
{
	int ok = 0;
	pthread_mutex_lock(&lock);
	usage *u = usage_locked(uid, 0);
	if (u && u->dialogs < 1 && dialogs < MAX_DIALOGS) {
		u->dialogs++;
		dialogs++;
		ok = 1;
	}
	pthread_mutex_unlock(&lock);
	return ok;
}

static void
dialog_end(uid_t uid)
{
	pthread_mutex_lock(&lock);
	usage *u = usage_locked(uid, 0);
	if (u && u->dialogs > 0) {
		u->dialogs--;
		dialogs--;
	}
	pthread_mutex_unlock(&lock);
}

typedef struct {
	int fd;
	peer p;
} job;

static void *
serve(void *arg)
{
	job *jb = arg;
	int fd = jb->fd;
	peer p = jb->p;
	request m;
	struct timeval tv = { REQUEST_SECONDS, 0 };
	const char *op;

	free(jb);
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (read_request(fd, &m) != 0)
		goto out;
	pthread_mutex_lock(&lock);
	expire_locked();
	pthread_mutex_unlock(&lock);
	op = get(&m, "op");
	if (op == NULL)
		reply(fd, "error", "No operation.", NULL);
	else if (strcmp(op, "create") == 0)
		op_create(fd, &p);
	else if (strcmp(op, "authorize") == 0)
		op_authorize(fd, &p, &m);
	else if (strcmp(op, "check") == 0)
		op_check(fd, &p, &m);
	else if (strcmp(op, "free") == 0)
		op_free(fd, &p, &m);
	else
		reply(fd, "error", "Unknown operation.", NULL);
	request_free(&m);
out:
	close(fd);
	pthread_mutex_lock(&lock);
	connections--;
	usage *u = usage_locked(p.uid, 0);
	if (u)
		u->connections--;
	pthread_mutex_unlock(&lock);
	return NULL;
}

int
main(void)
{
	struct sockaddr_un sun = { .sun_family = AF_UNIX };
	int s;
	char secret[33];

	signal(SIGPIPE, SIG_IGN);
	umask(022);
	// the hash names that are not administrators are checked against, so they cost the same time
	arc4random_buf(secret, sizeof(secret) - 1);
	for (size_t i = 0; i < sizeof(secret) - 1; i++)
		secret[i] = (char)('a' + (unsigned char)secret[i] % 26);
	secret[sizeof(secret) - 1] = '\0';
	dummy = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (dummy == NULL || pda_set_password(dummy, secret) != 0) {
		fprintf(stderr, "pdauthd: can't make the dummy hash\n");
		return 1;
	}
	wipe(secret, sizeof(secret));

	strlcpy(sun.sun_path, PDAUTH_SOCKET, sizeof(sun.sun_path));
	unlink(PDAUTH_SOCKET);
	if ((s = socket(AF_UNIX, SOCK_STREAM, 0)) < 0 || bind(s, (struct sockaddr *)&sun, sizeof(sun)) != 0 ||
	    chmod(PDAUTH_SOCKET, 0666) != 0 || listen(s, 64) != 0) {
		fprintf(stderr, "pdauthd: can't listen on %s, errno %d\n", PDAUTH_SOCKET, errno);
		return 1;
	}
	fcntl(s, F_SETFD, FD_CLOEXEC);
	fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
	fprintf(stderr, "pdauthd: listening on %s\n", PDAUTH_SOCKET);
	for (;;) {
		// wait outside the lock: a fork for a dialog takes fdlock for writing and must not wait for the next
		// client to arrive. The listening socket does not block, so accept under the lock returns at once.
		struct pollfd lp = { s, POLLIN, 0 };
		if (poll(&lp, 1, -1) <= 0)
			continue;
		pthread_rwlock_rdlock(&fdlock);
		int fd = accept(s, NULL, NULL);
		if (fd >= 0) {
			fcntl(fd, F_SETFD, FD_CLOEXEC);
			fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
		}
		pthread_rwlock_unlock(&fdlock);
		pthread_t t;
		peer p;

		if (fd < 0)
			continue;
		if (peer_of(fd, &p) != 0) {
			close(fd);
			continue;
		}
		pthread_mutex_lock(&lock);
		usage *u = usage_locked(p.uid, 1);
		int cap = p.uid == 0 ? MAX_ROOT_CONNECTIONS : MAX_PER_UID_CONNECTIONS;
		int busy = connections >= MAX_CONNECTIONS || u == NULL || u->connections >= cap;
		if (!busy) {
			connections++;
			u->connections++;
		}
		pthread_mutex_unlock(&lock);
		if (busy) {
			fprintf(stderr, "pdauthd: busy, refused a connection from uid %u pid %d\n", p.uid, p.pid);
			close(fd);
			continue;
		}
		job *jb = malloc(sizeof(*jb));
		pthread_attr_t attr;
		pthread_attr_init(&attr);
		pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		if (jb != NULL)
			jb->fd = fd, jb->p = p;
		if (jb == NULL || pthread_create(&t, &attr, serve, jb) != 0) {
			free(jb);
			close(fd);
			pthread_mutex_lock(&lock);
			connections--;
			u = usage_locked(p.uid, 0);
			if (u)
				u->connections--;
			pthread_mutex_unlock(&lock);
		}
		pthread_attr_destroy(&attr);
	}
}
