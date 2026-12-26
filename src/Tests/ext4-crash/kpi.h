/* kpi.h - what the loads use of the fake KPI: vnops as calls, built against the xnu headers */
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef E4H_KPI_H
#define E4H_KPI_H
struct wargs { int id; vnode_t dir; };
extern struct mount themount;
extern vnode_t rootvp;
extern int kpi_reclaim_pct;       // chance that an unreferenced vnode is reclaimed at once
void vrele(vnode_t v);
void x_open(vnode_t v);
void x_close(vnode_t v);
int  x_lookup(vnode_t dvp, const char *name, vnode_t *vpp);
int  x_create(vnode_t dvp, const char *name, int dir, vnode_t *vpp);
int  x_write(vnode_t vp, off_t off, const void *data, int len);
int  x_writeall(vnode_t vp, off_t off, const void *data, int len);
int  x_append(vnode_t vp, const void *data, int len);
int  x_read(vnode_t vp, off_t off, void *data, int len, int *got);
int  x_fsync(vnode_t vp);
int  x_sync(void);
int  kpi_stopped(void);           // the file system takes no more writes
void x_push(vnode_t vp);
int  x_mstore(vnode_t vp, off_t off, const void *data, int len);
int  x_remove(vnode_t dvp, const char *name);
int  x_removevp(vnode_t dvp, vnode_t vp, const char *name);
int  x_rmdir(vnode_t dvp, const char *name);
int  x_rmdirvp(vnode_t dvp, vnode_t vp, const char *name);
int  x_symlink(vnode_t dvp, const char *name, const char *target);
int  x_readlink(vnode_t vp, char *buf, int cap, int *got);
int  x_link(vnode_t vp, vnode_t dvp, const char *name);
int  x_setsize(vnode_t vp, uint64_t size);
int  x_setxattr(vnode_t vp, const char *name, const void *data, int len);
int  x_getxattr(vnode_t vp, const char *name, void *data, int cap, int *got);
int  x_removexattr(vnode_t vp, const char *name);
int  x_listxattr(vnode_t vp, char *buf, int cap, int *got);
int  x_rename(vnode_t dvp, const char *from, const char *to);
int  x_rename2(vnode_t fdvp, const char *from, vnode_t tdvp, const char *to);
int  x_renamevp(vnode_t fdvp, vnode_t fvp, const char *from, vnode_t tdvp, vnode_t tvp, const char *to);
int  x_stat(vnode_t vp, uint64_t *size, uint32_t *nlink, unsigned *uid);
int  x_create_id(vnode_t dvp, const char *name, int dir, unsigned uid, vnode_t *vpp);
int  x_symlink_id(vnode_t dvp, const char *name, const char *target, unsigned uid);
int  x_getattr(vnode_t vp);
int  x_readdir(vnode_t dvp, off_t *off, char *buf, int cap, int *got, int *eof);
int  x_type(vnode_t vp);
void fill(char *buf, int len, unsigned seed);
void ru_check(int e, const char *what);
extern int nops_per_writer, kpi_seed, kpi_full_pct, kpi_load;
void model_writer(void *w);       // loads.c
void race_writer(void *w);
void fresh_writer(void *w);
int  fresh_verify(int writers);
void names_writer(void *w);
void names_result(vnode_t dir);
extern const char *kpi_names;
void append_load(vnode_t dir, int threads);
void below_load(vnode_t dir, int rounds);
int  model_verify(int writers);
extern int kpi_fault;
#endif
