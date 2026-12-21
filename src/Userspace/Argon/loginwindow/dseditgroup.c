// dseditgroup - group records and membership, over PureDarwin's dslocal groups
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// operations read, create, delete, edit and checkmember on the local node, with -a and -d for
// member users, -i for the gid, -r for the real name and -q for no prompts.
// Groups only /etc/group knows can be read and checked but not changed. Groups inside groups are an error,
// getgrouplist would not see their members. Changes need root and hold the account lock.

#include "pdaccounts.h"

#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <uuid/uuid.h>

static void
usage(void)
{
	fprintf(stderr,
	    "usage: dseditgroup [-pqv] [-o operation] [-u user] [-P password] [-n node]\n"
	    "                   [-r realname] [-c comment] [-i gid] [-g guid] [-a member]\n"
	    "                   [-d member] [-t user] [-m member] groupname\n"
	    "  operations: read create delete edit checkmember\n");
	exit(64);
}

static CFStringRef
cfstr(const char *s)
{
	return CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
}

static void
set_values(CFMutableDictionaryRef rec, const char *key, const char *value)
{
	pda_set_attr(rec, key, value);
}

// gids in dslocal and in /etc/group, so a new group takes neither
static int
gid_taken(gid_t gid)
{
	CFArrayRef names;
	int taken = getgrgid(gid) != NULL;

	names = pda_copy_group_names();
	for (CFIndex i = 0; !taken && i < CFArrayGetCount(names); i++) {
		char name[256], v[32];
		CFMutableDictionaryRef rec;

		if (!CFStringGetCString(CFArrayGetValueAtIndex(names, i), name, sizeof(name), kCFStringEncodingUTF8))
			continue;
		rec = pda_copy_group(name);
		if (rec && pda_attr(rec, "gid", v, sizeof(v)) && (gid_t)strtoul(v, NULL, 10) == gid)
			taken = 1;
		if (rec)
			CFRelease(rec);
	}
	CFRelease(names);
	return taken;
}

static void
print_attr(const char *label, CFTypeRef v)
{
	printf("dsAttrTypeStandard:%s -\n", label);
	if (v == NULL)
		return;
	if (CFGetTypeID(v) == CFArrayGetTypeID()) {
		for (CFIndex i = 0; i < CFArrayGetCount(v); i++) {
			CFTypeRef s = CFArrayGetValueAtIndex(v, i);
			char buf[1024];

			if (CFGetTypeID(s) == CFStringGetTypeID() && CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8))
				printf("\t\t%s\n", buf);
		}
	}
}

static int
op_read(const char *group)
{
	CFMutableDictionaryRef rec = pda_copy_group(group);

	if (rec == NULL) {
		struct group *gr = getgrnam(group);
		if (gr == NULL) {
			fprintf(stderr, "Group not found.\n");
			return 64;
		}
		printf("dsAttrTypeStandard:RecordName -\n\t\t%s\n", gr->gr_name);
		printf("dsAttrTypeStandard:PrimaryGroupID -\n\t\t%d\n", (int)gr->gr_gid);
		printf("dsAttrTypeStandard:Password -\n\t\t%s\n", gr->gr_passwd ? gr->gr_passwd : "*");
		if (gr->gr_mem && gr->gr_mem[0]) {
			printf("dsAttrTypeStandard:GroupMembership -\n");
			for (char **m = gr->gr_mem; *m; m++)
				printf("\t\t%s\n", *m);
		}
		return 0;
	}
	static const struct { const char *std, *native; } keys[] = {
		{ "GeneratedUID", "generateduid" },
		{ "RecordName", "name" },
		{ "RealName", "realname" },
		{ "PrimaryGroupID", "gid" },
		{ "Password", "passwd" },
		{ "Comment", "comment" },
		{ "GroupMembership", "users" },
	};
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
		CFStringRef k = cfstr(keys[i].native);
		CFTypeRef v = CFDictionaryGetValue(rec, k);

		CFRelease(k);
		if (v != NULL)
			print_attr(keys[i].std, v);
	}
	CFRelease(rec);
	return 0;
}

static int
op_create(const char *group, const char *gidarg, const char *real, const char *comment, const char *guidarg)
{
	CFMutableDictionaryRef rec;
	gid_t gid;
	uuid_t u;
	char guid[40];

	if (!pda_valid_name(group)) {
		fprintf(stderr, "Invalid group name %s\n", group);
		return 64;
	}
	if ((rec = pda_copy_group(group)) != NULL || getgrnam(group) != NULL) {
		if (rec)
			CFRelease(rec);
		fprintf(stderr, "Group %s already exists.\n", group);
		return 64;
	}
	if (pda_group_exists(group)) {
		fprintf(stderr, "The record of %s can't be read, it is left as it is.\n", group);
		return 1;
	}
	if (guidarg != NULL && uuid_parse(guidarg, u) != 0) {
		fprintf(stderr, "%s is not a GUID\n", guidarg);
		return 64;
	}
	if (gidarg != NULL) {
		if (!pda_parse_id(gidarg, &gid) || gid_taken(gid)) {
			fprintf(stderr, "Group id %s is taken or not a number.\n", gidarg);
			return 64;
		}
	} else {
		gid = pda_next_gid();
		while (gid_taken(gid))
			gid++;
	}
	rec = pda_new_group(group, gid);
	if (guidarg != NULL) {
		set_values(rec, "generateduid", guidarg);
	} else {
		uuid_generate_random(u);
		uuid_unparse_upper(u, guid);
		set_values(rec, "generateduid", guid);
	}
	set_values(rec, "realname", real ? real : group);
	if (comment)
		set_values(rec, "comment", comment);
	if (pda_write_group(rec) != 0) {
		CFRelease(rec);
		fprintf(stderr, "Record was not created.\n");
		return 1;
	}
	CFRelease(rec);
	return 0;
}

static int
op_delete(const char *group)
{
	CFMutableDictionaryRef rec = pda_copy_group(group);

	if (rec == NULL) {
		fprintf(stderr, "Group not found.\n");
		return 64;
	}
	CFRelease(rec);
	if (strcmp(group, "admin") == 0) {
		fprintf(stderr, "admin is how administrators are known, it stays.\n");
		return 1;
	}
	return pda_delete_group(group) == 0 ? 0 : 1;
}

static int
user_exists(const char *member)
{
	return getpwnam(member) != NULL || pda_user_exists(member);
}

static int
op_edit(const char *group, const char *add, const char *del, const char *real, const char *gidarg, const char *comment)
{
	CFMutableDictionaryRef rec = pda_copy_group(group);

	if (rec == NULL) {
		fprintf(stderr, getgrnam(group) ? "Group %s is not a local dslocal group and can't be edited.\n" : "Group not found.\n", group);
		return 64;
	}
	if (add && !user_exists(add)) {
		CFRelease(rec);
		fprintf(stderr, "Record was not found.\n");
		return 64;
	}
	if (gidarg) {
		char now[32];
		gid_t gid;

		if (!pda_parse_id(gidarg, &gid) ||
		    (gid_taken(gid) && !(pda_attr(rec, "gid", now, sizeof(now)) && strcmp(now, gidarg) == 0))) {
			CFRelease(rec);
			fprintf(stderr, "Group id %s is taken or not a number.\n", gidarg);
			return 64;
		}
		set_values(rec, "gid", gidarg);
	}
	if (real)
		set_values(rec, "realname", real);
	if (comment)
		set_values(rec, "comment", comment);
	if ((real || gidarg || comment) && pda_write_group(rec) != 0) {
		CFRelease(rec);
		return 1;
	}
	CFRelease(rec);
	if (add && pda_group_add_member(group, add) != 0)
		return 1;
	if (del && pda_group_remove_member(group, del) != 0)
		return 1;
	return 0;
}

static int
op_checkmember(const char *group, const char *member)
{
	struct passwd *pw;
	struct group *gr;
	int yes = 0;

	if (member == NULL) {
		pw = getpwuid(getuid());
		member = pw ? pw->pw_name : NULL;
	}
	if (member == NULL)
		usage();
	if (!pda_group_exists(group) && getgrnam(group) == NULL) {
		fprintf(stderr, "Group not found.\n");
		return 64;
	}
	if (!user_exists(member)) {
		fprintf(stderr, "Unable to find the user record for %s\n", member);
		return 67;
	}
	if (pda_group_has_member(group, member))
		yes = 1;
	gr = getgrnam(group);
	if (!yes && gr) {
		for (char **m = gr->gr_mem; m && *m; m++)
			if (strcmp(*m, member) == 0)
				yes = 1;
		pw = getpwnam(member);
		if (pw && pw->pw_gid == gr->gr_gid)
			yes = 1;
	}
	if (yes) {
		printf("yes %s is a member of %s\n", member, group);
		return 0;
	}
	printf("no %s is NOT a member of %s\n", member, group);
	return 67;
}

int
main(int argc, char **argv)
{
	const char *op = "read", *add = NULL, *del = NULL, *type = "user", *real = NULL;
	const char *gid = NULL, *member = NULL, *comment = NULL, *guid = NULL;
	int ch;

	while ((ch = getopt(argc, argv, "pqvo:u:P:n:r:c:i:g:a:d:t:m:")) != -1) {
		switch (ch) {
		case 'o': op = optarg; break;
		case 'r': real = optarg; break;
		case 'c': comment = optarg; break;
		case 'i': gid = optarg; break;
		case 'g': guid = optarg; break;
		case 'a': add = optarg; break;
		case 'd': del = optarg; break;
		case 't': type = optarg; break;
		case 'm': member = optarg; break;
		case 'n':
			if (strcmp(optarg, ".") != 0 && strcmp(optarg, "/Local/Default") != 0) {
				fprintf(stderr, "dseditgroup: there is no node %s, only the local one\n", optarg);
				return 64;
			}
			break;
		// root needs no credentials for the local node, and there is nothing to prompt for
		case 'p': case 'q': case 'v': case 'u': case 'P':
			break;
		default:
			usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc != 1)
		usage();
	if (strcmp(type, "user") != 0) {
		fprintf(stderr, "dseditgroup: members of type %s are not supported on PureDarwin\n", type);
		return 64;
	}

	if (strcmp(op, "read") == 0)
		return op_read(argv[0]);
	if (strcmp(op, "checkmember") == 0)
		return op_checkmember(argv[0], member);
	if (geteuid() != 0) {
		fprintf(stderr, "Operation failed with error: eDSPermissionError\n");
		return 1;
	}
	if (pda_lock() != 0) {
		fprintf(stderr, "dseditgroup: the account database can't be locked: %s\n", strerror(errno));
		return 1;
	}
	if (strcmp(op, "create") == 0) {
		int rc = op_create(argv[0], gid, real, comment, guid);
		if (rc == 0 && (add || del))
			rc = op_edit(argv[0], add, del, NULL, NULL, NULL);
		return rc;
	}
	if (strcmp(op, "delete") == 0)
		return op_delete(argv[0]);
	if (strcmp(op, "edit") == 0)
		return op_edit(argv[0], add, del, real, gid, comment);
	usage();
	return 64;
}
