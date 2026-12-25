/* host.h - the libc side of the ext4 crash harness, plain types only */
#ifndef E4H_HOST_H
#define E4H_HOST_H
void *host_malloc(unsigned long n, int zero);
void  host_free(void *p);
void  host_log(const char *fmt, __builtin_va_list ap);
void  host_print(const char *msg);
void  host_die(const char *msg);
unsigned long long host_now_us(void);
void  host_usleep(unsigned us);
void *host_self(void);
/* locks: opaque handles */
void *host_mtx_new(int recursive);
void  host_mtx_free(void *m);
void  host_mtx_lock(void *m);
int   host_mtx_trylock(void *m);
void  host_mtx_unlock(void *m);
void *host_cv_wait_on(void *m, void *event);   /* sleep on event, m held */
void  host_cv_timedwait(void *m, void *event, unsigned long long until_us);
void  host_cv_wakeup(void *m, void *event, int one);
void *host_rw_new(void);
void  host_rw_rd(void *l);
void  host_rw_wr(void *l);
void  host_rw_unlock(void *l);
void *host_thread(void (*fn)(void *), void *arg);
void  host_join(void *t);
void  host_thread_exit(void);
/* device */
int   host_dev_read(unsigned long long off, void *buf, unsigned len);
int   host_dev_write(unsigned long long off, const void *buf, unsigned len);
int   host_dev_flush(void);
void *host_io(int kind, unsigned long long off, void *buf, unsigned len, int fast);
int   host_io_wait(void *r);       /* nonzero: past the end of the device */
unsigned long long host_dev_size(void);
void  host_arm(void);              /* E4H_FAULT_*: start counting */
extern int host_armed, host_faulted, host_gone; /* that I/O error has been, the device went away with it */
void  host_marker(const char *name, const void *data, unsigned len);
void  host_stat(const char *name, unsigned long long v);
void  host_lat(int op, unsigned long long us);
unsigned host_rand(void);
/* the model load's history, from the event log: e4h verify */
int   host_history(int i, const char **name, const void **data, unsigned *len);
#endif
