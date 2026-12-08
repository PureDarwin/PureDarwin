// fp_client.c - the client side of fingerprintd's socket, in the item framing pdaccountsd uses
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "fp_client.h"
#include "pdaccounts_client.h"

#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

static int
connect_service(int timeout_s)
{
	struct sockaddr_un sun = { .sun_family = AF_UNIX };
	struct timeval tv = { timeout_s, 0 };
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);

	if (fd < 0)
		return -1;
	strlcpy(sun.sun_path, FP_SOCKET, sizeof(sun.sun_path));
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

// the final reply, passing progress lines on; -1 when the service could not be reached or read
static int
exchange(const pdac_item *items, int count, int timeout_s, int cancel_fd,
    void (*progress)(const char *, void *), void *ctx, pdac_message *reply)
{
	int fd = connect_service(timeout_s);

	if (fd < 0)
		return -1;
	if (pdac_write(fd, items, count) != 0) {
		close(fd);
		return -1;
	}
	for (;;) {
		struct pollfd p[2] = { { fd, POLLIN, 0 }, { cancel_fd, POLLIN, 0 } };
		const char *line;

		if (poll(p, cancel_fd >= 0 ? 2 : 1, timeout_s * 1000) <= 0 || (cancel_fd >= 0 && p[1].revents)) {
			// closing the socket is the cancel: the service answers the device's next prompt with a stop
			close(fd);
			return -1;
		}
		if (pdac_read(fd, reply) != 0) {
			close(fd);
			return -1;
		}
		if (pdac_get(reply, "status") != NULL)
			break;
		if ((line = pdac_get(reply, "progress")) != NULL && progress)
			progress(line, ctx);
		pdac_free(reply);
	}
	close(fd);
	return 0;
}

static int
ok(const pdac_message *m)
{
	const char *s = pdac_get(m, "status");

	return s != NULL && strcmp(s, "ok") == 0;
}

static void
reason(const pdac_message *m, char *message, size_t len)
{
	const char *s = pdac_get(m, "message");

	if (message && len)
		strlcpy(message, s && *s ? s : "The fingerprint service did not answer.", len);
}

int
fp_verify_result(const char *user, int timeout_s, int cancel_fd, char *result, size_t len)
{
	pdac_item items[2] = { { "op", "verify", 0 }, { "user", user, 0 } };
	pdac_message m;
	const char *r;
	int match;

	if (result && len)
		result[0] = 0;
	if (user == NULL || exchange(items, 2, timeout_s, cancel_fd, NULL, NULL, &m) != 0)
		return 0;
	r = pdac_get(&m, "result");
	match = ok(&m) && r != NULL && strcmp(r, "match") == 0;
	if (result && len && r != NULL)
		strlcpy(result, r, len);
	pdac_free(&m);
	return match;
}

int
fp_verify(const char *user, int timeout_s, int cancel_fd)
{
	return fp_verify_result(user, timeout_s, cancel_fd, NULL, 0);
}

int
fp_has_finger(const char *user)
{
	char label[64];

	return fp_list(user, label, sizeof(label), NULL, 0) == 0 && label[0] != 0;
}

void
fp_password_ok(const char *user)
{
	pdac_item items[2] = { { "op", "reset", 0 }, { "user", user, 0 } };
	pdac_message m;

	if (user != NULL && exchange(items, 2, 5, -1, NULL, NULL, &m) == 0)
		pdac_free(&m);
}

int
fp_enroll(const char *user, const char *label, const char *password,
    void (*progress)(const char *line, void *ctx), void *ctx, char *message, size_t len)
{
	pdac_item items[4] = { { "op", "enroll", 0 }, { "label", label, 0 }, { "password", password ? password : "", 0 },
		{ "user", user, 0 } };
	pdac_message m;
	int r;

	if (exchange(items, user ? 4 : 3, 180, -1, progress, ctx, &m) != 0) {
		if (message && len)
			strlcpy(message, "The fingerprint service could not be reached.", len);
		return -1;
	}
	r = ok(&m) ? 0 : -1;
	reason(&m, message, len);
	pdac_free(&m);
	return r;
}

int
fp_delete(const char *user, char *message, size_t len)
{
	pdac_item items[2] = { { "op", "delete", 0 }, { "user", user, 0 } };
	pdac_message m;
	int r;

	if (exchange(items, user ? 2 : 1, 10, -1, NULL, NULL, &m) != 0) {
		if (message && len)
			strlcpy(message, "The fingerprint service could not be reached.", len);
		return -1;
	}
	r = ok(&m) ? 0 : -1;
	reason(&m, message, len);
	pdac_free(&m);
	return r;
}

int
fp_list(const char *user, char *label, size_t llen, char *message, size_t len)
{
	pdac_item items[2] = { { "op", "list", 0 }, { "user", user, 0 } };
	pdac_message m;
	const char *l;
	int r;

	label[0] = 0;
	if (exchange(items, user ? 2 : 1, 5, -1, NULL, NULL, &m) != 0) {
		if (message && len)
			strlcpy(message, "The fingerprint service could not be reached.", len);
		return -1;
	}
	r = ok(&m) ? 0 : -1;
	if (r == 0 && (l = pdac_get(&m, "label")) != NULL)
		strlcpy(label, l, llen);
	reason(&m, message, len);
	pdac_free(&m);
	return r;
}

int
fp_prompt(char *prompt, size_t len)
{
	pdac_item items[1] = { { "op", "info", 0 } };
	pdac_message m;
	const char *p, *a;
	int r = -1;

	if (len)
		prompt[0] = 0;
	if (exchange(items, 1, 5, -1, NULL, NULL, &m) != 0)
		return -1;
	p = pdac_get(&m, "prompt");
	a = pdac_get(&m, "available");
	if (ok(&m) && p != NULL && *p && a != NULL && strcmp(a, "yes") == 0) {
		strlcpy(prompt, p, len);
		r = 0;
	}
	pdac_free(&m);
	return r;
}
