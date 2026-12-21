// dscl - the Directory Service command line, over PureDarwin's dslocal records
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// covers what installer scripts run: -read, -readall, -list, -search, -create, -append, -merge,
// -delete, -change and -passwd on /Users and /Groups of the local node. Records live as plists
// under /var/db/dslocal, every attribute an array of strings under its native name, as on macOS.
// System accounts that only /etc/passwd and /etc/group know can be read but not changed. There is no
// interactive mode, no other node or record type, and no -plist, -raw or -url output: asking for one is an error.
// Changes need root and hold the account lock from the first read to the write.

#include "pdaccounts.h"

#include <ctype.h>
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <uuid/uuid.h>

// the DS error codes dscl prints, and the exit status it gives with them
#define DS_RECORD_NOT_FOUND -14136
#define DS_PERMISSION -14120
#define DS_INVALID_PATH -14009
#define DS_ATTR_NOT_FOUND -14134
#define EXIT_DS 56
#define EXIT_NO_KEY 181

enum kind { K_USERS, K_GROUPS };

// standard attribute names and where dslocal keeps them
static const struct {
	const char *std;
	const char *native;
} attr_map[] = {
	{ "RecordName", "name" },
	{ "UniqueID", "uid" },
	{ "PrimaryGroupID", "gid" },
	{ "RealName", "realname" },
	{ "NFSHomeDirectory", "home" },
	{ "UserShell", "shell" },
	{ "Password", "passwd" },
	{ "GroupMembership", "users" },
	{ "GeneratedUID", "generateduid" },
	{ "AuthenticationAuthority", "authentication_authority" },
	{ "PasswordPolicyOptions", "passwordpolicyoptions" },
	{ "Picture", "picture" },
	{ "Comment", "comment" },
	{ "NestedGroups", "groupmembers" },
	{ "GroupMembers", "groupmembers" },
	{ "Hint", "hint" },
};

static void
usage(void)
{
	fprintf(stderr,
	    "usage: dscl [-q] datasource -command path [attribute [value ...]]\n"
	    "  datasource is . /Local/Default or /Search\n"
	    "  commands: -read -readall -list -search -create -append -merge -delete -change -passwd\n");
	exit(64);
}

static void
ds_error(int code, const char *what)
{
	fprintf(stderr, "DS Error: %d (%s)\n", code, what);
}

// the native key for an attribute named on the command line
static const char *
native_key(const char *attr, char *buf, size_t len)
{
	const char *a = attr;

	if (strncmp(a, "dsAttrTypeNative:", 17) == 0) {
		snprintf(buf, len, "%s", a + 17);
		return buf;
	}
	if (strncmp(a, "dsAttrTypeStandard:", 19) == 0)
		a += 19;
	for (size_t i = 0; i < sizeof(attr_map) / sizeof(attr_map[0]); i++)
		if (strcmp(attr_map[i].std, a) == 0)
			return attr_map[i].native;
	snprintf(buf, len, "%s", a);
	return buf;
}

// how -read names a native key, the standard name when there is one
static void
display_name(const char *native, char *buf, size_t len)
{
	for (size_t i = 0; i < sizeof(attr_map) / sizeof(attr_map[0]); i++)
		if (strcmp(attr_map[i].native, native) == 0) {
			snprintf(buf, len, "%s", attr_map[i].std);
			return;
		}
	snprintf(buf, len, "dsAttrTypeNative:%s", native);
}

static int
unsupported(const char *what)
{
	fprintf(stderr, "dscl: %s is not supported on PureDarwin\n", what);
	return 64;
}

static CFStringRef
cfstr(const char *s)
{
	return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
}

static char *
cstr(CFTypeRef v)
{
	char *buf;
	CFIndex len;

	if (v == NULL)
		return strdup("");
	if (CFGetTypeID(v) == CFStringGetTypeID()) {
		len = CFStringGetMaximumSizeForEncoding(CFStringGetLength(v), kCFStringEncodingUTF8) + 1;
		buf = malloc((size_t)len);
		if (buf && !CFStringGetCString(v, buf, len, kCFStringEncodingUTF8))
			buf[0] = '\0';
		return buf;
	}
	if (CFGetTypeID(v) == CFDataGetTypeID()) {
		CFIndex n = CFDataGetLength(v);
		const UInt8 *p = CFDataGetBytePtr(v);

		buf = malloc((size_t)n * 3 + 1);
		if (buf == NULL)
			return NULL;
		buf[0] = '\0';
		for (CFIndex i = 0; i < n; i++)
			sprintf(buf + i * 3, "%s%02x", i ? " " : "", p[i]);
		return buf;
	}
	return strdup("");
}

// splits /Users/name into the record type and the name, name may come back empty
static int
parse_path(const char *path, enum kind *k, char *name, size_t len)
{
	const char *rest;

	// dscl also takes a path without its first slash
	if (strncmp(path, "Users", 5) == 0 || strncmp(path, "Groups", 6) == 0) {
		char abs[300];

		if (snprintf(abs, sizeof(abs), "/%s", path) >= (int)sizeof(abs))
			return -1;
		return parse_path(abs, k, name, len);
	}
	if (strncmp(path, "/Users", 6) == 0) {
		*k = K_USERS;
		rest = path + 6;
	} else if (strncmp(path, "/Groups", 7) == 0) {
		*k = K_GROUPS;
		rest = path + 7;
	} else
		return -1;
	if (*rest == '\0') {
		name[0] = '\0';
		return 0;
	}
	if (*rest != '/')
		return -1;
	rest++;
	if (strchr(rest, '/') != NULL || strlen(rest) >= len)
		return -1;
	snprintf(name, len, "%s", rest);
	// a trailing slash names the type alone
	return 0;
}

static void
put_attr(CFMutableDictionaryRef rec, const char *key, const char *value)
{
	pda_set_attr(rec, key, value);
}

// a record for an account only the files know, built from the passwd or group entry
static CFMutableDictionaryRef
files_record(enum kind k, const char *name)
{
	CFMutableDictionaryRef rec;
	char num[32];

	if (k == K_USERS) {
		struct passwd *pw = getpwnam(name);

		if (pw == NULL)
			return NULL;
		rec = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		put_attr(rec, "name", pw->pw_name);
		put_attr(rec, "passwd", pw->pw_passwd ? pw->pw_passwd : "*");
		snprintf(num, sizeof(num), "%d", (int)pw->pw_uid);
		put_attr(rec, "uid", num);
		snprintf(num, sizeof(num), "%d", (int)pw->pw_gid);
		put_attr(rec, "gid", num);
		put_attr(rec, "realname", pw->pw_gecos ? pw->pw_gecos : "");
		put_attr(rec, "home", pw->pw_dir ? pw->pw_dir : "");
		put_attr(rec, "shell", pw->pw_shell ? pw->pw_shell : "");
		return rec;
	} else {
		struct group *gr = getgrnam(name);
		CFMutableArrayRef users;

		if (gr == NULL)
			return NULL;
		rec = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		put_attr(rec, "name", gr->gr_name);
		put_attr(rec, "passwd", gr->gr_passwd ? gr->gr_passwd : "*");
		snprintf(num, sizeof(num), "%d", (int)gr->gr_gid);
		put_attr(rec, "gid", num);
		users = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
		for (char **m = gr->gr_mem; m && *m; m++) {
			CFStringRef s = cfstr(*m);
			if (s) {
				CFArrayAppendValue(users, s);
				CFRelease(s);
			}
		}
		if (CFArrayGetCount(users) > 0)
			CFDictionarySetValue(rec, CFSTR("users"), users);
		CFRelease(users);
		return rec;
	}
}

static CFMutableDictionaryRef
copy_local(enum kind k, const char *name)
{
	return k == K_USERS ? pda_copy_user(name) : pda_copy_group(name);
}

// the record as the search path sees it, dslocal first, then the files
static CFMutableDictionaryRef
copy_any(enum kind k, const char *name, int *is_local)
{
	CFMutableDictionaryRef rec = copy_local(k, name);

	if (is_local)
		*is_local = rec != NULL;
	if (rec == NULL)
		rec = files_record(k, name);
	return rec;
}

static int
write_local(enum kind k, CFDictionaryRef rec)
{
	return k == K_USERS ? pda_write_user(rec) : pda_write_group(rec);
}

static CFArrayRef
values_of(CFDictionaryRef rec, const char *key)
{
	CFStringRef k = cfstr(key);
	CFTypeRef v = k ? CFDictionaryGetValue(rec, k) : NULL;

	if (k)
		CFRelease(k);
	if (v != NULL && CFGetTypeID(v) == CFArrayGetTypeID())
		return v;
	return NULL;
}

// one attribute the way dscl -read prints it: on one line when no value has a space,
// otherwise the name alone and each value on its own line with a leading space
static void
print_attr(const char *label, CFArrayRef vals)
{
	CFIndex n = vals ? CFArrayGetCount(vals) : 0;
	int multiline = 0;

	for (CFIndex i = 0; i < n; i++) {
		char *s = cstr(CFArrayGetValueAtIndex(vals, i));
		if (s && (strchr(s, ' ') || strchr(s, '\n') || s[0] == '\0'))
			multiline = 1;
		free(s);
	}
	printf("%s:", label);
	for (CFIndex i = 0; i < n; i++) {
		char *s = cstr(CFArrayGetValueAtIndex(vals, i));
		printf(multiline ? "\n %s" : " %s", s ? s : "");
		free(s);
	}
	printf("\n");
}

static int
compare_cstr(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

static void
print_record(CFDictionaryRef rec, int argc, char **argv, int *missing)
{
	char buf[256], label[300];

	if (argc > 0) {
		for (int i = 0; i < argc; i++) {
			const char *key = native_key(argv[i], buf, sizeof(buf));
			CFArrayRef vals = values_of(rec, key);

			if (vals == NULL) {
				fprintf(stderr, "No such key: %s\n", argv[i]);
				*missing = 1;
				continue;
			}
			display_name(key, label, sizeof(label));
			// the label keeps the name the caller asked for, as dscl does
			print_attr(strncmp(argv[i], "dsAttrType", 10) == 0 ? argv[i] : label, vals);
		}
		return;
	}

	// every attribute, native ones first, then the standard ones, each group sorted, as dscl prints them
	CFIndex n = CFDictionaryGetCount(rec);
	const void **keys = calloc((size_t)n + 1, sizeof(void *));
	char **names = calloc((size_t)n + 1, sizeof(char *));
	int count = 0;

	CFDictionaryGetKeysAndValues(rec, keys, NULL);
	for (CFIndex i = 0; i < n; i++) {
		char *k = cstr(keys[i]);
		// the password hash only goes to whoever names it
		if (k && strcmp(k, "ShadowHashData") != 0) {
			display_name(k, label, sizeof(label));
			names[count] = malloc(strlen(label) + strlen(k) + 2);
			sprintf(names[count], "%s%c%s", label, '\t', k);
			count++;
		}
		free(k);
	}
	qsort(names, (size_t)count, sizeof(char *), compare_cstr);
	for (int pass = 0; pass < 2; pass++)
		for (int i = 0; i < count; i++) {
			char *tab = strchr(names[i], '\t');
			int native = strncmp(names[i], "dsAttrTypeNative:", 17) == 0;

			if ((pass == 0) != native)
				continue;
			*tab = '\0';
			print_attr(names[i], values_of(rec, tab + 1));
			*tab = '\t';
		}
	for (int i = 0; i < count; i++)
		free(names[i]);
	free(names);
	free(keys);
}

static int
need_root(void)
{
	if (geteuid() != 0) {
		ds_error(DS_PERMISSION, "eDSPermissionError");
		return -1;
	}
	if (pda_lock() != 0) {
		fprintf(stderr, "dscl: the account database can't be locked: %s\n", strerror(errno));
		return -1;
	}
	return 0;
}

static int
exists_local(enum kind k, const char *name)
{
	return k == K_USERS ? pda_user_exists(name) : pda_group_exists(name);
}

// the attributes that hold one value the rest of the system reads by position
static int
single_valued(const char *key)
{
	static const char *const keys[] = { "uid", "gid", "home", "shell", "realname", "passwd", "generateduid" };

	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
		if (strcmp(keys[i], key) == 0)
			return 1;
	return 0;
}

// whether another account already has this id, two names for one uid would each act as the other
static int
id_taken(enum kind k, const char *name, uid_t id)
{
	if (k == K_USERS) {
		struct passwd *pw = getpwuid(id);
		return pw != NULL && strcmp(pw->pw_name, name) != 0;
	}
	struct group *gr = getgrgid((gid_t)id);
	return gr != NULL && strcmp(gr->gr_name, name) != 0;
}

// refuses a value that would break the record or the passwd lines made from it, with the reason
static int
value_ok(enum kind k, const char *name, const char *key, const char *value)
{
	uid_t id;

	for (const char *c = value; *c; c++)
		if ((unsigned char)*c < 0x20 && *c != '\n' && *c != '\t') {
			fprintf(stderr, "dscl: a value can't hold control characters\n");
			return 0;
		}
	if (strcmp(key, "ShadowHashData") == 0) {
		fprintf(stderr, "dscl: a password is set with -passwd, not by its hash\n");
		return 0;
	}
	if (strcmp(key, "uid") == 0 || strcmp(key, "gid") == 0) {
		if (!pda_parse_id(value, &id)) {
			fprintf(stderr, "dscl: %s is not a user or group id\n", value);
			return 0;
		}
		if ((k == K_GROUPS) == (strcmp(key, "gid") == 0) && id_taken(k, name, id)) {
			fprintf(stderr, "dscl: id %s belongs to another account\n", value);
			return 0;
		}
		return 1;
	}
	if (strcmp(key, "home") == 0 || strcmp(key, "shell") == 0) {
		if (value[0] != '/' || strpbrk(value, ":\n") != NULL) {
			fprintf(stderr, "dscl: %s is not an absolute path without ':'\n", value);
			return 0;
		}
		return 1;
	}
	// the marker says where the password is, it never is the password
	if (strcmp(key, "passwd") == 0 && value[strspn(value, "*")] != '\0') {
		fprintf(stderr, "dscl: Password takes only '*', use -passwd to set a password\n");
		return 0;
	}
	if (strcmp(key, "passwd") == 0 && value[0] == '\0') {
		fprintf(stderr, "dscl: an account can't have an empty password\n");
		return 0;
	}
	return 1;
}

// every record name of a kind, dslocal and the files merged and sorted
static char **
all_names(enum kind k, int *count)
{
	CFArrayRef local = k == K_USERS ? pda_copy_user_names() : pda_copy_group_names();
	size_t cap = 64, n = 0;
	char **names = malloc(cap * sizeof(char *));

	for (CFIndex i = 0; i < CFArrayGetCount(local); i++) {
		if (n + 1 >= cap)
			names = realloc(names, (cap *= 2) * sizeof(char *));
		names[n++] = cstr(CFArrayGetValueAtIndex(local, i));
	}
	CFRelease(local);
	if (k == K_USERS) {
		struct passwd *pw;
		setpwent();
		while ((pw = getpwent()) != NULL) {
			int dup = 0;
			for (size_t i = 0; i < n; i++)
				if (strcmp(names[i], pw->pw_name) == 0)
					dup = 1;
			if (dup)
				continue;
			if (n + 1 >= cap)
				names = realloc(names, (cap *= 2) * sizeof(char *));
			names[n++] = strdup(pw->pw_name);
		}
		endpwent();
	} else {
		struct group *gr;
		setgrent();
		while ((gr = getgrent()) != NULL) {
			int dup = 0;
			for (size_t i = 0; i < n; i++)
				if (strcmp(names[i], gr->gr_name) == 0)
					dup = 1;
			if (dup)
				continue;
			if (n + 1 >= cap)
				names = realloc(names, (cap *= 2) * sizeof(char *));
			names[n++] = strdup(gr->gr_name);
		}
		endgrent();
	}
	qsort(names, n, sizeof(char *), compare_cstr);
	*count = (int)n;
	return names;
}

static int
cmd_read(enum kind k, const char *name, int argc, char **argv)
{
	CFMutableDictionaryRef rec;
	int missing = 0;

	if (name[0] == '\0') {
		// reading the type itself, as dscl shows the node's record type
		printf("AppleMetaNodeLocation: /Local/Default\nRecordName: %s\n", k == K_USERS ? "Users" : "Groups");
		return 0;
	}
	rec = copy_any(k, name, NULL);
	if (rec == NULL) {
		fprintf(stderr, "<dscl_cmd> ");
		ds_error(DS_RECORD_NOT_FOUND, "eDSRecordNotFound");
		return EXIT_DS;
	}
	print_record(rec, argc, argv, &missing);
	CFRelease(rec);
	return missing ? EXIT_NO_KEY : 0;
}

static int
cmd_readall(enum kind k, int argc, char **argv)
{
	int count, missing = 0;
	char **names = all_names(k, &count);

	for (int i = 0; i < count; i++) {
		CFMutableDictionaryRef rec = copy_any(k, names[i], NULL);
		if (rec) {
			print_record(rec, argc, argv, &missing);
			printf("-\n");
			CFRelease(rec);
		}
		free(names[i]);
	}
	free(names);
	return 0;
}

static int
cmd_list(enum kind k, const char *name, int argc, char **argv)
{
	char buf[256];

	if (name[0] != '\0') {
		// listing a record shows its attribute names
		CFMutableDictionaryRef rec = copy_any(k, name, NULL);
		if (rec == NULL) {
			fprintf(stderr, "<dscl_cmd> ");
			ds_error(DS_RECORD_NOT_FOUND, "eDSRecordNotFound");
			return EXIT_DS;
		}
		CFRelease(rec);
		return 0;
	}

	int count;
	char **names = all_names(k, &count);
	const char *key = argc > 0 ? native_key(argv[0], buf, sizeof(buf)) : NULL;
	size_t width = 0;

	for (int i = 0; i < count; i++)
		if (strlen(names[i]) > width)
			width = strlen(names[i]);
	for (int i = 0; i < count; i++) {
		if (key == NULL) {
			printf("%s\n", names[i]);
		} else {
			CFMutableDictionaryRef rec = copy_any(k, names[i], NULL);
			CFArrayRef vals = rec ? values_of(rec, key) : NULL;

			printf("%-*s", (int)width + 1, names[i]);
			for (CFIndex j = 0; vals && j < CFArrayGetCount(vals); j++) {
				char *s = cstr(CFArrayGetValueAtIndex(vals, j));
				printf("%s%s", j ? " " : "", s ? s : "");
				free(s);
			}
			printf("\n");
			if (rec)
				CFRelease(rec);
		}
		free(names[i]);
	}
	free(names);
	return 0;
}

// -search /Users UniqueID 501 prints each matching record and the matching values
static int
cmd_search(enum kind k, const char *name, int argc, char **argv)
{
	char buf[256];
	int count;
	char **names;
	const char *key;
	CFStringRef want;

	if (name[0] != '\0' || argc < 2)
		usage();
	key = native_key(argv[0], buf, sizeof(buf));
	want = cfstr(argv[1]);
	names = all_names(k, &count);
	for (int i = 0; i < count; i++) {
		CFMutableDictionaryRef rec = copy_any(k, names[i], NULL);
		CFArrayRef vals = rec ? values_of(rec, key) : NULL;

		if (vals && want && CFArrayContainsValue(vals, CFRangeMake(0, CFArrayGetCount(vals)), want)) {
			printf("%s\t\t%s = (\n", names[i], argv[0]);
			for (CFIndex j = 0; j < CFArrayGetCount(vals); j++) {
				char *s = cstr(CFArrayGetValueAtIndex(vals, j));
				printf("    %s%s\n", s ? s : "", j + 1 < CFArrayGetCount(vals) ? "," : "");
				free(s);
			}
			printf(")\n");
		}
		if (rec)
			CFRelease(rec);
		free(names[i]);
	}
	free(names);
	if (want)
		CFRelease(want);
	return 0;
}

// a new local record carries its name and a GeneratedUID, as macOS adds them
static CFMutableDictionaryRef
new_record(enum kind k, const char *name)
{
	CFMutableDictionaryRef rec = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	uuid_t u;
	char guid[40];

	put_attr(rec, "name", name);
	uuid_generate_random(u);
	uuid_unparse_upper(u, guid);
	put_attr(rec, "generateduid", guid);
	// locked until somebody gives it a password: without the marker it would count as a person who still has
	// to choose one, and the console lets that person in
	put_attr(rec, "passwd", "*");
	return rec;
}

// the record to change, made when create is set and it doesn't exist yet
static CFMutableDictionaryRef
record_for_change(enum kind k, const char *name, int create, int *rc)
{
	CFMutableDictionaryRef rec = copy_local(k, name);

	*rc = 0;
	if (rec != NULL)
		return rec;
	if (exists_local(k, name)) {
		// never written over: it is somebody's account, however damaged
		fprintf(stderr, "dscl: the record of %s can't be read, it is left as it is\n", name);
		*rc = EXIT_DS;
		return NULL;
	}
	if (files_record(k, name) != NULL) {
		// /etc/passwd and /etc/group are not dslocal's to rewrite
		ds_error(DS_PERMISSION, "eDSPermissionError");
		*rc = EXIT_DS;
		return NULL;
	}
	if (!create) {
		fprintf(stderr, "<dscl_cmd> ");
		ds_error(DS_RECORD_NOT_FOUND, "eDSRecordNotFound");
		*rc = EXIT_DS;
		return NULL;
	}
	if (!pda_valid_name(name)) {
		ds_error(DS_INVALID_PATH, "eDSInvalidRecordName");
		*rc = EXIT_DS;
		return NULL;
	}
	return new_record(k, name);
}

static CFMutableArrayRef
mutable_values(CFMutableDictionaryRef rec, const char *key)
{
	CFArrayRef old = values_of(rec, key);
	CFMutableArrayRef m = old ? CFArrayCreateMutableCopy(NULL, 0, old) : CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	CFStringRef k = cfstr(key);

	CFDictionarySetValue(rec, k, m);
	CFRelease(k);
	CFRelease(m);
	return m;
}

enum change { C_CREATE, C_APPEND, C_MERGE };

static int
cmd_change(enum kind k, const char *name, enum change how, int argc, char **argv)
{
	CFMutableDictionaryRef rec;
	char buf[256];
	int rc;

	if (name[0] == '\0')
		usage();
	if (need_root())
		return EXIT_DS;
	rec = record_for_change(k, name, how == C_CREATE || how == C_MERGE || how == C_APPEND, &rc);
	if (rec == NULL)
		return rc;
	if (argc > 0) {
		const char *key = native_key(argv[0], buf, sizeof(buf));
		CFMutableArrayRef vals;

		if (strcmp(key, "name") == 0 && how == C_CREATE && (argc < 2 || strcmp(argv[1], name) != 0)) {
			CFRelease(rec);
			return unsupported("renaming a record");
		}
		if (single_valued(key) && (argc != 2 || (how != C_CREATE && values_of(rec, key) != NULL))) {
			fprintf(stderr, "dscl: %s holds exactly one value\n", argv[0]);
			CFRelease(rec);
			return EXIT_DS;
		}
		for (int i = 1; i < argc; i++)
			if (!value_ok(k, name, key, argv[i])) {
				CFRelease(rec);
				return EXIT_DS;
			}
		if (how == C_CREATE) {
			CFStringRef kk = cfstr(key);
			CFDictionaryRemoveValue(rec, kk);
			CFRelease(kk);
		}
		vals = mutable_values(rec, key);
		for (int i = 1; i < argc; i++) {
			CFStringRef v = cfstr(argv[i]);
			if (v == NULL)
				continue;
			if (how != C_MERGE || !CFArrayContainsValue(vals, CFRangeMake(0, CFArrayGetCount(vals)), v))
				CFArrayAppendValue(vals, v);
			CFRelease(v);
		}
	}
	rc = write_local(k, rec);
	CFRelease(rec);
	if (rc != 0) {
		ds_error(DS_PERMISSION, "eDSPermissionError");
		return EXIT_DS;
	}
	return 0;
}

// -change path key old new swaps one value
static int
cmd_change_value(enum kind k, const char *name, int argc, char **argv)
{
	CFMutableDictionaryRef rec;
	CFMutableArrayRef vals;
	CFStringRef oldv, newv;
	CFIndex at;
	char buf[256];
	int rc;

	if (name[0] == '\0' || argc != 3)
		usage();
	if (need_root())
		return EXIT_DS;
	rec = record_for_change(k, name, 0, &rc);
	if (rec == NULL)
		return rc;
	const char *key = native_key(argv[0], buf, sizeof(buf));

	if (strcmp(key, "name") == 0) {
		CFRelease(rec);
		return unsupported("renaming a record");
	}
	if (!value_ok(k, name, key, argv[2])) {
		CFRelease(rec);
		return EXIT_DS;
	}
	vals = mutable_values(rec, key);
	oldv = cfstr(argv[1]);
	newv = cfstr(argv[2]);
	at = CFArrayGetFirstIndexOfValue(vals, CFRangeMake(0, CFArrayGetCount(vals)), oldv);
	if (at < 0) {
		ds_error(DS_ATTR_NOT_FOUND, "eDSAttributeValueNotFound");
		rc = EXIT_DS;
	} else {
		CFArraySetValueAtIndex(vals, at, newv);
		rc = write_local(k, rec) == 0 ? 0 : EXIT_DS;
	}
	CFRelease(oldv);
	CFRelease(newv);
	CFRelease(rec);
	return rc;
}

static int
cmd_delete(enum kind k, const char *name, int argc, char **argv)
{
	CFMutableDictionaryRef rec;
	char buf[256];
	int rc;

	if (name[0] == '\0')
		usage();
	if (need_root())
		return EXIT_DS;
	rec = record_for_change(k, name, 0, &rc);
	if (rec == NULL)
		return rc;
	if (argc == 0) {
		CFRelease(rec);
		if (k == K_GROUPS && strcmp(name, "admin") == 0) {
			fprintf(stderr, "dscl: admin is how administrators are known, it stays\n");
			return EXIT_DS;
		}
		if (k == K_USERS) {
			pda_remove_from_all_groups(name);
			rc = pda_delete_user(name);
		} else
			rc = pda_delete_group(name);
		return rc == 0 ? 0 : EXIT_DS;
	}

	const char *key = native_key(argv[0], buf, sizeof(buf));

	if (strcmp(key, "name") == 0 && argc == 1) {
		CFRelease(rec);
		return unsupported("a record without a name");
	}
	CFStringRef kk = cfstr(key);

	if (CFDictionaryGetValue(rec, kk) == NULL) {
		// deleting what is not there changes nothing, and installers do it on purpose
		CFRelease(kk);
		CFRelease(rec);
		return 0;
	}
	if (argc == 1) {
		CFDictionaryRemoveValue(rec, kk);
	} else {
		CFMutableArrayRef vals = mutable_values(rec, key);
		for (int i = 1; i < argc; i++) {
			CFStringRef v = cfstr(argv[i]);
			CFIndex at;

			// every copy of it: a member -append added twice must be gone once deleted
			while ((at = CFArrayGetFirstIndexOfValue(vals, CFRangeMake(0, CFArrayGetCount(vals)), v)) >= 0)
				CFArrayRemoveValueAtIndex(vals, at);
			CFRelease(v);
		}
	}
	CFRelease(kk);
	// an account whose hash or marker went is locked, not one that waits for its first password
	if (k == K_USERS && (strcmp(key, "ShadowHashData") == 0 || strcmp(key, "passwd") == 0))
		put_attr(rec, "passwd", "*");
	rc = write_local(k, rec);
	CFRelease(rec);
	return rc == 0 ? 0 : EXIT_DS;
}

static int
cmd_passwd(enum kind k, const char *name, int argc, char **argv)
{
	CFMutableDictionaryRef rec;
	int rc;

	if (k != K_USERS || name[0] == '\0' || argc < 1)
		usage();
	if (need_root())
		return EXIT_DS;
	rec = record_for_change(k, name, 0, &rc);
	if (rec == NULL)
		return rc;
	// the last argument is the new password, an old one before it is not needed by root
	rc = pda_set_password(rec, argv[argc - 1]);
	if (rc == 0)
		rc = pda_write_user(rec);
	CFRelease(rec);
	return rc == 0 ? 0 : EXIT_DS;
}

int
main(int argc, char **argv)
{
	const char *node, *cmd, *path;
	char name[256];
	enum kind k;
	int i = 1;

	for (; i < argc && argv[i][0] == '-'; i++)
		if (strcmp(argv[i], "-q") != 0)
			return unsupported(argv[i]);
	if (argc - i == 1)
		return unsupported("interactive mode");
	if (argc - i < 3)
		usage();
	node = argv[i++];
	if (strcmp(node, ".") != 0 && strcmp(node, "localhost") != 0 && strcmp(node, "/Local/Default") != 0 &&
	    strcmp(node, "/Search") != 0 && strcmp(node, "localonly") != 0) {
		fprintf(stderr, "Data source (%s) is not valid.\n", node);
		return EXIT_DS;
	}
	cmd = argv[i++];
	path = argv[i++];
	for (size_t c = 0;; c++) {
		static const char *const cmds[] = { "-read", "-readall", "-list", "-search", "-create", "-append", "-merge",
			"-change", "-delete", "-passwd" };

		if (c == sizeof(cmds) / sizeof(cmds[0]))
			return unsupported(cmd);
		// the dash is optional, as in dscl(1)
		if (strcmp(cmd, cmds[c] + (cmd[0] != '-')) == 0) {
			cmd = cmds[c];
			break;
		}
	}
	// /Local/Default/Users/x is also a path dscl takes
	if (strncmp(path, "/Local/Default/", 15) == 0)
		path += 14;
	if (parse_path(path, &k, name, sizeof(name)) != 0) {
		fprintf(stderr, "<dscl_cmd> ");
		ds_error(DS_INVALID_PATH, "eDSInvalidPath");
		return EXIT_DS;
	}
	argc -= i;
	argv += i;

	if (strcmp(cmd, "-read") == 0)
		return cmd_read(k, name, argc, argv);
	if (strcmp(cmd, "-readall") == 0)
		return cmd_readall(k, argc, argv);
	if (strcmp(cmd, "-list") == 0)
		return cmd_list(k, name, argc, argv);
	if (strcmp(cmd, "-search") == 0)
		return cmd_search(k, name, argc, argv);
	if (strcmp(cmd, "-create") == 0)
		return cmd_change(k, name, C_CREATE, argc, argv);
	if (strcmp(cmd, "-append") == 0)
		return cmd_change(k, name, C_APPEND, argc, argv);
	if (strcmp(cmd, "-merge") == 0)
		return cmd_change(k, name, C_MERGE, argc, argv);
	if (strcmp(cmd, "-change") == 0)
		return cmd_change_value(k, name, argc, argv);
	if (strcmp(cmd, "-delete") == 0)
		return cmd_delete(k, name, argc, argv);
	if (strcmp(cmd, "-passwd") == 0)
		return cmd_passwd(k, name, argc, argv);
	return unsupported(cmd);
}
