/*
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 *
 * The few libedit calls units makes, over plain fgets, PureDarwin has no libedit yet.
 */
#ifndef PD_HISTEDIT_H
#define PD_HISTEDIT_H

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct pd_editline {
	const char *(*prompt)(struct pd_editline *);
	char buf[1024];
} EditLine;
typedef int History;
typedef int HistEvent;

enum { EL_PROMPT = 1, EL_EDITOR, EL_SIGNAL, EL_HIST, H_SETSIZE, H_ENTER };

static EditLine pd_editline;
static History pd_history = 1;

static inline History *history_init(void) { return &pd_history; }
static inline void history_end(History *h) { (void)h; }
static inline int history(History *h, HistEvent *e, int op, ...) { (void)h; (void)e; (void)op; return 0; }
static inline EditLine *el_init(const char *p, FILE *i, FILE *o, FILE *e) { (void)p; (void)i; (void)o; (void)e; return &pd_editline; }
static inline void el_end(EditLine *e) { (void)e; }
static inline int el_source(EditLine *e, const char *f) { (void)e; (void)f; return 0; }

static inline int
el_set(EditLine *e, int op, ...)
{
	va_list ap;

	if (op == EL_PROMPT) {
		va_start(ap, op);
		e->prompt = va_arg(ap, const char *(*)(EditLine *));
		va_end(ap);
	}
	return 0;
}

static inline const char *
el_gets(EditLine *e, int *n)
{
	if (e->prompt != NULL) {
		fputs(e->prompt(e), stdout);
		fflush(stdout);
	}
	if (fgets(e->buf, sizeof(e->buf), stdin) == NULL) {
		*n = 0;
		return NULL;
	}
	*n = (int)strlen(e->buf);
	return e->buf;
}

#endif
