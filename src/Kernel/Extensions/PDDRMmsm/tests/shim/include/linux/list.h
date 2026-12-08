// linux/list.h for the host tests: the doubly linked list pd_msm_sync.c keeps its fences on
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_SHIM_LIST_H
#define PD_MSM_SHIM_LIST_H

struct list_head { struct list_head *next, *prev; };

#define LIST_HEAD(name)         struct list_head name = { &(name), &(name) }
static inline void INIT_LIST_HEAD(struct list_head *h) { h->next = h->prev = h; }
static inline bool list_empty(const struct list_head *h) { return (h->next == h); }

static inline void
list_add_tail(struct list_head *e, struct list_head *h)
{
    e->prev = h->prev;
    e->next = h;
    h->prev->next = e;
    h->prev = e;
}

static inline void
list_add(struct list_head *e, struct list_head *h)
{
    e->next = h->next;
    e->prev = h;
    h->next->prev = e;
    h->next = e;
}

static inline void
list_del(struct list_head *e)
{
    e->prev->next = e->next;
    e->next->prev = e->prev;
    e->next = e->prev = NULL;
}

static inline void
list_del_init(struct list_head *e)
{
    e->prev->next = e->next;
    e->next->prev = e->prev;
    INIT_LIST_HEAD(e);
}

static inline void
list_move_tail(struct list_head *e, struct list_head *h)
{
    list_del_init(e);
    list_add_tail(e, h);
}

#define list_entry(p, t, m)     container_of(p, t, m)
#define list_for_each_entry_safe(pos, n, head, m) \
    for (pos = list_entry((head)->next, __typeof__(*pos), m), \
         n = list_entry(pos->m.next, __typeof__(*pos), m); \
         &pos->m != (head); \
         pos = n, n = list_entry(n->m.next, __typeof__(*n), m))

#endif
