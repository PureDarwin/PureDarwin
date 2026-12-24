/*
 * sbpl.c - compiles the Sandbox Profile Language into a kernel profile.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/sysctl.h>

#include "sandbox_profile.h"
#include "sbpl.h"

#define MAX_DEPTH 64
#define MAX_IMPORT_DEPTH 8

enum node_type { NODE_LIST, NODE_SYMBOL, NODE_STRING, NODE_REGEX, NODE_BOOL };

struct node {
	enum node_type type;
	int line;
	bool boolean;
	char *text;
	struct node **items;
	size_t count;
	size_t capacity;
};

// an operation is a value too: profiles pass (deny default) and the like into their own functions
enum value_kind { VALUE_NONE, VALUE_STRING, VALUE_BOOL, VALUE_OPERATION, VALUE_NUMBER, VALUE_FILTER };

struct value {
	enum value_kind kind;
	const char *string;
	bool boolean;
	long number;
	// a filter bound to a name, (let ((dir (subpath ...))) ...): compiled where the name is used
	const struct node *node;
};

struct binding {
	const char *name;
	struct value value;
};

// a (define (name args...) body...) form
struct function {
	const char *name;
	const struct node *form;
};

struct compiler {
	// the compositor socket a window server lookup allowed, emitted after every other rule so no later deny undoes it
	const char *window_server_socket;
	int window_server_line;
	const char *source;
	const char *file;
	const char *import_dir;
	unsigned import_depth;
	size_t pos;
	int line;
	bool failed;
	bool has_signal;
	bool has_mach_lookup;
	bool has_transport;
	bool supports_iokit_open;
	bool has_iokit_open;
	// the profile lets the process open the GPU (IOAccelerator), see compile_system_rules
	bool gpu;
	// sandbox-exec: refuse whatever the kernel cannot enforce instead of dropping it, see SBPL_STRICT
	bool strict;
	char *error;
	const char *const *parameters;
	struct binding *bindings;
	size_t binding_count;
	size_t binding_capacity;
	struct function *functions;
	size_t function_count;
	size_t function_capacity;
	// strings expressions made (string-append, regex-quote), kept until the end since bindings point into them
	char **made;
	size_t made_count;
	size_t made_capacity;
	// parsed imports, kept until the end since bindings point into them
	struct node **imports;
	size_t import_count;
	size_t import_capacity;
	struct sb_rule *rules;
	size_t rule_count;
	size_t rule_capacity;
	char *strings;
	size_t strings_size;
	size_t strings_capacity;
};

struct operation {
	const char *name;
	uint32_t ops;
};

static const struct operation operations[] = {
	{ "default", SB_OP_ALL | SB_OP_IOKIT_OPEN },
	{ "iokit-open", SB_OP_IOKIT_OPEN },
	{ "signal", SB_OP_SIGNAL },
	{ "mach-lookup", SB_OP_MACH_LOOKUP },
	{ "file*", SB_OP_FILE_ALL },
	{ "file-read*", SB_OP_FILE_READ_ALL },
	{ "file-read-data", SB_OP_FILE_READ_DATA },
	{ "file-read-metadata", SB_OP_FILE_READ_METADATA },
	{ "file-read-xattr", SB_OP_FILE_READ_DATA },
	{ "file-write*", SB_OP_FILE_WRITE_ALL },
	{ "file-write-data", SB_OP_FILE_WRITE_DATA },
	{ "file-write-create", SB_OP_FILE_WRITE_CREATE },
	{ "file-write-unlink", SB_OP_FILE_WRITE_UNLINK },
	{ "file-write-setugid", SB_OP_FILE_WRITE_SETUGID },
	{ "file-write-mode", SB_OP_FILE_WRITE_ATTR },
	{ "file-write-owner", SB_OP_FILE_WRITE_ATTR },
	{ "file-write-flags", SB_OP_FILE_WRITE_ATTR },
	{ "file-write-times", SB_OP_FILE_WRITE_ATTR },
	{ "file-write-xattr", SB_OP_FILE_WRITE_ATTR },
	{ "file-write-acl", SB_OP_FILE_WRITE_ATTR },
	{ "file-link", SB_OP_FILE_WRITE_CREATE },
	{ "file-mknod", SB_OP_FILE_WRITE_CREATE },
	{ "process*", SB_OP_PROCESS_EXEC },
	{ "process-exec", SB_OP_PROCESS_EXEC },
	{ "process-exec*", SB_OP_PROCESS_EXEC },
	{ "process-exec-interpreter", SB_OP_PROCESS_EXEC },
	{ "network*", SB_OP_NETWORK_ALL },
	{ "network-outbound", SB_OP_NETWORK_OUTBOUND },
	{ "network-inbound", SB_OP_NETWORK_INBOUND },
	{ "network-bind", SB_OP_NETWORK_INBOUND },
};

/* Strict profiles enforce these too, version 6 has ops for them; other profiles leave them unenforced. */
static const struct operation strict_operations[] = {
	{ "file-ioctl", SB_OP_FILE_IOCTL },
	{ "system-fcntl", SB_OP_SYSTEM_FCNTL },
	// launchd asks the kernel about these (global-name and local-name filters)
	{ "mach-register", SB_OP_MACH_REGISTER },
	{ "mach*", SB_OP_MACH_LOOKUP | SB_OP_MACH_REGISTER },
	// socket() of a family other than unix, inet and inet6 (socket-domain filter)
	{ "system-socket", SB_OP_SYSTEM_SOCKET },
};

/* socket-domain values by name, as profiles write them */
static const struct {
	const char *name;
	uint32_t domain;
} socket_domains[] = {
	{ "AF_UNIX", 1 }, { "AF_INET", 2 }, { "AF_ROUTE", 17 }, { "AF_NDRV", 27 }, { "AF_INET6", 30 },
	{ "AF_SYSTEM", 32 }, { "AF_VSOCK", 40 },
};

/* the domains a (socket-domain ...) filter names, false after a failure */
struct alternatives;
static bool
socket_domain_values(struct compiler *c, const struct node *f, struct alternatives *a);

/* Recognised but not enforced by the kernel policy: rules for these are dropped. */
static const char *const unenforced_prefixes[] = {
	"process-fork", "process-info", "process-codesigning", "sysctl",
	"ipc", "system", "mach", "iokit", "user-preference", "darwin-notification",
	"distributed-notification", "job-creation", "lsopen", "nvram", "pseudo-tty",
	"hid-control", "file-ioctl", "file-revoke", "file-search", "file-clone",
	"file-issue-extension", "file-map-executable", "dynamic-code-generation",
	"appleevent-send", "authorization-right-obtain", "opendirectory", "qtn",
	"socket-", "storage-", "boot-arg", "device-", "fs-", "generic-issue-extension",
	"syscall-", "file-lock", "file-test-existence",
};

static void
fail(struct compiler *c, int line, const char *format, ...)
{
	char *message = NULL;
	va_list ap;

	if (c->failed) {
		return;
	}
	c->failed = true;

	va_start(ap, format);
	if (vasprintf(&message, format, ap) < 0) {
		message = NULL;
	}
	va_end(ap);

	if (c->file != NULL) {
		if (asprintf(&c->error, "%s: line %d: %s", c->file, line,
		    message ? message : "out of memory") < 0) {
			c->error = NULL;
		}
	} else if (asprintf(&c->error, "line %d: %s", line, message ? message : "out of memory") < 0) {
		c->error = NULL;
	}
	free(message);
}

static struct node *
node_new(struct compiler *c, enum node_type type)
{
	struct node *n = calloc(1, sizeof(*n));

	if (n == NULL) {
		fail(c, c->line, "out of memory");
		return NULL;
	}
	n->type = type;
	n->line = c->line;
	return n;
}

static void
node_free(struct node *n)
{
	if (n == NULL) {
		return;
	}
	for (size_t i = 0; i < n->count; i++) {
		node_free(n->items[i]);
	}
	free(n->items);
	free(n->text);
	free(n);
}

static bool
node_append(struct compiler *c, struct node *list, struct node *item)
{
	if (list->count == list->capacity) {
		size_t capacity = list->capacity ? list->capacity * 2 : 8;
		struct node **items = realloc(list->items, capacity * sizeof(*items));

		if (items == NULL) {
			fail(c, item->line, "out of memory");
			node_free(item);
			return false;
		}
		list->items = items;
		list->capacity = capacity;
	}
	list->items[list->count++] = item;
	return true;
}

static void
skip_space(struct compiler *c)
{
	for (;;) {
		char ch = c->source[c->pos];

		if (ch == '\n') {
			c->line++;
			c->pos++;
		} else if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\f') {
			c->pos++;
		} else if (ch == ';') {
			while (c->source[c->pos] != '\0' && c->source[c->pos] != '\n') {
				c->pos++;
			}
		} else {
			return;
		}
	}
}

static bool
buffer_push(char **buffer, size_t *length, size_t *capacity, char ch)
{
	if (*length == *capacity) {
		size_t grown = *capacity ? *capacity * 2 : 32;
		char *p = realloc(*buffer, grown);

		if (p == NULL) {
			return false;
		}
		*buffer = p;
		*capacity = grown;
	}
	(*buffer)[(*length)++] = ch;
	return true;
}

/* A regex literal (#"...") keeps its backslashes, except the one escaping a quote. */
static char *
parse_quoted(struct compiler *c, bool raw)
{
	int start_line = c->line;
	char *buffer = NULL;
	size_t length = 0, capacity = 0;

	c->pos++;
	for (;;) {
		char ch = c->source[c->pos];

		if (ch == '\0') {
			free(buffer);
			fail(c, start_line, "unterminated string");
			return NULL;
		}
		c->pos++;
		if (ch == '"') {
			break;
		}
		if (ch == '\n') {
			c->line++;
		}
		if (ch == '\\' && c->source[c->pos] != '\0') {
			char next = c->source[c->pos++];

			if (next == '"') {
				ch = '"';
			} else if (raw) {
				if (!buffer_push(&buffer, &length, &capacity, '\\')) {
					goto oom;
				}
				ch = next;
			} else if (next == 'n') {
				ch = '\n';
			} else if (next == 't') {
				ch = '\t';
			} else {
				ch = next;
			}
		}
		if (!buffer_push(&buffer, &length, &capacity, ch)) {
			goto oom;
		}
	}
	if (buffer_push(&buffer, &length, &capacity, '\0')) {
		return buffer;
	}
oom:
	free(buffer);
	fail(c, start_line, "out of memory");
	return NULL;
}

static struct node *
parse_node(struct compiler *c, unsigned depth)
{
	struct node *n;
	char ch;

	if (depth > MAX_DEPTH) {
		fail(c, c->line, "nesting too deep");
		return NULL;
	}
	skip_space(c);
	ch = c->source[c->pos];

	if (ch == '\0') {
		fail(c, c->line, "unexpected end of profile");
		return NULL;
	}
	if (ch == ')') {
		fail(c, c->line, "unexpected ')'");
		return NULL;
	}
	if (ch == '(') {
		struct node *list = node_new(c, NODE_LIST);

		if (list == NULL) {
			return NULL;
		}
		c->pos++;
		for (;;) {
			struct node *item;

			skip_space(c);
			if (c->source[c->pos] == ')') {
				c->pos++;
				return list;
			}
			if (c->source[c->pos] == '\0') {
				fail(c, list->line, "unterminated list");
				node_free(list);
				return NULL;
			}
			item = parse_node(c, depth + 1);
			if (item == NULL || !node_append(c, list, item)) {
				node_free(list);
				return NULL;
			}
		}
	}
	if (ch == '"' || (ch == '#' && c->source[c->pos + 1] == '"')) {
		bool raw = (ch == '#');

		n = node_new(c, raw ? NODE_REGEX : NODE_STRING);
		if (n == NULL) {
			return NULL;
		}
		if (raw) {
			c->pos++;
		}
		n->text = parse_quoted(c, raw);
		if (n->text == NULL) {
			node_free(n);
			return NULL;
		}
		return n;
	}

	size_t start = c->pos;
	while ((ch = c->source[c->pos]) != '\0' && strchr(" \t\r\n\f();\"", ch) == NULL) {
		c->pos++;
	}
	n = node_new(c, NODE_SYMBOL);
	if (n == NULL) {
		return NULL;
	}
	n->text = strndup(c->source + start, c->pos - start);
	if (n->text == NULL) {
		fail(c, n->line, "out of memory");
		node_free(n);
		return NULL;
	}
	if (strcmp(n->text, "#t") == 0 || strcmp(n->text, "#f") == 0) {
		n->type = NODE_BOOL;
		n->boolean = (n->text[1] == 't');
	}
	return n;
}

static struct value
lookup_param(struct compiler *c, const char *name)
{
	struct value v = { VALUE_NONE, NULL, false };

	if (c->parameters == NULL) {
		return v;
	}
	for (size_t i = 0; c->parameters[i] != NULL && c->parameters[i + 1] != NULL; i += 2) {
		if (strcmp(c->parameters[i], name) == 0) {
			v.kind = VALUE_STRING;
			v.string = c->parameters[i + 1];
		}
	}
	return v;
}

static bool lookup_operation(const char *name, uint32_t *ops);
static bool truthy(struct value v);
static bool is_filter_head(const char *name);
static bool is_statement_head(const char *name);
static void compile_form(struct compiler *c, const struct node *form, unsigned depth);
static bool named_let(struct compiler *c, const struct node *n, bool statement, unsigned depth, struct value *out);
static const struct function *lookup_function(struct compiler *c, const char *name);
static bool push_binding(struct compiler *c, int line, const char *name, struct value v);

// a string an expression made, owned by the compiler until it finishes
static const char *
keep_made(struct compiler *c, char *s)
{
	if (s == NULL) {
		return NULL;
	}
	if (c->made_count == c->made_capacity) {
		size_t capacity = c->made_capacity ? c->made_capacity * 2 : 16;
		char **p = realloc(c->made, capacity * sizeof(*p));

		if (p == NULL) {
			free(s);
			return NULL;
		}
		c->made = p;
		c->made_capacity = capacity;
	}
	c->made[c->made_count++] = s;
	return s;
}

static struct value eval(struct compiler *c, const struct node *n);

static bool is_filter_head(const char *name);

// the string and number expressions of the profile language: concatenation, comparison, tests, defined?, string->number and quoting for a regex
static bool
eval_string_form(struct compiler *c, const struct node *n, struct value *out)
{
	const char *head = n->items[0]->text;

	if (strcmp(head, "string-append") == 0) {
		size_t length = 0;
		char *s;

		for (size_t i = 1; i < n->count; i++) {
			struct value part = eval(c, n->items[i]);
			if (part.kind != VALUE_STRING) {
				fail(c, n->line, "string-append expects strings");
				return true;
			}
			length += strlen(part.string);
		}
		s = malloc(length + 1);
		if (s == NULL) {
			fail(c, n->line, "out of memory");
			return true;
		}
		s[0] = '\0';
		for (size_t i = 1; i < n->count; i++) {
			strcat(s, eval(c, n->items[i]).string);
		}
		out->kind = VALUE_STRING;
		out->string = keep_made(c, s);
		return true;
	}
	if (strcmp(head, "string=?") == 0 && n->count == 3) {
		struct value a = eval(c, n->items[1]), b = eval(c, n->items[2]);

		out->kind = VALUE_BOOL;
		out->boolean = a.kind == VALUE_STRING && b.kind == VALUE_STRING && strcmp(a.string, b.string) == 0;
		return true;
	}
	if (strcmp(head, "string?") == 0 && n->count == 2) {
		out->kind = VALUE_BOOL;
		out->boolean = eval(c, n->items[1]).kind == VALUE_STRING;
		return true;
	}
	if ((strcmp(head, "+") == 0 || strcmp(head, "-") == 0) && n->count >= 2) {
		long total = 0;

		for (size_t i = 1; i < n->count && !c->failed; i++) {
			struct value v = eval(c, n->items[i]);

			if (v.kind != VALUE_NUMBER) {
				fail(c, n->line, "%s expects numbers", head);
				return true;
			}
			// (- x) negates, (- x y ...) subtracts from the first
			if (head[0] == '-' && i > 1)
				total -= v.number;
			else if (head[0] == '-' && n->count == 2)
				total = -v.number;
			else
				total += v.number;
		}
		out->kind = VALUE_NUMBER;
		out->number = total;
		return true;
	}
	if (strcmp(head, "number->string") == 0 && n->count == 2) {
		struct value v = eval(c, n->items[1]);
		char *text;

		if (v.kind != VALUE_NUMBER) {
			fail(c, n->line, "number->string expects a number");
			return true;
		}
		if (asprintf(&text, "%ld", v.number) < 0) {
			fail(c, n->line, "out of memory");
			return true;
		}
		out->kind = VALUE_STRING;
		out->string = keep_made(c, text);
		return true;
	}
	// if as an expression: the value of whichever branch the condition picks, #f with no else branch
	if (strcmp(head, "if") == 0 && (n->count == 3 || n->count == 4)) {
		struct value test = eval(c, n->items[1]);

		if (c->failed) {
			return true;
		}
		if (truthy(test)) {
			*out = eval(c, n->items[2]);
		} else if (n->count == 4) {
			*out = eval(c, n->items[3]);
		} else {
			out->kind = VALUE_BOOL;
			out->boolean = false;
		}
		return true;
	}
	if (strcmp(head, "string-length") == 0 && n->count == 2) {
		struct value v = eval(c, n->items[1]);

		if (v.kind != VALUE_STRING) {
			fail(c, n->line, "string-length expects a string");
			return true;
		}
		out->kind = VALUE_NUMBER;
		out->number = (long)strlen(v.string);
		return true;
	}
	if (strcmp(head, "substring") == 0 && (n->count == 3 || n->count == 4)) {
		struct value v = eval(c, n->items[1]), from = eval(c, n->items[2]);
		struct value to = n->count == 4 ? eval(c, n->items[3]) : (struct value){ VALUE_NONE, NULL, false, 0 };
		long length, start, end;
		char *copy;

		if (v.kind != VALUE_STRING || from.kind != VALUE_NUMBER || (n->count == 4 && to.kind != VALUE_NUMBER)) {
			fail(c, n->line, "substring expects a string and numbers");
			return true;
		}
		length = (long)strlen(v.string);
		start = from.number;
		end = n->count == 4 ? to.number : length;
		if (start < 0 || end < start || end > length) {
			fail(c, n->line, "substring range out of bounds");
			return true;
		}
		copy = strndup(v.string + start, (size_t)(end - start));
		if (copy == NULL) {
			fail(c, n->line, "out of memory");
			return true;
		}
		out->kind = VALUE_STRING;
		out->string = keep_made(c, copy);
		return true;
	}
	// equal? over the kinds of values this language has
	if (strcmp(head, "equal?") == 0 && n->count == 3) {
		struct value a = eval(c, n->items[1]), b = eval(c, n->items[2]);

		out->kind = VALUE_BOOL;
		out->boolean = a.kind == b.kind &&
		    ((a.kind == VALUE_STRING && strcmp(a.string, b.string) == 0) ||
		     (a.kind == VALUE_NUMBER && a.number == b.number) ||
		     (a.kind == VALUE_BOOL && a.boolean == b.boolean) ||
		     (a.kind == VALUE_OPERATION && strcmp(a.string, b.string) == 0) ||
		     a.kind == VALUE_NONE);
		return true;
	}
	// (let ((name value)...) body...): the names bound for the body, whose last form is the result
	if (strcmp(head, "let") == 0 && n->count >= 4 && n->items[1]->type == NODE_SYMBOL) {
		named_let(c, n, false, 0, out);
		return true;
	}
	if (strcmp(head, "let") == 0 && n->count >= 3 && n->items[1]->type == NODE_LIST) {
		const struct node *bindings = n->items[1];
		size_t saved = c->binding_count;
		struct value values[32];
		size_t count = bindings->count;

		if (count > 32) {
			fail(c, n->line, "let binds too many names");
			return true;
		}
		// every value is evaluated before any name is bound, as let (not let*) does
		for (size_t i = 0; i < count && !c->failed; i++) {
			const struct node *pair = bindings->items[i];

			if (pair->type != NODE_LIST || pair->count != 2 || pair->items[0]->type != NODE_SYMBOL) {
				fail(c, pair->line, "let expects (name value) pairs");
				return true;
			}
			values[i] = eval(c, pair->items[1]);
		}
		for (size_t i = 0; i < count && !c->failed; i++) {
			push_binding(c, n->line, bindings->items[i]->items[0]->text, values[i]);
		}
		for (size_t i = 2; i < n->count && !c->failed; i++) {
			*out = eval(c, n->items[i]);
		}
		c->binding_count = saved;
		return true;
	}
	if (strcmp(head, "not") == 0 && n->count == 2) {
		out->kind = VALUE_BOOL;
		out->boolean = !truthy(eval(c, n->items[1]));
		return true;
	}
	if (strcmp(head, "and") == 0 || strcmp(head, "or") == 0) {
		bool is_and = head[0] == 'a';

		out->kind = VALUE_BOOL;
		out->boolean = is_and;
		for (size_t i = 1; i < n->count && !c->failed; i++) {
			if (truthy(eval(c, n->items[i])) != is_and) {
				out->boolean = !is_and;
				break;
			}
		}
		return true;
	}
	// (defined? 'name): an operation, filter, variable or function this compiler knows
	if (strcmp(head, "defined?") == 0 && n->count == 2 && n->items[1]->type == NODE_SYMBOL) {
		const char *name = n->items[1]->text;
		uint32_t bits;

		if (name[0] == '\'') {
			name++;
		}
		out->kind = VALUE_BOOL;
		out->boolean = lookup_operation(name, &bits) || is_filter_head(name) || lookup_function(c, name) != NULL;
		for (size_t i = 0; i < c->binding_count && !out->boolean; i++) {
			out->boolean = strcmp(c->bindings[i].name, name) == 0;
		}
		return true;
	}
	if (strcmp(head, "string->number") == 0 && n->count == 2) {
		struct value v = eval(c, n->items[1]);
		char *end;

		// not a number reads as #f, as in Scheme
		out->kind = VALUE_BOOL;
		out->boolean = false;
		if (v.kind == VALUE_STRING && v.string[0] != '\0') {
			long number = strtol(v.string, &end, 10);
			if (*end == '\0') {
				out->kind = VALUE_NUMBER;
				out->number = number;
			}
		}
		return true;
	}
	if ((strcmp(head, "=") == 0 || strcmp(head, "<") == 0 || strcmp(head, ">") == 0 ||
	     strcmp(head, "<=") == 0 || strcmp(head, ">=") == 0) && n->count == 3) {
		struct value a = eval(c, n->items[1]), b = eval(c, n->items[2]);

		if (a.kind != VALUE_NUMBER || b.kind != VALUE_NUMBER) {
			fail(c, n->line, "%s expects numbers", head);
			return true;
		}
		out->kind = VALUE_BOOL;
		switch (head[0] == '=' ? 0 : head[1] == '=' ? (head[0] == '<' ? 1 : 2) : (head[0] == '<' ? 3 : 4)) {
		case 0: out->boolean = a.number == b.number; break;
		case 1: out->boolean = a.number <= b.number; break;
		case 2: out->boolean = a.number >= b.number; break;
		case 3: out->boolean = a.number < b.number; break;
		default: out->boolean = a.number > b.number; break;
		}
		return true;
	}
	if (strcmp(head, "regex-quote") == 0 && n->count == 2) {
		struct value v = eval(c, n->items[1]);
		const char *special = "\\^$.|?*+()[]{}";
		char *s, *d;

		if (v.kind != VALUE_STRING) {
			fail(c, n->line, "regex-quote expects a string");
			return true;
		}
		s = malloc(strlen(v.string) * 2 + 1);
		if (s == NULL) {
			fail(c, n->line, "out of memory");
			return true;
		}
		d = s;
		for (const char *p = v.string; *p; p++) {
			if (strchr(special, *p) != NULL) {
				*d++ = '\\';
			}
			*d++ = *p;
		}
		*d = '\0';
		out->kind = VALUE_STRING;
		out->string = keep_made(c, s);
		return true;
	}
	return false;
}

static struct value
eval(struct compiler *c, const struct node *n)
{
	struct value v = { VALUE_NONE, NULL, false };

	switch (n->type) {
	case NODE_STRING:
	case NODE_REGEX:
		v.kind = VALUE_STRING;
		v.string = n->text;
		return v;
	case NODE_BOOL:
		v.kind = VALUE_BOOL;
		v.boolean = n->boolean;
		return v;
	case NODE_SYMBOL:
		for (size_t i = c->binding_count; i-- > 0;) {
			if (strcmp(c->bindings[i].name, n->text) == 0) {
				return c->bindings[i].value;
			}
		}
		// a number literal
		{
			char *end;
			long number = strtol(n->text, &end, 10);

			if (end != n->text && *end == '\0') {
				v.kind = VALUE_NUMBER;
				v.number = number;
				return v;
			}
		}
		// an operation's name, as an argument: (moz-deny default) hands default to a function that denies it
		{
			uint32_t bits;

			if (lookup_operation(n->text, &bits)) {
				v.kind = VALUE_OPERATION;
				v.string = n->text;
				return v;
			}
		}
		fail(c, n->line, "unbound variable '%s'", n->text);
		return v;
	case NODE_LIST:
		if (n->count == 2 && n->items[0]->type == NODE_SYMBOL &&
		    strcmp(n->items[0]->text, "param") == 0) {
			struct value key = eval(c, n->items[1]);

			if (key.kind != VALUE_STRING) {
				fail(c, n->line, "param expects a string");
				return v;
			}
			return lookup_param(c, key.string);
		}
		if (n->count >= 1 && n->items[0]->type == NODE_SYMBOL && eval_string_form(c, n, &v)) {
			return v;
		}
		// a profile's own function used as a value, as Chrome's (param-true? x): its last form is the result
		if (n->count >= 1 && n->items[0]->type == NODE_SYMBOL && lookup_function(c, n->items[0]->text) != NULL) {
			const struct function *fn = lookup_function(c, n->items[0]->text);
			const struct node *signature = fn->form->items[1];
			size_t saved = c->binding_count;

			if (n->count != signature->count || fn->form->count < 3) {
				fail(c, n->line, "%s expects %zu arguments", fn->name, signature->count - 1);
				return v;
			}
			for (size_t i = 1; i < n->count && !c->failed; i++) {
				struct value arg = eval(c, n->items[i]);

				if (!c->failed) {
					push_binding(c, n->line, signature->items[i]->text, arg);
				}
			}
			if (!c->failed) {
				v = eval(c, fn->form->items[fn->form->count - 1]);
			}
			c->binding_count = saved;
			return v;
		}
		// a filter as a value, to be compiled where it is used
		if (n->count >= 1 && n->items[0]->type == NODE_SYMBOL && is_filter_head(n->items[0]->text)) {
			v.kind = VALUE_FILTER;
			v.node = n;
			return v;
		}
		// a rule inside an expression runs as a statement, as in Chrome's (let (...) (deny ...) #t)
		if (n->count >= 1 && n->items[0]->type == NODE_SYMBOL && is_statement_head(n->items[0]->text)) {
			compile_form(c, n, 1);
			return v;
		}
		fail(c, n->line, "unsupported expression");
		return v;
	}
	return v;
}

static bool
truthy(struct value v)
{
	return v.kind == VALUE_STRING || v.kind == VALUE_NUMBER || (v.kind == VALUE_BOOL && v.boolean);
}

static void emit_rule_full(struct compiler *c, int line, uint32_t ops, uint8_t action,
    uint8_t filter, const char *string, uint32_t value, uint16_t flags);

static void
emit_rule(struct compiler *c, int line, uint32_t ops, uint8_t action,
    uint8_t filter, const char *string)
{
	emit_rule_full(c, line, ops, action, filter, string, 0, 0);
}

static void
emit_rule_full(struct compiler *c, int line, uint32_t ops, uint8_t action,
    uint8_t filter, const char *string, uint32_t value, uint16_t flags)
{
	struct sb_rule rule = { .ops = ops, .action = action, .filter = filter, .flags = flags,
		                .str_offset = value };

	if (ops == 0) {
		return;
	}
	if (string != NULL) {
		size_t length = strlen(string);

		if (c->strings_size + length + 1 > SB_PROFILE_MAX_SIZE) {
			fail(c, line, "profile too large");
			return;
		}
		if (c->strings_size + length + 1 > c->strings_capacity) {
			size_t capacity = c->strings_capacity ? c->strings_capacity : 1024;
			char *p;

			while (capacity < c->strings_size + length + 1) {
				capacity *= 2;
			}
			p = realloc(c->strings, capacity);
			if (p == NULL) {
				fail(c, line, "out of memory");
				return;
			}
			c->strings = p;
			c->strings_capacity = capacity;
		}
		memcpy(c->strings + c->strings_size, string, length + 1);
		rule.str_offset = (uint32_t)c->strings_size;
		rule.str_length = (uint32_t)length;
		c->strings_size += length + 1;
	}

	if (c->rule_count == c->rule_capacity) {
		size_t capacity = c->rule_capacity ? c->rule_capacity * 2 : 64;
		struct sb_rule *rules = realloc(c->rules, capacity * sizeof(*rules));

		if (rules == NULL) {
			fail(c, line, "out of memory");
			return;
		}
		c->rules = rules;
		c->rule_capacity = capacity;
	}
	c->rules[c->rule_count++] = rule;
}

/* one port of an address filter, see SB_FILTER_PORT */
static void
emit_port_rule(struct compiler *c, int line, uint32_t ops, uint8_t action, uint8_t address, uint32_t port)
{
	size_t count = c->rule_count;

	emit_rule_full(c, line, ops, action, SB_FILTER_PORT, NULL, port, 0);
	if (c->rule_count > count) {
		c->rules[count].str_length = address;
	}
}

/* The kernel matches this subset: no groups, alternation or counted repetition. */
static bool
regex_supported(const char *re)
{
	for (const char *p = re; *p != '\0'; p++) {
		switch (*p) {
		case '\\':
			if (p[1] == '\0') {
				return false;
			}
			p++;
			break;
		case '(': case ')': case '|': case '{': case '}':
			return false;
		case '[':
			p++;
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
			if (*p != ']') {
				return false;
			}
			break;
		default:
			break;
		}
	}
	return true;
}

static void emit_path_rule(struct compiler *c, int line, uint32_t ops, uint8_t action,
    uint8_t filter, const char *path);

/* "HOST:PORT", HOST localhost or *, PORT a number or *. *port stays 0 for any port */
static bool
parse_endpoint(const char *endpoint, uint8_t *filter, uint32_t *port)
{
	const char *p;

	if (strncmp(endpoint, "localhost:", 10) == 0) {
		*filter = SB_FILTER_IP_LOCALHOST;
		p = endpoint + 10;
	} else if (strncmp(endpoint, "*:", 2) == 0) {
		p = endpoint + 2;
	} else {
		return false;
	}
	if (strcmp(p, "*") == 0) {
		return true;
	}
	if (*p == '\0' || strlen(p) > 5 || strspn(p, "0123456789") != strlen(p)) {
		return false;
	}
	*port = (uint32_t)strtoul(p, NULL, 10);
	return *port != 0 && *port <= UINT16_MAX;
}

static void
compile_address(struct compiler *c, const struct node *f, uint32_t ops, uint8_t action)
{
	const char *kind;

	if (f->count < 2 || f->items[1]->type != NODE_SYMBOL) {
		fail(c, f->line, "%s expects an address type", f->items[0]->text);
		return;
	}
	if (ops == 0) {
		return;
	}
	kind = f->items[1]->text;

	if (strcmp(kind, "ip") == 0 || strcmp(kind, "tcp") == 0 || strcmp(kind, "udp") == 0) {
		uint8_t filter = SB_FILTER_IP;
		uint32_t port = 0;

		if (f->count > 3) {
			fail(c, f->line, "%s %s expects at most one endpoint", f->items[0]->text, kind);
			return;
		}
		if (f->count == 3) {
			struct value v = eval(c, f->items[2]);

			if (c->failed) {
				return;
			}
			if (v.kind != VALUE_STRING) {
				fail(c, f->items[2]->line, "expected a network endpoint string");
				return;
			}
			if (!parse_endpoint(v.string, &filter, &port)) {
				fail(c, f->items[2]->line, "network endpoint \"%s\" is not localhost or * with a port or *",
				    v.string);
				return;
			}
		}
		bool localhost = filter == SB_FILTER_IP_LOCALHOST;
		if (strcmp(kind, "tcp") == 0) {
			filter = localhost ? SB_FILTER_TCP_LOCALHOST : SB_FILTER_TCP;
			c->has_transport = true;
		} else if (strcmp(kind, "udp") == 0) {
			filter = localhost ? SB_FILTER_UDP_LOCALHOST : SB_FILTER_UDP;
			c->has_transport = true;
		}
		if (port != 0) {
			// the kernel sees the peer's port at a connect or send and the own one at a bind. An allow
			// drops the other operation, a deny that would lose it is refused
			bool remote = strcmp(f->items[0]->text, "remote") == 0 || strcmp(f->items[0]->text, "to") == 0;
			uint32_t checked = ops & (remote ? SB_OP_NETWORK_OUTBOUND : SB_OP_NETWORK_INBOUND);

			if (checked != ops && action == SB_ACTION_DENY) {
				fail(c, f->line, "cannot enforce a deny of the %s port for %s", remote ? "remote" : "local",
				    remote ? "network-inbound" : "network-outbound");
				return;
			}
			c->has_transport = true;
			emit_port_rule(c, f->line, checked, action, filter, port);
			return;
		}
		emit_rule(c, f->line, ops, action, filter, NULL);
		return;
	}
	if (strcmp(kind, "unix-socket") == 0) {
		// no path: any AF_UNIX socket. A path filter only ever sees socket paths under network ops
		if (f->count == 2) {
			emit_rule(c, f->line, ops, action, SB_FILTER_REGEX, "^");
			return;
		}
		for (size_t i = 2; i < f->count; i++) {
			const struct node *p = f->items[i];
			const char *how;
			struct value v;
			uint8_t filter;

			if (p->type != NODE_LIST || p->count != 2 || p->items[0]->type != NODE_SYMBOL) {
				fail(c, p->line, "unix-socket expects a path filter");
				return;
			}
			how = p->items[0]->text;
			if (strcmp(how, "path-literal") == 0 || strcmp(how, "literal") == 0) {
				filter = SB_FILTER_UNIX_LITERAL;
			} else if (strcmp(how, "subpath") == 0) {
				filter = SB_FILTER_SUBPATH;
			} else if (strcmp(how, "path-regex") == 0 || strcmp(how, "regex") == 0) {
				filter = SB_FILTER_REGEX;
			} else {
				fail(c, p->line, "unix-socket does not take (%s ...)", how);
				return;
			}
			v = eval(c, p->items[1]);
			if (c->failed) {
				return;
			}
			if (v.kind != VALUE_STRING) {
				continue; /* an unset parameter matches nothing */
			}
			if (filter == SB_FILTER_REGEX && !regex_supported(v.string)) {
				if (action == SB_ACTION_ALLOW) {
					continue;
				}
				fail(c, p->line, "unsupported regular expression \"%s\"", v.string);
				return;
			}
			if (filter == SB_FILTER_UNIX_LITERAL) {
				emit_path_rule(c, p->line, ops, action, filter, v.string);
			} else if (filter == SB_FILTER_SUBPATH) {
				char *path = strdup(v.string);
				size_t length;

				if (path == NULL) {
					fail(c, p->line, "out of memory");
					return;
				}
				length = strlen(path);
				while (length > 1 && path[length - 1] == '/') {
					path[--length] = '\0';
				}
				emit_path_rule(c, p->line, ops, action, filter, keep_made(c, path));
			} else {
				emit_rule(c, p->line, ops, action, filter, v.string);
			}
		}
		return;
	}
	fail(c, f->line, "unsupported address type '%s'", kind);
}

static const char *const non_path_filters[] = {
	"preference-domain", "global-name", "local-name", "xpc-service-name",
	"ipc-posix-name", "ipc-posix-name-prefix", "ipc-posix-name-regex",
	"iokit-property", "iokit-user-client-class", "iokit-registry-entry-class",
	"sysctl-name", "sysctl-name-prefix", "target", "notification-name",
	"global-name-prefix", "global-name-regex", "socket-domain", "socket-type",
	"socket-protocol", "nvram-variable", "right-name", "signing-identifier", "control-name",
	"kext-bundle-id", "appleevent-destination", "iokit-user-client-class-prefix", "sysctl-name-regex", "iokit-connection",
	// file types are not checked, a rule narrowed to one stands for every type
	"vnode-type", "xpc-service-name-regex", "system-attribute",
	// the file mode bits are not checked, a rule that needs them stands for any mode
	"file-mode",
	"syscall-number", "machtrap-number", "fcntl-command", "ioctl-command",
	"socket-option-level", "socket-option-name",
};

static bool
is_non_path_filter(const char *name)
{
	for (size_t i = 0; i < sizeof(non_path_filters) / sizeof(non_path_filters[0]); i++) {
		if (strcmp(non_path_filters[i], name) == 0) {
			return true;
		}
	}
	return false;
}

// macOS profiles spell /var, /tmp and /etc under /private, while callers (e.g. connect() to /var/run/mDNSResponder) often pass the short path
static const char *
private_alias(const char *path)
{
	if (strncmp(path, "/private/var/", 13) == 0 || strcmp(path, "/private/var") == 0 ||
	    strncmp(path, "/private/tmp/", 13) == 0 || strcmp(path, "/private/tmp") == 0 ||
	    strncmp(path, "/private/etc/", 13) == 0 || strcmp(path, "/private/etc") == 0) {
		return path + 8;
	}
	return NULL;
}

// the kernel matches resolved vnode paths, so a path behind a symlink is also emitted resolved
static void
emit_path_rule(struct compiler *c, int line, uint32_t ops, uint8_t action,
    uint8_t filter, const char *path)
{
	char resolved[PATH_MAX], prefixed[PATH_MAX];
	const char *alias = private_alias(path);

	emit_rule(c, line, ops, action, filter, path);
	if (ops == 0 || path[0] != '/') {
		return;
	}
	if (alias != NULL) {
		emit_rule(c, line, ops, action, filter, alias);
	} else if ((strncmp(path, "/var/", 5) == 0 || strcmp(path, "/var") == 0 ||
	    strncmp(path, "/tmp/", 5) == 0 || strcmp(path, "/tmp") == 0 ||
	    strncmp(path, "/etc/", 5) == 0 || strcmp(path, "/etc") == 0) &&
	    snprintf(prefixed, sizeof(prefixed), "/private%s", path) < (int)sizeof(prefixed)) {
		emit_rule(c, line, ops, action, filter, prefixed);
	}
	if (realpath(path, resolved) != NULL) {
		const char *ralias = private_alias(resolved);
		if (strcmp(resolved, path) != 0 && (alias == NULL || strcmp(resolved, alias) != 0)) {
			emit_rule(c, line, ops, action, filter, resolved);
		}
		if (ralias != NULL && strcmp(ralias, path) != 0 && (alias == NULL || strcmp(ralias, alias) != 0)) {
			emit_rule(c, line, ops, action, filter, ralias);
		}
	}
}

static void compile_filter(struct compiler *c, const struct node *f, uint32_t ops, uint8_t action, unsigned depth);

static bool
compile_filter_function(struct compiler *c, const struct node *f, uint32_t ops, uint8_t action, unsigned depth)
{
	const struct function *fn = lookup_function(c, f->items[0]->text);

	if (fn == NULL) {
		return false;
	}
	const struct node *signature = fn->form->items[1];
	size_t saved = c->binding_count;

	if (f->count != signature->count || fn->form->count < 3) {
		fail(c, f->line, "%s expects %zu arguments", fn->name, signature->count - 1);
		return true;
	}
	for (size_t i = 1; i < f->count && !c->failed; i++) {
		struct value v = eval(c, f->items[i]);

		if (!c->failed) {
			push_binding(c, f->line, signature->items[i]->text, v);
		}
	}
	if (!c->failed) {
		compile_filter(c, fn->form->items[fn->form->count - 1], ops, action, depth + 1);
	}
	c->binding_count = saved;
	return true;
}

/*
 * Strict mode. A filter becomes a set of alternatives, atoms the kernel matches, any one of which
 * is a match. A regex with groups is expanded into group-free ones: (a|b) and (x)? multiply out.
 */
#define MAX_ALTERNATIVES 256

struct atom {
	uint8_t filter;
	const char *string;   /* path filters */
	uint32_t value;       /* vnode-type, fcntl-command, ioctl-command */
	bool unsupported;     /* a regex the kernel cannot match */
};

struct alternatives {
	struct atom items[MAX_ALTERNATIVES];
	size_t count;
	bool unknown;         /* a filter outside what the kernel checks, it may or may not match */
	bool overflow;
};

static void
alt_add(struct alternatives *a, uint8_t filter, const char *string, uint32_t value, bool unsupported)
{
	if (a->count == MAX_ALTERNATIVES) {
		a->overflow = true;
		return;
	}
	a->items[a->count++] = (struct atom){ filter, string, value, unsupported };
}

// the end of the group that opens at re[0], NULL when unbalanced
static const char *
regex_group_end(const char *re)
{
	int depth = 0;

	for (const char *p = re; *p != '\0'; p++) {
		if (*p == '\\' && p[1] != '\0') {
			p++;
		} else if (*p == '[') {
			p++;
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
			if (*p == '\0') {
				return NULL;
			}
		} else if (*p == '(') {
			depth++;
		} else if (*p == ')') {
			if (--depth == 0) {
				return p;
			}
		}
	}
	return NULL;
}

// splits re at its top-level |, calling out with each branch, false when unbalanced
static bool
regex_branches(struct compiler *c, const char *re, size_t length, const char **out, size_t *count, size_t max)
{
	size_t start = 0;
	int depth = 0;

	*count = 0;
	for (size_t i = 0; i <= length; i++) {
		char ch = i < length ? re[i] : '|';

		if (i < length && ch == '\\' && i + 1 < length) {
			i++;
			continue;
		}
		if (i < length && ch == '[') {
			i++;
			if (i < length && re[i] == '^') {
				i++;
			}
			if (i < length && re[i] == ']') {
				i++;
			}
			while (i < length && re[i] != ']') {
				if (re[i] == '\\' && i + 1 < length) {
					i++;
				}
				i++;
			}
			continue;
		}
		if (ch == '(') {
			depth++;
		} else if (ch == ')') {
			depth--;
		} else if (ch == '|' && depth == 0) {
			if (*count == max) {
				return false;
			}
			out[(*count)++] = keep_made(c, strndup(re + start, i - start));
			start = i + 1;
		}
	}
	return depth == 0;
}

/* Expands re into group-free regexes in a. Returns false for a form that cannot be expanded. */
static bool
regex_expand(struct compiler *c, const char *re, struct alternatives *a, unsigned depth)
{
	const char *branches[MAX_ALTERNATIVES];
	size_t count;

	if (depth > 16 || a->overflow) {
		return false;
	}
	if (!regex_branches(c, re, strlen(re), branches, &count, MAX_ALTERNATIVES)) {
		return false;
	}
	if (count > 1) {
		for (size_t i = 0; i < count; i++) {
			if (branches[i] == NULL || !regex_expand(c, branches[i], a, depth + 1)) {
				return false;
			}
		}
		return true;
	}
	// the first group, if any
	for (const char *p = re; *p != '\0'; p++) {
		if (*p == '\\' && p[1] != '\0') {
			p++;
			continue;
		}
		if (*p == '[') {
			const char *q = p + 1;

			if (*q == '^') {
				q++;
			}
			if (*q == ']') {
				q++;
			}
			while (*q != '\0' && *q != ']') {
				if (*q == '\\' && q[1] != '\0') {
					q++;
				}
				q++;
			}
			if (*q == '\0') {
				return false;
			}
			p = q;
			continue;
		}
		if (*p != '(') {
			continue;
		}
		const char *end = regex_group_end(p);
		const char *inner[MAX_ALTERNATIVES];
		size_t n;
		bool optional;
		const char *rest;

		if (end == NULL) {
			return false;
		}
		optional = end[1] == '?';
		if (end[1] == '*' || end[1] == '+' || end[1] == '{') {
			return false;
		}
		rest = end + 1 + (optional ? 1 : 0);
		if (!regex_branches(c, p + 1, (size_t)(end - p - 1), inner, &n, MAX_ALTERNATIVES)) {
			return false;
		}
		if (optional) {
			if (n == MAX_ALTERNATIVES) {
				return false;
			}
			inner[n++] = "";
		}
		for (size_t i = 0; i < n; i++) {
			char *joined;

			if (inner[i] == NULL ||
			    asprintf(&joined, "%.*s%s%s", (int)(p - re), re, inner[i], rest) < 0) {
				return false;
			}
			if (!regex_expand(c, keep_made(c, joined), a, depth + 1)) {
				return false;
			}
		}
		return true;
	}
	alt_add(a, SB_FILTER_REGEX, re, 0, !regex_supported(re));
	return !a->overflow;
}

static const struct {
	const char *name;
	uint32_t vtype;
} vnode_types[] = {
	/* xnu's enum vtype */
	{ "REGULAR-FILE", 1 }, { "DIRECTORY", 2 }, { "BLOCK-DEVICE", 3 }, { "CHARACTER-DEVICE", 4 },
	{ "SYMLINK", 5 }, { "SOCKET", 6 }, { "FIFO", 7 },
};

static void collect_alternatives(struct compiler *c, const struct node *f, uint32_t ops,
    struct alternatives *a, unsigned depth);

// the literal and subpath alternatives of one path, and the same resolved through symlinks
static void
alt_add_path(struct alternatives *a, struct compiler *c, uint8_t filter, const char *path)
{
	char resolved[PATH_MAX];
	const char *alias = private_alias(path);

	alt_add(a, filter, path, 0, false);
	if (alias != NULL) {
		alt_add(a, filter, alias, 0, false);
	}
	if (path[0] == '/' && realpath(path, resolved) != NULL && strcmp(resolved, path) != 0 &&
	    (alias == NULL || strcmp(resolved, alias) != 0)) {
		alt_add(a, filter, keep_made(c, strdup(resolved)), 0, false);
	}
}

static void
collect_alternatives(struct compiler *c, const struct node *f, uint32_t ops, struct alternatives *a, unsigned depth)
{
	const char *name;

	(void)ops;
	if (depth > MAX_DEPTH) {
		fail(c, f->line, "nesting too deep");
		return;
	}
	if (f->type == NODE_SYMBOL) {
		for (size_t i = c->binding_count; i-- > 0;) {
			if (strcmp(c->bindings[i].name, f->text) == 0 && c->bindings[i].value.kind == VALUE_FILTER) {
				collect_alternatives(c, c->bindings[i].value.node, ops, a, depth + 1);
				return;
			}
		}
	}
	if (f->type != NODE_LIST || f->count == 0 || f->items[0]->type != NODE_SYMBOL) {
		fail(c, f->line, "expected a filter");
		return;
	}
	name = f->items[0]->text;
	if (strcmp(name, "require-any") == 0) {
		for (size_t i = 1; i < f->count && !c->failed; i++) {
			collect_alternatives(c, f->items[i], ops, a, depth + 1);
		}
		return;
	}
	if (strcmp(name, "extension") == 0 || strcmp(name, "extension-class") == 0) {
		return; /* no extension is ever issued: matches nothing */
	}
	if (strcmp(name, "vnode-type") == 0) {
		for (size_t i = 1; i < f->count; i++) {
			size_t t = 0;

			if (f->items[i]->type != NODE_SYMBOL) {
				fail(c, f->items[i]->line, "vnode-type expects a type name");
				return;
			}
			while (t < sizeof(vnode_types) / sizeof(vnode_types[0]) &&
			    strcmp(vnode_types[t].name, f->items[i]->text) != 0) {
				t++;
			}
			if (t == sizeof(vnode_types) / sizeof(vnode_types[0])) {
				fail(c, f->items[i]->line, "unknown vnode type '%s'", f->items[i]->text);
				return;
			}
			alt_add(a, SB_FILTER_VNODE_TYPE, NULL, vnode_types[t].vtype, false);
		}
		return;
	}
	if (strcmp(name, "socket-domain") == 0 && ops == SB_OP_SYSTEM_SOCKET) {
		socket_domain_values(c, f, a);
		return;
	}
	if (strcmp(name, "fcntl-command") == 0 || strcmp(name, "ioctl-command") == 0) {
		uint8_t filter = name[0] == 'f' ? SB_FILTER_FCNTL_COMMAND : SB_FILTER_IOCTL_COMMAND;

		for (size_t i = 1; i < f->count && !c->failed; i++) {
			struct value v = eval(c, f->items[i]);

			if (c->failed) {
				return;
			}
			if (v.kind != VALUE_NUMBER || v.number < 0 || (unsigned long)v.number > UINT32_MAX) {
				fail(c, f->items[i]->line, "%s expects numbers", name);
				return;
			}
			alt_add(a, filter, NULL, (uint32_t)v.number, false);
		}
		return;
	}
	if (strcmp(name, "literal") == 0 || strcmp(name, "path-literal") == 0 || strcmp(name, "path") == 0 ||
	    strcmp(name, "subpath") == 0 || strcmp(name, "regex") == 0 || strcmp(name, "path-regex") == 0 ||
	    strcmp(name, "prefix") == 0 || strcmp(name, "path-prefix") == 0) {
		for (size_t i = 1; i < f->count && !c->failed; i++) {
			struct value v = eval(c, f->items[i]);

			if (c->failed) {
				return;
			}
			if (v.kind == VALUE_NONE) {
				continue; /* an unset parameter matches nothing */
			}
			if (v.kind != VALUE_STRING) {
				fail(c, f->items[i]->line, "%s expects a string", name);
				return;
			}
			if (name[0] == 'l' || strcmp(name, "path-literal") == 0 || strcmp(name, "path") == 0) {
				alt_add_path(a, c, SB_FILTER_LITERAL, v.string);
			} else if (name[0] == 's') {
				char *path = strdup(v.string);
				size_t length;

				if (path == NULL) {
					fail(c, f->line, "out of memory");
					return;
				}
				length = strlen(path);
				while (length > 1 && path[length - 1] == '/') {
					path[--length] = '\0';
				}
				alt_add_path(a, c, SB_FILTER_SUBPATH, keep_made(c, path));
			} else if (strstr(name, "prefix") != NULL) {
				const char *special = "\\^$.|?*+()[]{}";
				char *quoted = malloc(strlen(v.string) * 2 + 2), *d = quoted;

				if (quoted == NULL) {
					fail(c, f->line, "out of memory");
					return;
				}
				*d++ = '^';
				for (const char *q = v.string; *q; q++) {
					if (strchr(special, *q) != NULL) {
						*d++ = '\\';
					}
					*d++ = *q;
				}
				*d = '\0';
				alt_add(a, SB_FILTER_REGEX, keep_made(c, quoted), 0, false);
			} else if (!regex_expand(c, v.string, a, 0)) {
				alt_add(a, SB_FILTER_REGEX, v.string, 0, true);
			}
		}
		return;
	}
	// a filter the kernel does not check (socket domains, sysctl names), nested require-all and the like
	a->unknown = true;
}

static bool
socket_domain_values(struct compiler *c, const struct node *f, struct alternatives *a)
{
	if (f->count < 2) {
		fail(c, f->line, "socket-domain expects a domain");
		return false;
	}
	for (size_t i = 1; i < f->count && !c->failed; i++) {
		const struct node *item = f->items[i];
		size_t d = 0;

		if (item->type == NODE_SYMBOL) {
			while (d < sizeof(socket_domains) / sizeof(socket_domains[0]) &&
			    strcmp(socket_domains[d].name, item->text) != 0) {
				d++;
			}
			if (d < sizeof(socket_domains) / sizeof(socket_domains[0])) {
				alt_add(a, SB_FILTER_SOCKET_DOMAIN, NULL, socket_domains[d].domain, false);
				continue;
			}
		}
		struct value v = eval(c, item);

		if (c->failed) {
			return false;
		}
		if (v.kind != VALUE_NUMBER || v.number < 0 || v.number > 255) {
			fail(c, item->line, "socket-domain expects a domain number or AF_ name");
			return false;
		}
		alt_add(a, SB_FILTER_SOCKET_DOMAIN, NULL, (uint32_t)v.number, false);
	}
	if (a->overflow) {
		fail(c, f->line, "filter has too many alternatives");
	}
	return !c->failed;
}

/*
 * (require-all ...) and (require-not ...) in a strict profile: compiled into AND chains of
 * kernel rules, in disjunctive form. A part the kernel cannot check is resolved so the rule
 * never allows more and never denies less than the profile says, or the profile is refused.
 */
static void
compile_conjunction(struct compiler *c, const struct node *f, uint32_t ops, uint8_t action, unsigned depth)
{
	struct alternatives *pos[SB_MAX_CHAIN];
	struct atom neg[SB_MAX_CHAIN];
	size_t npos = 0, nneg = 0;
	bool allow = action == SB_ACTION_ALLOW;
	const struct node *const *parts = (const struct node *const *)&f->items[1];
	size_t nparts = f->count - 1;
	bool single_not = strcmp(f->items[0]->text, "require-not") == 0;

	if (single_not) {
		parts = &f;
		nparts = 1;
	}
	if ((ops & SB_OP_NETWORK_ALL) != 0) {
		if (!allow) {
			fail(c, f->line, "cannot enforce a network deny narrowed by %s", f->items[0]->text);
			return;
		}
		ops &= ~SB_OP_NETWORK_ALL;
	}
	if ((ops & SB_OP_SYSTEM_FCNTL) != 0) {
		if (!allow) {
			fail(c, f->line, "cannot enforce a system-fcntl deny narrowed by %s", f->items[0]->text);
			return;
		}
		ops &= ~SB_OP_SYSTEM_FCNTL;
	}
	if (ops == 0) {
		return;
	}
	for (size_t p = 0; p < nparts && !c->failed; p++) {
		const struct node *part = parts[p];
		bool negated = false;
		struct alternatives *a;

		if (part->type == NODE_LIST && part->count == 2 && part->items[0]->type == NODE_SYMBOL &&
		    strcmp(part->items[0]->text, "require-not") == 0) {
			negated = true;
			part = part->items[1];
		}
		a = calloc(1, sizeof(*a));
		if (a == NULL) {
			fail(c, f->line, "out of memory");
			break;
		}
		collect_alternatives(c, part, ops, a, depth + 1);
		if (c->failed) {
			free(a);
			break;
		}
		if (a->overflow) {
			fail(c, part->line, "filter has too many alternatives");
			free(a);
			break;
		}
		if (!negated) {
			/* a positive part: an unknown or unmatchable alternative can be dropped from an allow,
			 * and makes a deny's part always true, which only denies more */
			size_t kept = 0;

			if (a->unknown && !allow) {
				free(a);
				continue;
			}
			for (size_t i = 0; i < a->count; i++) {
				if (a->items[i].unsupported) {
					if (!allow) {
						fail(c, part->line, "unsupported regular expression \"%s\"", a->items[i].string);
						break;
					}
					continue;
				}
				a->items[kept++] = a->items[i];
			}
			a->count = kept;
			if (c->failed) {
				free(a);
				break;
			}
			if (a->count == 0) {
				free(a);
				goto out; /* never matches, nothing to emit */
			}
			if (npos == SB_MAX_CHAIN) {
				fail(c, f->line, "require-all too long");
				free(a);
				break;
			}
			pos[npos++] = a;
		} else {
			/* a negated part: an unknown alternative makes it maybe false, which an allow takes as
			 * false (drop the rule) and a deny as true (drop the part) */
			if (a->unknown) {
				free(a);
				if (allow) {
					goto out;
				}
				continue;
			}
			for (size_t i = 0; i < a->count && !c->failed; i++) {
				if (a->items[i].unsupported) {
					if (allow) {
						fail(c, part->line, "unsupported regular expression \"%s\" in require-not",
						    a->items[i].string);
					}
					continue;
				}
				if (nneg == SB_MAX_CHAIN) {
					fail(c, f->line, "require-all too long");
					break;
				}
				neg[nneg++] = a->items[i];
			}
			free(a);
		}
	}
	if (!c->failed) {
		size_t total = 1, index[SB_MAX_CHAIN] = { 0 };

		if (npos + nneg > SB_MAX_CHAIN) {
			fail(c, f->line, "require-all too long");
			goto out;
		}
		for (size_t i = 0; i < npos; i++) {
			total *= pos[i]->count;
			if (total > MAX_ALTERNATIVES) {
				fail(c, f->line, "require-all has too many alternatives");
				goto out;
			}
		}
		if (npos + nneg == 0) {
			emit_rule(c, f->line, ops, action, SB_FILTER_ANY, NULL);
			goto out;
		}
		for (size_t k = 0; k < total && !c->failed; k++) {
			size_t length = npos + nneg, at = 0;

			for (size_t i = 0; i < npos; i++, at++) {
				const struct atom *t = &pos[i]->items[index[i]];

				emit_rule_full(c, f->line, ops, action, t->filter, t->string, t->value,
				    at + 1 < length ? SB_RULE_AND : 0);
			}
			for (size_t i = 0; i < nneg; i++, at++) {
				emit_rule_full(c, f->line, ops, action, neg[i].filter, neg[i].string, neg[i].value,
				    SB_RULE_NOT | (at + 1 < length ? SB_RULE_AND : 0));
			}
			for (size_t i = npos; i-- > 0;) {
				if (++index[i] < pos[i]->count) {
					break;
				}
				index[i] = 0;
			}
		}
	}
out:
	for (size_t i = 0; i < npos; i++) {
		free(pos[i]);
	}
}

/* A plain filter in a strict profile, one that is not a conjunction: its alternatives, one rule each. */
static bool
compile_filter_strict(struct compiler *c, const struct node *f, uint32_t ops, uint8_t action, unsigned depth)
{
	const char *name = f->items[0]->text;
	bool allow = action == SB_ACTION_ALLOW;

	if (strcmp(name, "require-all") == 0 || strcmp(name, "require-not") == 0) {
		compile_conjunction(c, f, ops, action, depth);
		return true;
	}
	if (strcmp(name, "socket-domain") == 0 && (ops & SB_OP_SYSTEM_SOCKET) != 0) {
		struct alternatives *a;

		if (ops != SB_OP_SYSTEM_SOCKET && !allow) {
			fail(c, f->line, "cannot enforce a deny narrowed by (socket-domain ...) for these operations");
			return true;
		}
		a = calloc(1, sizeof(*a));
		if (a == NULL) {
			fail(c, f->line, "out of memory");
			return true;
		}
		if (socket_domain_values(c, f, a)) {
			for (size_t i = 0; i < a->count; i++) {
				emit_rule_full(c, f->line, SB_OP_SYSTEM_SOCKET, action, SB_FILTER_SOCKET_DOMAIN, NULL,
				    a->items[i].value, 0);
			}
		}
		free(a);
		return true;
	}
	// other filters do not narrow system-socket: an allow narrowed by one is dropped
	if ((ops & SB_OP_SYSTEM_SOCKET) != 0 && strcmp(name, "require-any") != 0 && lookup_function(c, name) == NULL) {
		if (!allow) {
			fail(c, f->line, "cannot enforce a system-socket deny narrowed by (%s ...)", name);
			return true;
		}
		ops &= ~SB_OP_SYSTEM_SOCKET;
		if (ops == 0) {
			return true;
		}
		compile_filter(c, f, ops, action, depth + 1);
		return true;
	}
	if (strcmp(name, "vnode-type") == 0 || strcmp(name, "fcntl-command") == 0 ||
	    strcmp(name, "ioctl-command") == 0 || strcmp(name, "regex") == 0 || strcmp(name, "path-regex") == 0) {
		struct alternatives *a;
		uint32_t usable = ops;

		if (strcmp(name, "regex") == 0 || strcmp(name, "path-regex") == 0) {
			if ((ops & SB_OP_SYSTEM_FCNTL) != 0 && !allow) {
				fail(c, f->line, "cannot enforce a system-fcntl deny by path");
				return true;
			}
			usable &= ~SB_OP_SYSTEM_FCNTL;
		} else if (name[0] == 'v') {
			usable &= SB_OP_FILE_ALL | SB_OP_PROCESS_EXEC | SB_OP_FILE_IOCTL;
		} else if (name[0] == 'f') {
			usable &= SB_OP_SYSTEM_FCNTL;
		} else {
			usable &= SB_OP_FILE_IOCTL;
		}
		if (usable != ops && !allow) {
			fail(c, f->line, "cannot enforce a deny narrowed by (%s ...) for these operations", name);
			return true;
		}
		a = calloc(1, sizeof(*a));
		if (a == NULL) {
			fail(c, f->line, "out of memory");
			return true;
		}
		collect_alternatives(c, f, usable, a, depth + 1);
		if (!c->failed && a->overflow) {
			fail(c, f->line, "filter has too many alternatives");
		}
		for (size_t i = 0; i < a->count && !c->failed; i++) {
			if (a->items[i].unsupported) {
				if (!allow) {
					fail(c, f->line, "unsupported regular expression \"%s\"", a->items[i].string);
				}
				continue;
			}
			// a path regex also matches socket paths under network ops, as the lenient compiler does
			emit_rule_full(c, f->line, usable, action, a->items[i].filter, a->items[i].string,
			    a->items[i].value, 0);
		}
		free(a);
		return true;
	}
	if ((ops & SB_OP_SYSTEM_FCNTL) != 0 && strcmp(name, "require-any") != 0 && strcmp(name, "extension") != 0 &&
	    strcmp(name, "extension-class") != 0 && lookup_function(c, name) == NULL) {
		if (!allow) {
			fail(c, f->line, "cannot enforce a system-fcntl deny narrowed by (%s ...)", name);
			return true;
		}
		ops &= ~SB_OP_SYSTEM_FCNTL;
		if (ops == 0) {
			return true;
		}
		compile_filter(c, f, ops, action, depth + 1);
		return true;
	}
	if (!allow && (ops & ~(SB_OP_SIGNAL | SB_OP_MACH_LOOKUP | SB_OP_IOKIT_OPEN)) != 0 &&
	    is_non_path_filter(name) && strcmp(name, "global-name") != 0 && strcmp(name, "local-name") != 0 &&
	    strcmp(name, "xpc-service-name") != 0 && strcmp(name, "xpc-service-name-regex") != 0 &&
	    strcmp(name, "target") != 0) {
		fail(c, f->line, "cannot enforce a deny narrowed by (%s ...)", name);
		return true;
	}
	return false;
}

static void
compile_filter(struct compiler *c, const struct node *f, uint32_t ops, uint8_t action, unsigned depth)
{
	const char *name;
	uint8_t filter;
	bool prefix = false;

	if (depth > MAX_DEPTH) {
		fail(c, f->line, "nesting too deep");
		return;
	}
	if (f->type == NODE_SYMBOL) {
		for (size_t i = c->binding_count; i-- > 0;) {
			if (strcmp(c->bindings[i].name, f->text) == 0 && c->bindings[i].value.kind == VALUE_FILTER) {
				compile_filter(c, c->bindings[i].value.node, ops, action, depth + 1);
				return;
			}
		}
	}
	if (f->type != NODE_LIST || f->count == 0 || f->items[0]->type != NODE_SYMBOL) {
		fail(c, f->line, "expected a filter");
		return;
	}
	name = f->items[0]->text;

	// Filtered default rules do not match signals or Mach service lookups.
	if ((ops & SB_OP_ALL) == SB_OP_ALL) {
		ops &= ~(SB_OP_SIGNAL | SB_OP_MACH_LOOKUP | SB_OP_IOKIT_OPEN);
	}
	if (c->strict && !(ops & (SB_OP_MACH_LOOKUP | SB_OP_MACH_REGISTER)) && compile_filter_strict(c, f, ops, action, depth)) {
		return;
	}
	if (strcmp(name, "require-any") == 0) {
		for (size_t i = 1; i < f->count && !c->failed; i++) {
			compile_filter(c, f->items[i], ops, action, depth + 1);
		}
		return;
	}
	if ((ops & SB_OP_IOKIT_OPEN) && strcmp(name, "iokit-connection") == 0) {
		if (f->count < 2) {
			fail(c, f->line, "iokit-connection expects a connection name");
			return;
		}
		for (size_t i = 1; i < f->count && !c->failed; i++) {
			struct value connection = eval(c, f->items[i]);

			if (connection.kind != VALUE_STRING || connection.string[0] == '\0') {
				fail(c, f->items[i]->line, "expected an IOKit connection name");
				return;
			}
			emit_rule(c, f->line, SB_OP_IOKIT_OPEN, action, SB_FILTER_IOKIT_CONNECTION, connection.string);
		}
		return;
	}
	// Other IOKit selectors refer to different subjects, such as user client classes.
	ops &= ~SB_OP_IOKIT_OPEN;
	if (ops & (SB_OP_MACH_LOOKUP | SB_OP_MACH_REGISTER)) {
		// global-name and local-name name a service for lookup and register alike, the XPC
		// service filters only lookups
		uint32_t mach_ops = ops & (SB_OP_MACH_LOOKUP | SB_OP_MACH_REGISTER);

		if (strcmp(name, "global-name") == 0) {
			filter = SB_FILTER_MACH_GLOBAL_NAME;
		} else if (strcmp(name, "local-name") == 0) {
			filter = SB_FILTER_MACH_LOCAL_NAME;
		} else if (strcmp(name, "xpc-service-name") == 0) {
			filter = SB_FILTER_XPC_SERVICE_NAME;
		} else if (strcmp(name, "xpc-service-name-regex") == 0) {
			filter = SB_FILTER_XPC_SERVICE_REGEX;
		} else if (strcmp(name, "xpc-service-name-prefix") == 0) {
			// an anchored regex of the quoted prefix, "" is every XPC service
			if (!(ops & SB_OP_MACH_LOOKUP)) {
				return;
			}
			for (size_t i = 1; i < f->count && !c->failed; i++) {
				struct value prefix = eval(c, f->items[i]);
				const char *special = "\\^$.|?*+()[]{}";
				char *quoted, *d;

				if (prefix.kind != VALUE_STRING) {
					fail(c, f->items[i]->line, "expected a Mach service name prefix");
					return;
				}
				quoted = d = malloc(strlen(prefix.string) * 2 + 2);
				if (quoted == NULL) {
					fail(c, f->line, "out of memory");
					return;
				}
				*d++ = '^';
				for (const char *q = prefix.string; *q; q++) {
					if (strchr(special, *q) != NULL) {
						*d++ = '\\';
					}
					*d++ = *q;
				}
				*d = '\0';
				emit_rule(c, f->line, SB_OP_MACH_LOOKUP, action, SB_FILTER_XPC_SERVICE_REGEX, keep_made(c, quoted));
			}
			return;
		} else if (!c->strict && (strcmp(name, "global-name-prefix") == 0 ||
	    strcmp(name, "global-name-regex") == 0 ||
	    strcmp(name, "local-name-prefix") == 0 ||
	    strcmp(name, "local-name-regex") == 0)) {
			return;
		} else if (compile_filter_function(c, f, ops, action, depth)) {
			return;
		} else {
			fail(c, f->line, "unsupported Mach lookup filter '%s'", name);
			return;
		}
		if (f->count < 2) {
			fail(c, f->line, "%s expects a service name", name);
			return;
		}
		for (size_t i = 1; i < f->count && !c->failed; i++) {
			struct value service = eval(c, f->items[i]);

			if (service.kind != VALUE_STRING || service.string[0] == '\0') {
				fail(c, f->items[i]->line, "expected a Mach service name");
				return;
			}
			if (filter == SB_FILTER_XPC_SERVICE_NAME || filter == SB_FILTER_XPC_SERVICE_REGEX) {
				emit_rule(c, f->line, ops & SB_OP_MACH_LOOKUP, action, filter, service.string);
			} else {
				emit_rule(c, f->line, mach_ops, action, filter, service.string);
				if (action == SB_ACTION_ALLOW && filter == SB_FILTER_MACH_GLOBAL_NAME &&
				    (strcmp(service.string, "com.apple.audio.audiohald") == 0 ||
				     strcmp(service.string, "com.apple.audio.coreaudiod") == 0 ||
				     strcmp(service.string, "com.apple.audio.AudioSession") == 0)) {
					emit_rule(c, f->line, ops & SB_OP_MACH_LOOKUP, action, SB_FILTER_MACH_GLOBAL_NAME,
					    "org.puredarwin.audio.coreaudiod");
				}
			}
		}
		return;
	}
	if (strcmp(name, "target") == 0 && (ops & SB_OP_SIGNAL) != 0) {
		if (f->count != 2 || f->items[1]->type != NODE_SYMBOL) {
			fail(c, f->line, "signal target expects self or same-sandbox");
			return;
		}
		const char *target = f->items[1]->text;
		if (strcmp(target, "self") == 0) {
			filter = SB_FILTER_SIGNAL_SELF;
		} else if (strcmp(target, "same-sandbox") == 0) {
			filter = SB_FILTER_SIGNAL_SAME_SANDBOX;
		} else {
			fail(c, f->line, "unsupported signal target '%s'", target);
			return;
		}
		emit_rule(c, f->line, SB_OP_SIGNAL, action, filter, NULL);
		return;
	}
	if ((ops & SB_OP_SIGNAL) != 0) {
		fail(c, f->line, "unsupported signal filter '%s'", name);
		return;
	}
	// no sandbox extension is ever issued here, so a filter that needs one matches nothing
	if (strcmp(name, "extension") == 0 || strcmp(name, "extension-class") == 0) {
		return;
	}
	if (strcmp(name, "require-all") == 0) {
		// a rule holds one filter: the filters this sandbox does not enforce (socket domains, mach names and the
		// like) narrow nothing it checks, so the one filter it does enforce stands for all of them
		const struct node *checked = NULL;
		size_t checked_count = 0;

		for (size_t i = 1; i < f->count; i++) {
			const struct node *part = f->items[i];

			if (part->type == NODE_LIST && part->count > 0 && part->items[0]->type == NODE_SYMBOL &&
			    (strcmp(part->items[0]->text, "extension") == 0 ||
			     strcmp(part->items[0]->text, "extension-class") == 0)) {
				return;
			}
			if (part->type == NODE_LIST && part->count > 0 && part->items[0]->type == NODE_SYMBOL &&
			    is_non_path_filter(part->items[0]->text)) {
				continue;
			}
			// nor does the negation of one, (require-not (vnode-type SYMLINK)) narrows nothing either
			if (part->type == NODE_LIST && part->count == 2 && part->items[0]->type == NODE_SYMBOL &&
			    strcmp(part->items[0]->text, "require-not") == 0 && part->items[1]->type == NODE_LIST &&
			    part->items[1]->count > 0 && part->items[1]->items[0]->type == NODE_SYMBOL &&
			    is_non_path_filter(part->items[1]->items[0]->text)) {
				continue;
			}
			checked = part;
			checked_count++;
		}
		if (checked_count == 0) {
			return;
		}
		if (checked_count == 1) {
			compile_filter(c, checked, ops, action, depth + 1);
		} else {
			fail(c, f->line, "require-all with several enforced filters is not supported");
		}
		return;
	}
	// (to ...) and (from ...) are the long names of remote and local, Homebrew writes (to unix-socket)
	if (strcmp(name, "remote") == 0 || strcmp(name, "local") == 0 || strcmp(name, "to") == 0 ||
	    strcmp(name, "from") == 0) {
		compile_address(c, f, ops & SB_OP_NETWORK_ALL, action);
		return;
	}
	if (strncmp(name, "syscall-group-", 14) == 0) {
		return;
	}
	if (is_non_path_filter(name)) {
		// these name mach services, preference domains and the like, so no file or network check matches them
		if (f->count < 2) {
			fail(c, f->line, "%s expects an argument", name);
		}
		return;
	}
	if (strcmp(name, "literal") == 0 || strcmp(name, "path-literal") == 0 || strcmp(name, "path") == 0) {
		filter = SB_FILTER_LITERAL;
	} else if (strcmp(name, "prefix") == 0 || strcmp(name, "path-prefix") == 0) {
		// any path that starts with the string, no directory boundary: an anchored regex of it
		filter = SB_FILTER_REGEX;
		prefix = true;
	} else if (strcmp(name, "subpath") == 0) {
		filter = SB_FILTER_SUBPATH;
	} else if (strcmp(name, "regex") == 0 || strcmp(name, "path-regex") == 0) {
		filter = SB_FILTER_REGEX;
	} else if (compile_filter_function(c, f, ops, action, depth)) {
		return;
	} else {
		fail(c, f->line, "unsupported filter '%s'", name);
		return;
	}

	for (size_t i = 1; i < f->count; i++) {
		struct value v = eval(c, f->items[i]);

		if (c->failed) {
			return;
		}
		if (v.kind == VALUE_NONE) {
			/* An unset parameter matches nothing. */
			continue;
		}
		if (v.kind != VALUE_STRING) {
			fail(c, f->items[i]->line, "%s expects a string", name);
			return;
		}
		if (prefix) {
			const char *special = "\\^$.|?*+()[]{}";
			char *quoted = malloc(strlen(v.string) * 2 + 2), *d = quoted;

			if (quoted == NULL) {
				fail(c, f->line, "out of memory");
				return;
			}
			*d++ = '^';
			for (const char *q = v.string; *q; q++) {
				if (strchr(special, *q) != NULL) {
					*d++ = '\\';
				}
				*d++ = *q;
			}
			*d = '\0';
			v.string = keep_made(c, quoted);
		}
		if (filter == SB_FILTER_REGEX && ops != 0 && !regex_supported(v.string)) {
			// an allow the kernel cannot match is left out, which only denies more. A deny cannot be, it would allow more
			if (action == SB_ACTION_ALLOW) {
				continue;
			}
			fail(c, f->items[i]->line, "unsupported regular expression \"%s\"", v.string);
			return;
		}
		if (filter == SB_FILTER_SUBPATH) {
			char *path = strdup(v.string);
			size_t length;

			if (path == NULL) {
				fail(c, f->line, "out of memory");
				return;
			}
			length = strlen(path);
			while (length > 1 && path[length - 1] == '/') {
				path[--length] = '\0';
			}
			emit_path_rule(c, f->line, ops, action, filter, path);
			free(path);
		} else if (filter == SB_FILTER_LITERAL) {
			uint32_t network = ops & SB_OP_NETWORK_ALL;

			if (network != 0) {
				emit_path_rule(c, f->line, network, action, SB_FILTER_UNIX_LITERAL, v.string);
			}
			emit_path_rule(c, f->line, ops & ~SB_OP_NETWORK_ALL, action, filter, v.string);
		} else {
			emit_rule(c, f->line, ops, action, filter, v.string);
		}
	}
}

static bool
lookup_operation(const char *name, uint32_t *ops)
{
	for (size_t i = 0; i < sizeof(operations) / sizeof(operations[0]); i++) {
		if (strcmp(operations[i].name, name) == 0) {
			*ops = operations[i].ops;
			return true;
		}
	}
	for (size_t i = 0; i < sizeof(unenforced_prefixes) / sizeof(unenforced_prefixes[0]); i++) {
		if (strncmp(name, unenforced_prefixes[i], strlen(unenforced_prefixes[i])) == 0) {
			*ops = 0;
			return true;
		}
	}
	return false;
}

// an operation named in a rule: its own name, or a variable bound to an operation, as a function's parameter is
static bool
lookup_operation_strict(struct compiler *c, const char *name, uint32_t *ops)
{
	if (c->strict) {
		for (size_t i = 0; i < sizeof(strict_operations) / sizeof(strict_operations[0]); i++) {
			if (strcmp(strict_operations[i].name, name) == 0) {
				*ops = strict_operations[i].ops;
				return true;
			}
		}
	}
	return lookup_operation(name, ops);
}

static bool
resolve_operation(struct compiler *c, const char *name, uint32_t *ops)
{
	if (lookup_operation_strict(c, name, ops)) {
		return true;
	}
	for (size_t i = c->binding_count; i-- > 0;) {
		if (strcmp(c->bindings[i].name, name) == 0) {
			return c->bindings[i].value.kind == VALUE_OPERATION &&
			    lookup_operation_strict(c, c->bindings[i].value.string, ops);
		}
	}
	return false;
}


/* The window server on macOS is a Mach service, here it is the compositor's Wayland socket. A profile that lets a
 * process look up the window server (Chrome's GPU and renderer helpers) lets it connect to that socket, which the
 * same profile's network rules would otherwise deny. Mach names are not enforced here, the socket is. */
static void
allow_window_server_socket(struct compiler *c, const struct node *f)
{
	static const char *const services[] = { "com.apple.windowserver.active", "com.apple.CARenderServer" };
	const char *runtime = getenv("XDG_RUNTIME_DIR"), *display = getenv("WAYLAND_DISPLAY");
	char path[512];
	bool named = false;

	if (f->type != NODE_LIST || f->count < 2 || f->items[0]->type != NODE_SYMBOL ||
	    strcmp(f->items[0]->text, "global-name") != 0 || f->items[1]->type != NODE_STRING) {
		return;
	}
	for (size_t i = 0; i < sizeof(services) / sizeof(services[0]); i++) {
		named |= strcmp(f->items[1]->text, services[i]) == 0;
	}
	if (!named) {
		return;
	}
	if (display == NULL) {
		display = "wayland-0";
	}
	if (display[0] == '/') {
		snprintf(path, sizeof(path), "%s", display);
	} else if (runtime != NULL) {
		snprintf(path, sizeof(path), "%s/%s", runtime, display);
	} else {
		return;
	}
	c->window_server_socket = keep_made(c, strdup(path));
	c->window_server_line = f->line;
}

/*
 * Operations a strict profile may deny without the kernel enforcing them, because PD has no way to do them:
 * there is no Apple Events transport and no LaunchServices open path, so nothing can send an event or open a
 * document through one. Homebrew's sandbox denies both. Every other unenforced operation stays refused.
 */
static bool
deny_is_noop(const char *name)
{
	return strcmp(name, "lsopen") == 0 || strcmp(name, "appleevent-send") == 0;
}

/* An iokit-connection or iokit-user-client-class filter naming the GPU, at any depth of a rule's filters. */
static bool
names_gpu(const struct node *n, bool in_iokit)
{
	if (n->type == NODE_STRING) {
		return in_iokit && (strcmp(n->text, "IOAccelerator") == 0 || strcmp(n->text, "IOAccelerationUserClient") == 0 ||
		    strcmp(n->text, "AGXDeviceUserClient") == 0 || strcmp(n->text, "AppleParavirtDeviceUserClient") == 0);
	}
	if (n->type != NODE_LIST || n->count == 0) {
		return false;
	}
	if (n->items[0]->type == NODE_SYMBOL) {
		in_iokit = strcmp(n->items[0]->text, "iokit-connection") == 0 ||
		    strcmp(n->items[0]->text, "iokit-user-client-class") == 0;
	}
	for (size_t i = 1; i < n->count; i++) {
		if (names_gpu(n->items[i], in_iokit)) {
			return true;
		}
	}
	return false;
}

static void
compile_rule(struct compiler *c, const struct node *form, uint8_t action)
{
	uint32_t ops = 0;
	bool had_operation = false, had_filter = false, mach_lookup = false;
	size_t i = 1;

	for (; i < form->count && form->items[i]->type == NODE_SYMBOL; i++) {
		uint32_t bits;
		bool bound_filter = false;

		// a name bound to a filter ends the operations, the filters start there
		for (size_t b = c->binding_count; b-- > 0;) {
			if (strcmp(c->bindings[b].name, form->items[i]->text) == 0) {
				bound_filter = c->bindings[b].value.kind == VALUE_FILTER;
				break;
			}
		}
		if (bound_filter) {
			break;
		}
		if (!resolve_operation(c, form->items[i]->text, &bits)) {
			fail(c, form->items[i]->line, "unknown operation '%s'", form->items[i]->text);
			return;
		}
		// an unenforced operation is always allowed: an allow for it changes nothing, a deny would be a lie,
		// except where nothing here can do the operation, so the deny is true without being enforced
		if (c->strict && action == SB_ACTION_DENY && (bits & ~SB_OP_IOKIT_OPEN) == 0 &&
		    !deny_is_noop(form->items[i]->text)) {
			fail(c, form->items[i]->line, "cannot enforce a deny of '%s'", form->items[i]->text);
			return;
		}
		// what Mesa needs for the GPU follows the profile's intent, whether or not the kernel checks iokit-open
		if (action == SB_ACTION_ALLOW && (strcmp(form->items[i]->text, "iokit-open") == 0 ||
		    strcmp(form->items[i]->text, "iokit-open-user-client") == 0)) {
			for (size_t f = 1; f < form->count; f++) {
				c->gpu |= names_gpu(form->items[f], false);
			}
		}
		if (!c->supports_iokit_open)
			bits &= ~SB_OP_IOKIT_OPEN;
		if (bits == SB_OP_IOKIT_OPEN)
			c->has_iokit_open = true;
		if (bits == SB_OP_SIGNAL) {
			c->has_signal = true;
		} else if (bits == SB_OP_MACH_LOOKUP) {
			c->has_mach_lookup = true;
		}
		ops |= bits;
		had_operation = true;
		if (strncmp(form->items[i]->text, "mach-lookup", 11) == 0 || strcmp(form->items[i]->text, "mach*") == 0) {
			mach_lookup = true;
		}
	}
	if (!had_operation) {
		fail(c, form->line, "%s needs an operation", form->items[0]->text);
		return;
	}

	// rules for unenforced operations still have their filters checked, then emit nothing

	// ioctl and fcntl rules stand alone in a strict profile, the kernel keeps their default apart
	uint32_t groups[2] = { ops & ~SB_OP_EXPLICIT_ONLY, ops & SB_OP_EXPLICIT_ONLY };
	size_t first = i;

	for (size_t g = 0; g < 2 && !c->failed; g++) {
		if (g == 1 && groups[1] == 0) {
			break;
		}
		if (g == 0 && groups[0] == 0 && groups[1] != 0) {
			continue;
		}
		had_filter = false;
		for (i = first; i < form->count && !c->failed; i++) {
			const struct node *f = form->items[i];

			if (f->type == NODE_LIST && f->count > 0 && f->items[0]->type == NODE_SYMBOL &&
			    strcmp(f->items[0]->text, "with") == 0) {
				continue;
			}
			had_filter = true;
			if (g == 0 && mach_lookup && action == SB_ACTION_ALLOW) {
				allow_window_server_socket(c, f);
			}
			compile_filter(c, f, groups[g], action, 0);
		}
		if (!had_filter) {
			emit_rule(c, form->line, groups[g], action, SB_FILTER_ANY, NULL);
		}
	}
}

static void compile_form(struct compiler *c, const struct node *form, unsigned depth);
static void compile_source(struct compiler *c, const char *source, const char *file, unsigned depth);

static bool
push_binding(struct compiler *c, int line, const char *name, struct value v)
{
	if (c->binding_count == c->binding_capacity) {
		size_t capacity = c->binding_capacity ? c->binding_capacity * 2 : 8;
		struct binding *bindings = realloc(c->bindings, capacity * sizeof(*bindings));

		if (bindings == NULL) {
			fail(c, line, "out of memory");
			return false;
		}
		c->bindings = bindings;
		c->binding_capacity = capacity;
	}
	c->bindings[c->binding_count].name = name;
	c->bindings[c->binding_count].value = v;
	c->binding_count++;
	return true;
}

static void
define_function(struct compiler *c, const struct node *form)
{
	const struct node *signature = form->items[1];

	for (size_t i = 0; i < signature->count; i++) {
		if (signature->items[i]->type != NODE_SYMBOL) {
			fail(c, form->line, "define expects symbol names");
			return;
		}
	}
	if (c->function_count == c->function_capacity) {
		size_t capacity = c->function_capacity ? c->function_capacity * 2 : 8;
		struct function *functions = realloc(c->functions, capacity * sizeof(*functions));

		if (functions == NULL) {
			fail(c, form->line, "out of memory");
			return;
		}
		c->functions = functions;
		c->function_capacity = capacity;
	}
	c->functions[c->function_count].name = signature->items[0]->text;
	c->functions[c->function_count].form = form;
	c->function_count++;
}

static const struct function *
lookup_function(struct compiler *c, const char *name)
{
	for (size_t i = c->function_count; i-- > 0;) {
		if (strcmp(c->functions[i].name, name) == 0) {
			return &c->functions[i];
		}
	}
	return NULL;
}

// arguments are bound by value for the body, which is compiled as a sequence of forms
static void
call_function(struct compiler *c, const struct function *fn, const struct node *form, unsigned depth)
{
	const struct node *signature = fn->form->items[1];
	size_t saved = c->binding_count;

	if (form->count != signature->count) {
		fail(c, form->line, "%s expects %zu arguments", fn->name, signature->count - 1);
		return;
	}
	for (size_t i = 1; i < form->count && !c->failed; i++) {
		struct value v = eval(c, form->items[i]);

		if (!c->failed) {
			push_binding(c, form->line, signature->items[i]->text, v);
		}
	}
	for (size_t i = 2; i < fn->form->count && !c->failed; i++) {
		compile_form(c, fn->form->items[i], depth + 1);
	}
	c->binding_count = saved;
}

char *
sbpl_read_file(const char *path)
{
	size_t limit = SB_PROFILE_MAX_SIZE;
	char *buffer = NULL;
	size_t length = 0, capacity = 0;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0) {
		return NULL;
	}
	for (;;) {
		ssize_t n;

		if (length + 1 >= capacity) {
			size_t grown = capacity ? capacity * 2 : 4096;
			char *p;

			if (grown > limit + 1) {
				grown = limit + 1;
			}
			if (grown <= length + 1) {
				errno = EFBIG;
				goto fail;
			}
			p = realloc(buffer, grown);
			if (p == NULL) {
				goto fail;
			}
			buffer = p;
			capacity = grown;
		}
		n = read(fd, buffer + length, capacity - length - 1);
		if (n < 0 && errno == EINTR) {
			continue;
		}
		if (n < 0) {
			goto fail;
		}
		if (n == 0) {
			break;
		}
		length += (size_t)n;
	}
	close(fd);
	buffer[length] = '\0';
	return buffer;
fail:
	close(fd);
	free(buffer);
	return NULL;
}

static void
import_profile(struct compiler *c, const struct node *form, unsigned depth)
{
	struct value name;
	char *path = NULL;
	char *source;

	if (form->count != 2) {
		fail(c, form->line, "import expects a file name");
		return;
	}
	name = eval(c, form->items[1]);
	if (c->failed) {
		return;
	}
	if (name.kind != VALUE_STRING || name.string[0] == '\0') {
		fail(c, form->line, "import expects a file name");
		return;
	}
	if (c->import_depth >= MAX_IMPORT_DEPTH) {
		fail(c, form->line, "imports nested too deeply");
		return;
	}
	if (name.string[0] == '/') {
		path = strdup(name.string);
	} else if (strstr(name.string, "..") != NULL) {
		fail(c, form->line, "import name \"%s\" leaves the profile directory", name.string);
		return;
	} else if (asprintf(&path, "%s/%s", c->import_dir ? c->import_dir : SBPL_PROFILE_DIR,
	    name.string) < 0) {
		path = NULL;
	}
	if (path == NULL) {
		fail(c, form->line, "out of memory");
		return;
	}
	source = sbpl_read_file(path);
	if (source == NULL) {
		fail(c, form->line, "cannot import %s: %s", path, strerror(errno));
		free(path);
		return;
	}
	c->import_depth++;
	compile_source(c, source, path, depth + 1);
	c->import_depth--;
	free(source);
	free(path);
}

static void
compile_form(struct compiler *c, const struct node *form, unsigned depth)
{
	const char *head;

	if (c->failed) {
		return;
	}
	if (depth > MAX_DEPTH) {
		fail(c, form->line, "nesting too deep");
		return;
	}
	// a value in statement position, as the #t a function body returns, does nothing
	if (form->type != NODE_LIST) {
		return;
	}
	if (form->count == 0 || form->items[0]->type != NODE_SYMBOL) {
		fail(c, form->line, "expected a form");
		return;
	}
	head = form->items[0]->text;

	if (strcmp(head, "version") == 0 || strcmp(head, "debug") == 0 || strcmp(head, "trace") == 0 ||
	    strcmp(head, "disable-syscall-inference") == 0) {
		return;
	}
	if (strcmp(head, "allow") == 0) {
		compile_rule(c, form, SB_ACTION_ALLOW);
		return;
	}
	if (strcmp(head, "deny") == 0) {
		compile_rule(c, form, SB_ACTION_DENY);
		return;
	}
	if (strcmp(head, "import") == 0) {
		import_profile(c, form, depth);
		return;
	}
	if (strcmp(head, "define") == 0 && form->count >= 2 && form->items[1]->type == NODE_LIST &&
	    form->items[1]->count > 0) {
		define_function(c, form);
		return;
	}
	if (strcmp(head, "define") == 0) {
		struct value v;

		if (form->count != 3 || form->items[1]->type != NODE_SYMBOL) {
			fail(c, form->line, "define expects a name and a value");
			return;
		}
		v = eval(c, form->items[2]);
		if (c->failed) {
			return;
		}
		push_binding(c, form->line, form->items[1]->text, v);
		return;
	}
	if (strcmp(head, "if") == 0) {
		struct value v;

		if (form->count != 3 && form->count != 4) {
			fail(c, form->line, "if expects a condition and one or two branches");
			return;
		}
		v = eval(c, form->items[1]);
		if (c->failed) {
			return;
		}
		if (truthy(v)) {
			compile_form(c, form->items[2], depth + 1);
		} else if (form->count == 4) {
			compile_form(c, form->items[3], depth + 1);
		}
		return;
	}
	if ((strcmp(head, "when") == 0 || strcmp(head, "unless") == 0) && form->count >= 2) {
		struct value v = eval(c, form->items[1]);

		if (c->failed || truthy(v) != (head[0] == 'w')) {
			return;
		}
		for (size_t i = 2; i < form->count; i++) {
			compile_form(c, form->items[i], depth + 1);
		}
		return;
	}
	if (strcmp(head, "let") == 0 && form->count >= 4 && form->items[1]->type == NODE_SYMBOL) {
		struct value ignored;

		named_let(c, form, true, depth, &ignored);
		return;
	}
	// (let ((name value)...) forms...): the names bound while the forms compile
	if (strcmp(head, "let") == 0 && form->count >= 3 && form->items[1]->type == NODE_LIST) {
		const struct node *bindings = form->items[1];
		size_t saved = c->binding_count;
		struct value values[32];

		if (bindings->count > 32) {
			fail(c, form->line, "let binds too many names");
			return;
		}
		for (size_t i = 0; i < bindings->count && !c->failed; i++) {
			const struct node *pair = bindings->items[i];

			if (pair->type != NODE_LIST || pair->count != 2 || pair->items[0]->type != NODE_SYMBOL) {
				fail(c, pair->line, "let expects (name value) pairs");
				return;
			}
			values[i] = eval(c, pair->items[1]);
		}
		for (size_t i = 0; i < bindings->count && !c->failed; i++) {
			push_binding(c, form->line, bindings->items[i]->items[0]->text, values[i]);
		}
		for (size_t i = 2; i < form->count && !c->failed; i++) {
			compile_form(c, form->items[i], depth + 1);
		}
		c->binding_count = saved;
		return;
	}
	if (strcmp(head, "begin") == 0) {
		for (size_t i = 1; i < form->count; i++) {
			compile_form(c, form->items[i], depth + 1);
		}
		return;
	}
	// (with-filter FILTER rules...): FILTER is added to each rule, one this sandbox does not enforce adds nothing
	if (strcmp(head, "with-filter") == 0 && form->count >= 2) {
		const struct node *f = form->items[1];

		if (c->strict) {
			fail(c, form->line, "with-filter cannot be enforced");
			return;
		}
		if (f->type != NODE_LIST || f->count == 0 || f->items[0]->type != NODE_SYMBOL ||
		    !is_non_path_filter(f->items[0]->text)) {
			fail(c, form->line, "with-filter over a filter this sandbox enforces is not supported");
			return;
		}
		for (size_t i = 2; i < form->count; i++) {
			compile_form(c, form->items[i], depth + 1);
		}
		return;
	}
	if (lookup_function(c, head) != NULL) {
		call_function(c, lookup_function(c, head), form, depth);
		return;
	}
	// an expression in statement position runs for what it does, as an if or a function call in a function body
	if (!is_statement_head(head)) {
		(void)eval(c, form);
		return;
	}
	fail(c, form->line, "unsupported form '%s'", head);
}

static bool
is_statement_head(const char *name)
{
	static const char *const heads[] = { "allow", "deny", "begin", "define", "import", "version", "debug", "trace",
	    "when", "unless", "with-filter" };

	for (size_t i = 0; i < sizeof(heads) / sizeof(heads[0]); i++) {
		if (strcmp(heads[i], name) == 0) {
			return true;
		}
	}
	return false;
}

static bool
is_filter_head(const char *name)
{
	static const char *const heads[] = { "literal", "path", "path-literal", "subpath", "regex", "path-regex", "prefix",
	    "path-prefix", "require-any", "require-all", "extension", "extension-class", "remote", "local", "to", "from" };

	for (size_t i = 0; i < sizeof(heads) / sizeof(heads[0]); i++) {
		if (strcmp(heads[i], name) == 0) {
			return true;
		}
	}
	return is_non_path_filter(name);
}

// (let name ((var init)...) body...): name becomes a function of the vars for the body, called once with the inits.
// The body recurses through it, (loop (+ i 1)), up to the nesting limit
static bool
named_let(struct compiler *c, const struct node *n, bool statement, unsigned depth, struct value *out)
{
	const struct node *bindings = n->items[2];
	struct node *define, *signature, *name;
	size_t saved = c->binding_count;

	out->kind = VALUE_NONE;
	if (bindings->type != NODE_LIST) {
		fail(c, n->line, "let expects (name value) pairs");
		return false;
	}
	// the function form, (define (name vars...) body...), shares the body nodes with the let it came from.
	// It stays defined after the let and is not freed: a few nodes per named let per compile
	define = node_new(c, NODE_LIST);
	signature = node_new(c, NODE_LIST);
	name = node_new(c, NODE_SYMBOL);
	if (define == NULL || signature == NULL || name == NULL) {
		return false;
	}
	name->text = n->items[1]->text;
	signature->items = calloc(bindings->count + 1, sizeof(struct node *));
	define->items = calloc(n->count - 1, sizeof(struct node *));
	if (signature->items == NULL || define->items == NULL) {
		fail(c, n->line, "out of memory");
		return false;
	}
	signature->items[signature->count++] = name;
	for (size_t i = 0; i < bindings->count; i++) {
		const struct node *pair = bindings->items[i];

		if (pair->type != NODE_LIST || pair->count != 2 || pair->items[0]->type != NODE_SYMBOL) {
			fail(c, pair->line, "let expects (name value) pairs");
			return false;
		}
		signature->items[signature->count++] = pair->items[0];
	}
	define->items[define->count++] = n->items[0];
	define->items[define->count++] = signature;
	for (size_t i = 3; i < n->count; i++) {
		define->items[define->count++] = n->items[i];
	}
	define_function(c, define);
	if (c->failed) {
		return false;
	}
	// the first pass: the inits bound, the body run as statements or for its value
	for (size_t i = 0; i < bindings->count && !c->failed; i++) {
		struct value v = eval(c, bindings->items[i]->items[1]);

		if (!c->failed) {
			push_binding(c, n->line, bindings->items[i]->items[0]->text, v);
		}
	}
	for (size_t i = 3; i < n->count && !c->failed; i++) {
		if (statement) {
			compile_form(c, n->items[i], depth + 1);
		} else {
			*out = eval(c, n->items[i]);
		}
	}
	c->binding_count = saved;
	return !c->failed;
}

// parses and compiles one profile text, keeping its nodes alive until sbpl_compile returns
static void
compile_source(struct compiler *c, const char *source, const char *file, unsigned depth)
{
	const char *saved_source = c->source, *saved_file = c->file;
	size_t saved_pos = c->pos;
	int saved_line = c->line;
	struct node *root;

	if (c->import_count == c->import_capacity) {
		size_t capacity = c->import_capacity ? c->import_capacity * 2 : 4;
		struct node **imports = realloc(c->imports, capacity * sizeof(*imports));

		if (imports == NULL) {
			fail(c, c->line, "out of memory");
			return;
		}
		c->imports = imports;
		c->import_capacity = capacity;
	}
	c->source = source;
	c->file = file;
	c->pos = 0;
	c->line = 1;
	root = node_new(c, NODE_LIST);
	if (root != NULL) {
		c->imports[c->import_count++] = root;
		for (;;) {
			struct node *n;

			skip_space(c);
			if (source[c->pos] == '\0') {
				break;
			}
			n = parse_node(c, 0);
			if (n == NULL || !node_append(c, root, n)) {
				break;
			}
		}
		for (size_t i = 0; i < root->count && !c->failed; i++) {
			compile_form(c, root->items[i], depth);
		}
	}
	// the strings of parsed nodes are copies, so the source buffer may go away now
	c->source = saved_source;
	c->file = saved_file;
	c->pos = saved_pos;
	c->line = saved_line;
}

int
sbpl_compile(const char *source, const char *const parameters[], const char *import_dir,
    void **profile, size_t *size, char **error)
{
	return sbpl_compile_flags(source, parameters, import_dir, 0, profile, size, error);
}

/*
 * A rule with no filter sets what an operation does when no filtered rule matches, so it holds wherever it stands:
 * Homebrew's profiles allow some paths, then end with (deny file-write*) and (allow default), and the paths stay
 * allowed. Rules are checked in order and the last match wins, so the unfiltered ones go first, the default
 * (allow default, deny default) before those that name operations, each group in the order it was written.
 * Rules with flags are links of a chain and keep their place.
 */
static void
layer_rules(struct compiler *c)
{
	struct sb_rule *sorted;
	size_t n = 0;

	if (c->rule_count < 2 || (sorted = malloc(c->rule_count * sizeof(*sorted))) == NULL) {
		return; /* stays in the order written, the way it always compiled */
	}
	for (int pass = 0; pass < 3; pass++) {
		for (size_t i = 0; i < c->rule_count; i++) {
			const struct sb_rule *r = &c->rules[i];
			bool unfiltered = r->filter == SB_FILTER_ANY && r->flags == 0;
			bool is_default = unfiltered && (r->ops & SB_OP_ALL) == SB_OP_ALL;
			int group = is_default ? 0 : unfiltered ? 1 : 2;

			if (group == pass) {
				sorted[n++] = *r;
			}
		}
	}
	memcpy(c->rules, sorted, n * sizeof(*sorted));
	free(sorted);
}

/*
 * What PureDarwin's own frameworks read inside any sandbox, appended after the profile. Read only, but
 * for the iosurfaced lookup below.
 * CoreText reads fontconfig's configuration and caches itself, where macOS asks a font daemon: without
 * them fontconfig falls back to a broken built-in config and rescans every font. Metal reads mslc's
 * version and headers and the airjitd code cache. The user's font cache is the one the apps outside the
 * sandbox write at login.
 *
 * A profile that lets the process open the GPU on macOS (an IOAccelerator connection, which Firefox's
 * and Chrome's GPU processes have) also gets what Mesa needs for it: the Vulkan and DRI drivers' files
 * and the DRM render nodes, opened read-write for their ioctls, and /dev/null, the node the virtio-gpu
 * Venus shim hands Mesa. Without them Mesa and airjitd fall back to llvmpipe. Card nodes (mode setting)
 * stay closed.
 */
static void
compile_system_rules(struct compiler *c)
{
	static const char rules[] =
	    "(allow file-read-metadata (literal \"/etc\") (literal \"/private/etc\") (literal \"/var/cache\")"
	    " (literal \"/private/var/cache\") (literal \"/System/Library\") (literal \"/Library\") (literal \"/share\")"
	    " (literal \"/usr\") (literal \"/usr/share\") (literal \"/private/var/db\"))"
	    "(allow file-read* (subpath \"/etc/fonts\") (subpath \"/private/etc/fonts\")"
	    " (subpath \"/var/cache/fontconfig\") (subpath \"/private/var/cache/fontconfig\")"
	    " (subpath \"/System/Library/Fonts\") (subpath \"/Library/Fonts\") (subpath \"/usr/share/fonts\")"
	    // fonts.conf includes conf.d, whose links lead to /share/fontconfig/conf.avail
	    " (subpath \"/share/fontconfig\") (subpath \"/share/fonts\") (subpath \"/usr/share/fontconfig\")"
	    " (subpath \"/lib\") (subpath \"/usr/share/mslc\") (subpath \"/private/var/db/airjitd\"))";
	static const char gpu[] =
	    "(allow file-read-metadata (literal \"/dev\"))"
	    "(allow file-read* (subpath \"/dev/dri\") (subpath \"/usr/share/vulkan\") (subpath \"/usr/lib/vulkan\")"
	    " (subpath \"/etc/vulkan\") (subpath \"/usr/share/drirc.d\") (subpath \"/usr/lib/dri\"))"
	    "(allow file-write-data (regex #\"^/dev/dri/renderD[0-9]+$\"))"
	    // libdrm-virtgpu's Venus device node: Mesa opens it and the shim knows the fd, without it Venus finds no GPU
	    "(allow file-read* file-write-data (literal \"/dev/null\"))";
	// the store layout reaches the system's files through links into /nix/store by way of /run/current-system,
	// and resolving a path reads every link on the way: the generation's own links, and the system's entries in
	// the folders it shares with people (activate.sh's merged), each one a link. Metadata only, so a profile
	// written for a copied root still reads what it names
	static const char links[] =
	    "(allow file-read-metadata (literal \"/run\") (literal \"/run/current-system\") (literal \"/nix\")"
	    " (literal \"/nix/store\") (regex #\"^/nix/store/[^/]*-puredarwin-system-[^/]*$\")"
	    " (regex #\"^/nix/store/[^/]*-puredarwin-system-[^/]*/sw$\")"
	    " (regex #\"^/nix/store/[^/]*-puredarwin-system-[^/]*/dyld$\"))"
	    "(allow file-read-metadata (require-all (vnode-type SYMLINK) (require-any"
	    " (regex #\"^/[^/]*$\") (regex #\"^/System/[^/]*$\") (regex #\"^/System/Library/[^/]*$\")"
	    " (regex #\"^/usr/[^/]*$\") (regex #\"^/usr/bin/[^/]*$\") (regex #\"^/usr/local/[^/]*$\")"
	    " (regex #\"^/usr/local/[^/]*/[^/]*$\") (regex #\"^/Applications/[^/]*$\")"
	    " (regex #\"^/Applications/Utilities/[^/]*$\") (regex #\"^/Library/[^/]*$\")"
	    " (regex #\"^/Library/Firmware/[^/]*$\"))))";
	const char *home = getenv("HOME");
	char *user = NULL;

	compile_source(c, rules, "pd-system", 0);
	if (!c->failed) {
		compile_source(c, links, "pd-system", 0);
	}
	// IOSurface IDs and ports cross processes through iosurfaced, where macOS has the IOSurfaceRoot user client
	// every process may open. Only where the profile filters lookups already: a first mach rule would start
	// enforcing them for a profile that never named one
	if (!c->failed && c->has_mach_lookup) {
		compile_source(c, "(allow mach-lookup (global-name \"org.puredarwin.iosurfaced\"))", "pd-system", 0);
	}
	if (!c->failed && c->gpu) {
		compile_source(c, gpu, "pd-system", 0);
	}
	if (c->failed || home == NULL || home[0] != '/' || strpbrk(home, "\"\\") != NULL) {
		return;
	}
	if (asprintf(&user, "(allow file-read-metadata (literal \"%s\") (literal \"%s/.cache\"))"
	        "(allow file-read* (subpath \"%s/.cache/fontconfig\") (subpath \"%s/Library/Fonts\"))",
	        home, home, home, home) > 0) {
		compile_source(c, user, "pd-system", 0);
	}
	free(user);
}

int
sbpl_compile_flags(const char *source, const char *const parameters[], const char *import_dir,
    unsigned flags, void **profile, size_t *size, char **error)
{
	struct compiler c = { .line = 1, .parameters = parameters, .import_dir = import_dir,
		              .strict = (flags & SBPL_STRICT) != 0 };
	uint8_t *blob = NULL;
	size_t total = 0;

	*profile = NULL;
	*size = 0;
	*error = NULL;

	int version = 0;
	size_t version_size = sizeof(version);
	c.supports_iokit_open =
	    sysctlbyname("kern.brackish.sandbox_profile_version", &version, &version_size, NULL, 0) == 0 &&
	    version >= SB_PROFILE_VERSION_IOKIT_OPEN;

	compile_source(&c, source, NULL, 0);
	if (!c.failed) {
		compile_system_rules(&c);
	}
	if (!c.failed && c.window_server_socket != NULL) {
		emit_path_rule(&c, c.window_server_line, SB_OP_NETWORK_OUTBOUND, SB_ACTION_ALLOW, SB_FILTER_UNIX_LITERAL,
		    c.window_server_socket);
		emit_path_rule(&c, c.window_server_line, SB_OP_FILE_READ_ALL | SB_OP_FILE_WRITE_DATA, SB_ACTION_ALLOW,
		    SB_FILTER_LITERAL, c.window_server_socket);
	}
	if (!c.failed) {
		layer_rules(&c);
	}

	if (!c.failed) {
		uint32_t supported_ops = c.has_signal ? SB_OP_ALL : SB_OP_ALL & ~SB_OP_SIGNAL;
		if (!c.has_mach_lookup) {
			supported_ops &= ~SB_OP_MACH_LOOKUP;
		}
		// a strict profile's default covers signals and lookups even when no rule names them
		if (c.strict) {
			supported_ops = SB_OP_ALL | SB_OP_EXPLICIT_ONLY | SB_OP_MACH_REGISTER | SB_OP_SYSTEM_SOCKET;
		}
		if (c.has_iokit_open)
			supported_ops |= SB_OP_IOKIT_OPEN;
		for (size_t i = 0; i < c.rule_count; i++) {
			c.rules[i].ops &= supported_ops;
		}
		size_t rules_size = c.rule_count * sizeof(struct sb_rule);
		struct sb_profile_header header = {
			.magic = SB_PROFILE_MAGIC,
			.version = c.strict ? SB_PROFILE_VERSION_STRICT : c.has_iokit_open ? SB_PROFILE_VERSION_IOKIT_OPEN :
			    (c.has_transport ? SB_PROFILE_VERSION_TRANSPORT :
			    (c.has_mach_lookup ? SB_PROFILE_VERSION_MACH :
			    (c.has_signal ? SB_PROFILE_VERSION_SIGNAL : SB_PROFILE_VERSION))),
			.default_action = SB_ACTION_ALLOW,
			.rule_count = (uint32_t)c.rule_count,
			.strings_size = (uint32_t)c.strings_size,
		};

		total = sizeof(header) + rules_size + c.strings_size;
		if (total > SB_PROFILE_MAX_SIZE) {
			fail(&c, c.line, "profile too large");
		} else if ((blob = malloc(total)) == NULL) {
			fail(&c, c.line, "out of memory");
		} else {
			memcpy(blob, &header, sizeof(header));
			if (rules_size != 0) {
				memcpy(blob + sizeof(header), c.rules, rules_size);
			}
			if (c.strings_size != 0) {
				memcpy(blob + sizeof(header) + rules_size, c.strings, c.strings_size);
			}
		}
	}

	for (size_t i = 0; i < c.import_count; i++) {
		node_free(c.imports[i]);
	}
	free(c.imports);
	for (size_t i = 0; i < c.made_count; i++) {
		free(c.made[i]);
	}
	free(c.made);
	free(c.functions);
	free(c.bindings);
	free(c.rules);
	free(c.strings);

	if (c.failed) {
		free(blob);
		*error = c.error;
		return -1;
	}
	*profile = blob;
	*size = total;
	return 0;
}
