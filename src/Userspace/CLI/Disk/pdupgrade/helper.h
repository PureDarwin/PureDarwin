// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PREVIOUS "Previous System"
#define WORK     ".pd-upgrade"

void die(const char *what, const char *path) __attribute__((noreturn));
void fail(const char *what, const char *path) __attribute__((noreturn));
// DIR/NAME, a path that does not fit stops everything, a cut one would name another file
char *join(char *out, const char *dir, const char *name);
// one line for the report
void report(const char *what, const char *rel);

// what is the person's, files.c
int cmd_files(int argc, char **argv);
// the names at the top change places, switch.c
int cmd_switch(const char *cmd, const char *root);
// the partition table, table.c
int cmd_table(int argc, char **argv);
