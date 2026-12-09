/*
 * security - the keychain command line tool, the generic and internet password commands
 *
 * Written from the security(1) man page. The passwords live in secd behind Security's SecKeychain
 * calls, there is one keychain per user and it is never locked, so the keychain commands answer
 * with that keychain and the lock commands do nothing.
 *
 *   security add-generic-password [-a account] [-s service] [-l label] [-D kind] [-j comment]
 *                                 [-w password | -X hexpassword] [-U] [-A] [-T app] [keychain]
 *   security find-generic-password [-a account] [-s service] [-l label] [-g] [-w] [keychain...]
 *   security delete-generic-password [-a account] [-s service] [-l label] [keychain...]
 *   the same three for internet passwords, keyed by -a account and -s server
 *   security -i: the same commands read from standard input, one per line
 *   security default-keychain | login-keychain | list-keychains | show-keychain-info | unlock-keychain | lock-keychain
 *
 * A failed command prints "security: <call>: <message>" and exits with the low byte of the status,
 * as macOS does: 44 for an item that is not there, 45 for one that already is.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <ctype.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FOURCC(a, b, c, d) (((UInt32)(a) << 24) | ((UInt32)(b) << 16) | ((UInt32)(c) << 8) | (UInt32)(d))

struct opts {
	const char *account, *service, *label, *kind, *comment, *password;
	char *hex;
	int update, show_pw, print_pw, internet;
};

static const char *
message(OSStatus s)
{
	switch (s) {
	case errSecItemNotFound: return "The specified item could not be found in the keychain.";
	case errSecDuplicateItem: return "The specified item already exists in the keychain.";
	case errSecParam: return "One or more parameters passed to a function were not valid.";
	case errSecAuthFailed: return "The user name or passphrase you entered is not correct.";
	case errSecNotAvailable: return "No keychain is available. You may need to restart your computer.";
	default: return "An error occurred.";
	}
}

static int
fail(const char *call, OSStatus s)
{
	fprintf(stderr, "security: %s: %s\n", call, message(s));
	return s & 0xff;
}

static const char *
keychain_path(void)
{
	static char path[1024];
	const char *home = getenv("HOME");
	struct passwd *pw = getpwuid(getuid());

	if (pw != NULL && pw->pw_dir != NULL)
		home = pw->pw_dir;
	snprintf(path, sizeof path, "%s/Library/Keychains/login.keychain-db", home ? home : "");
	return path;
}

static int
usage(const char *cmd)
{
	fprintf(stderr, "usage: security %s [options...] [keychain]\n", cmd);
	return 2;
}

// -X: the password given as hex digits
static int
unhex(char *s, size_t *len)
{
	size_t n = strlen(s), o = 0;

	if (n % 2)
		return -1;
	for (size_t i = 0; i < n; i += 2) {
		unsigned v;

		if (!isxdigit((unsigned char)s[i]) || !isxdigit((unsigned char)s[i + 1]) || sscanf(s + i, "%2x", &v) != 1)
			return -1;
		s[o++] = (char)v;
	}
	*len = o;
	return 0;
}

static int
parse(int argc, char **argv, struct opts *o, int adding)
{
	int c;

	optind = 1;
	optreset = 1;
	while ((c = getopt(argc, argv, adding ? "a:s:l:D:j:w:X:c:C:r:p:P:t:d:T:UAi" : "a:s:l:D:j:c:C:r:p:P:t:d:gw")) != -1) {
		switch (c) {
		case 'a': o->account = optarg; break;
		case 's': o->service = optarg; break;
		case 'l': o->label = optarg; break;
		case 'D': o->kind = optarg; break;
		case 'j': o->comment = optarg; break;
		case 'w': if (adding) o->password = optarg; else o->print_pw = 1; break;
		case 'X': o->hex = optarg; break;
		case 'g': o->show_pw = 1; break;
		case 'U': o->update = 1; break;
		// creator, type, protocol, port, path, security domain, access: kept by nothing here
		case 'c': case 'C': case 'r': case 'p': case 'P': case 't': case 'd': case 'T': case 'A': case 'i':
			break;
		default:
			return -1;
		}
	}
	return 0;
}

static CFStringRef
cfstr(const char *s)
{
	return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
}

// the items matching the options, through SecItem, which the SecKeychain calls share
static CFMutableDictionaryRef
query(const struct opts *o)
{
	CFMutableDictionaryRef q = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
	    &kCFTypeDictionaryValueCallBacks);
	struct { const char *v; CFStringRef key; } a[] = {
		{ o->account, kSecAttrAccount },
		{ o->service, o->internet ? kSecAttrServer : kSecAttrService },
		{ o->label, kSecAttrLabel },
	};

	CFDictionarySetValue(q, kSecClass, o->internet ? kSecClassInternetPassword : kSecClassGenericPassword);
	// the group the SecKeychain password calls keep their items in, so both see the same passwords
	CFDictionarySetValue(q, kSecAttrAccessGroup, CFSTR("com.apple.puredarwin.shared"));
	for (size_t i = 0; i < sizeof a / sizeof a[0]; i++) {
		if (a[i].v != NULL) {
			CFStringRef s = cfstr(a[i].v);

			CFDictionarySetValue(q, a[i].key, s);
			CFRelease(s);
		}
	}
	return q;
}

static void
print_attr(const char *name, CFDictionaryRef d, CFStringRef key)
{
	CFTypeRef v = CFDictionaryGetValue(d, key);
	char buf[1024];

	if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID() &&
	    CFStringGetCString(v, buf, sizeof buf, kCFStringEncodingUTF8))
		printf("    \"%s\"<blob>=\"%s\"\n", name, buf);
	else
		printf("    \"%s\"<blob>=<NULL>\n", name);
}

static void
print_password(FILE *f, CFDataRef data, int bare)
{
	const UInt8 *p = CFDataGetBytePtr(data);
	CFIndex n = CFDataGetLength(data);
	int printable = 1;

	for (CFIndex i = 0; i < n; i++)
		if (!isprint(p[i]))
			printable = 0;
	if (!bare)
		fputs("password: ", f);
	if (printable) {
		fprintf(f, bare ? "%.*s\n" : "\"%.*s\"\n", (int)n, (const char *)p);
	} else {
		fputs("0x", f);
		for (CFIndex i = 0; i < n; i++)
			fprintf(f, "%02X", p[i]);
		fputc('\n', f);
	}
}

static int
cmd_add(int argc, char **argv, int internet)
{
	struct opts o = { .internet = internet };
	size_t len;
	OSStatus s;

	if (parse(argc, argv, &o, 1) != 0)
		return usage(argv[0]);
	if (o.hex != NULL) {
		if (unhex(o.hex, &len) != 0)
			return usage(argv[0]);
		o.password = o.hex;
	} else {
		if (o.password == NULL)
			o.password = "";
		len = strlen(o.password);
	}
	if (o.account == NULL)
		o.account = "";
	if (o.service == NULL)
		o.service = "";

	CFMutableDictionaryRef q = query(&o);
	CFMutableDictionaryRef attrs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
	    &kCFTypeDictionaryValueCallBacks);
	CFDataRef data = CFDataCreate(NULL, (const UInt8 *)o.password, (CFIndex)len);
	struct { const char *v; CFStringRef key; } extra[] = {
		{ o.label ? o.label : o.service, kSecAttrLabel },
		{ o.kind, kSecAttrDescription },
		{ o.comment, kSecAttrComment },
	};

	CFDictionarySetValue(attrs, kSecValueData, data);
	for (size_t i = 0; i < sizeof extra / sizeof extra[0]; i++) {
		if (extra[i].v != NULL) {
			CFStringRef v = cfstr(extra[i].v);

			CFDictionarySetValue(attrs, extra[i].key, v);
			CFRelease(v);
		}
	}
	// -U: an item with the same account and service is updated in place
	s = o.update ? SecItemUpdate(q, attrs) : errSecItemNotFound;
	if (s == errSecItemNotFound) {
		CFDictionaryRemoveValue(q, kSecAttrLabel);
		CFDictionaryRef d = attrs;
		CFIndex n = CFDictionaryGetCount(d);
		const void **k = malloc(sizeof(void *) * (size_t)n), **v = malloc(sizeof(void *) * (size_t)n);

		CFDictionaryGetKeysAndValues(d, k, v);
		for (CFIndex i = 0; i < n; i++)
			CFDictionarySetValue(q, k[i], v[i]);
		free(k);
		free(v);
		s = SecItemAdd(q, NULL);
	}
	CFRelease(data);
	CFRelease(attrs);
	CFRelease(q);
	if (s != errSecSuccess)
		return fail("SecKeychainItemCreateFromContent (<default>)", s);
	return 0;
}

static int
cmd_find(int argc, char **argv, int internet)
{
	struct opts o = { .internet = internet };
	CFTypeRef r = NULL;
	OSStatus s;

	if (parse(argc, argv, &o, 0) != 0)
		return usage(argv[0]);
	CFMutableDictionaryRef q = query(&o);
	CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
	CFDictionarySetValue(q, kSecReturnAttributes, kCFBooleanTrue);
	CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
	s = SecItemCopyMatching(q, &r);
	CFRelease(q);
	if (s != errSecSuccess)
		return fail("SecKeychainSearchCopyNext", s);

	CFDictionaryRef d = r;
	CFDataRef data = CFDictionaryGetValue(d, kSecValueData);

	if (o.print_pw) {
		if (data != NULL)
			print_password(stdout, data, 1);
	} else {
		printf("keychain: \"%s\"\n", keychain_path());
		printf("version: 512\nclass: \"%s\"\nattributes:\n", internet ? "inet" : "genp");
		print_attr("acct", d, kSecAttrAccount);
		print_attr("desc", d, kSecAttrDescription);
		print_attr("icmt", d, kSecAttrComment);
		print_attr(internet ? "srvr" : "svce", d, internet ? kSecAttrServer : kSecAttrService);
		print_attr("labl", d, kSecAttrLabel);
		if (o.show_pw && data != NULL)
			print_password(stderr, data, 0);
	}
	CFRelease(r);
	return 0;
}

static int
cmd_delete(int argc, char **argv, int internet)
{
	struct opts o = { .internet = internet };
	CFTypeRef r = NULL;
	OSStatus s;

	if (parse(argc, argv, &o, 0) != 0)
		return usage(argv[0]);
	CFMutableDictionaryRef q = query(&o);
	// secd takes no persistent references for deletion, so the matching items go by their attributes
	s = SecItemCopyMatching(q, &r);
	if (r != NULL)
		CFRelease(r);
	if (s == errSecSuccess)
		s = SecItemDelete(q);
	CFRelease(q);
	if (s != errSecSuccess)
		return fail(s == errSecItemNotFound ? "SecKeychainSearchCopyNext" : "SecKeychainItemDelete", s);
	printf("password has been deleted.\n");
	return 0;
}

// one command, argv[0] the command name
static int
run(int argc, char **argv)
{
	const char *cmd = argv[0];

	if (strcmp(cmd, "add-generic-password") == 0)
		return cmd_add(argc, argv, 0);
	if (strcmp(cmd, "add-internet-password") == 0)
		return cmd_add(argc, argv, 1);
	if (strcmp(cmd, "find-generic-password") == 0)
		return cmd_find(argc, argv, 0);
	if (strcmp(cmd, "find-internet-password") == 0)
		return cmd_find(argc, argv, 1);
	if (strcmp(cmd, "delete-generic-password") == 0)
		return cmd_delete(argc, argv, 0);
	if (strcmp(cmd, "delete-internet-password") == 0)
		return cmd_delete(argc, argv, 1);
	if (strcmp(cmd, "default-keychain") == 0 || strcmp(cmd, "login-keychain") == 0 ||
	    strcmp(cmd, "list-keychains") == 0) {
		printf("    \"%s\"\n", keychain_path());
		return 0;
	}
	if (strcmp(cmd, "show-keychain-info") == 0) {
		fprintf(stderr, "Keychain \"%s\" no-timeout\n", keychain_path());
		return 0;
	}
	// the keychain is never locked
	if (strcmp(cmd, "unlock-keychain") == 0 || strcmp(cmd, "lock-keychain") == 0 ||
	    strcmp(cmd, "set-keychain-settings") == 0)
		return 0;
	fprintf(stderr, "security: unknown command \"%s\"\n", cmd);
	return 2;
}

// -i: commands read from standard input one per line, words split as a shell would for plain quoting,
// which is how programs pass a password without it showing in the process list
static int
interactive(void)
{
	char line[65536];
	int status = 0, tty = isatty(0);

	for (;;) {
		char *argv[64], *p = line, *o;
		int argc = 0;

		if (tty)
			fputs("security> ", stdout), fflush(stdout);
		if (fgets(line, sizeof line, stdin) == NULL)
			break;
		while (*p != '\0' && argc < 63) {
			char q = 0;

			while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
				p++;
			if (*p == '\0')
				break;
			argv[argc++] = o = p;
			for (; *p != '\0'; p++) {
				if (q != 0 && *p == q)
					q = 0;
				else if (q == 0 && (*p == '"' || *p == '\''))
					q = *p;
				else if (q == 0 && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
					break;
				else if (*p == '\\' && q != '\'' && p[1] != '\0')
					*o++ = *++p;
				else
					*o++ = *p;
			}
			if (*p != '\0')
				p++;
			*o = '\0';
		}
		argv[argc] = NULL;
		if (argc == 0)
			continue;
		if (strcmp(argv[0], "quit") == 0 || strcmp(argv[0], "exit") == 0)
			break;
		status = run(argc, argv);
	}
	return status;
}

int
main(int argc, char **argv)
{
	int inter = 0;

	// global options before the command: -i reads commands from standard input, -h, -l, -p, -q, -v
	while (argc > 1 && argv[1][0] == '-' && argv[1][1] != '\0') {
		if (strcmp(argv[1], "-i") == 0)
			inter = 1;
		else if (strcmp(argv[1], "-h") == 0)
			break;
		argc--;
		argv++;
	}
	if (inter)
		return interactive();
	if (argc < 2 || strcmp(argv[1], "-h") == 0) {
		fprintf(stderr, "usage: security [-h] [-i] command [options...] [command args]\n");
		return 2;
	}
	return run(argc - 1, argv + 1);
}
