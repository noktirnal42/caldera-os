#ifndef CALDERA_USER_H
#define CALDERA_USER_H
#include "abi.h"
typedef caldera_user_message message_t;

static inline int64_t caldera_syscall3(uint64_t nr, uint64_t a0, uint64_t a1, uint64_t a2) {
    register uint64_t x8 __asm__("x8") = nr;
    register uint64_t x0 __asm__("x0") = a0;
    register uint64_t x1 __asm__("x1") = a1;
    register uint64_t x2 __asm__("x2") = a2;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return (int64_t)x0;
}
static inline int64_t caldera_syscall5(uint64_t nr, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4) {
    register uint64_t x8 __asm__("x8") = nr;
    register uint64_t x0 __asm__("x0") = a0;
    register uint64_t x1 __asm__("x1") = a1;
    register uint64_t x2 __asm__("x2") = a2;
    register uint64_t x3 __asm__("x3") = a3;
    register uint64_t x4 __asm__("x4") = a4;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4) : "memory");
    return (int64_t)x0;
}
static inline int64_t sys_exit(int64_t code) { return caldera_syscall3(CALDERA_SYS_EXIT, (uint64_t)code, 0, 0); }
static inline int64_t sys_yield(void) { return caldera_syscall3(CALDERA_SYS_YIELD, 0, 0, 0); }
static inline int64_t sys_getpid(void) { return caldera_syscall3(CALDERA_SYS_GETPID, 0, 0, 0); }
static inline int64_t sys_send(uint64_t h, const message_t *m) { return caldera_syscall3(CALDERA_SYS_CHAN_SEND, h, (uint64_t)m, 0); }
static inline int64_t sys_recv(uint64_t h, message_t *m, uint64_t flags) { return caldera_syscall3(CALDERA_SYS_CHAN_RECV, h, (uint64_t)m, flags); }
static inline int64_t sys_print(const char *s, uint64_t n) { return caldera_syscall3(CALDERA_SYS_DEBUG_PRINT, (uint64_t)s, n, 0); }
static inline int64_t sys_spawn(const char *path, char *const argv[], uint64_t caps) { return caldera_syscall3(CALDERA_SYS_SPAWN, (uint64_t)path, (uint64_t)argv, caps); }
static inline int64_t sys_wait(int64_t pid, int64_t *status) { return caldera_syscall3(CALDERA_SYS_WAIT, (uint64_t)pid, (uint64_t)status, 0); }
static inline int64_t sys_open(const char *path, uint64_t flags) { return caldera_syscall3(CALDERA_SYS_OPEN, (uint64_t)path, flags, 0); }
static inline int64_t sys_close(int64_t fd) { return caldera_syscall3(CALDERA_SYS_CLOSE, (uint64_t)fd, 0, 0); }
static inline int64_t sys_read(int64_t fd, void *buf, uint64_t n) { return caldera_syscall3(CALDERA_SYS_READ, (uint64_t)fd, (uint64_t)buf, n); }
static inline int64_t sys_write(int64_t fd, const void *buf, uint64_t n) { return caldera_syscall3(CALDERA_SYS_WRITE, (uint64_t)fd, (uint64_t)buf, n); }
static inline int64_t sys_lseek(int64_t fd, int64_t off, int whence) { return caldera_syscall3(CALDERA_SYS_LSEEK, (uint64_t)fd, (uint64_t)off, (uint64_t)whence); }
static inline int64_t sys_fstat(int64_t fd, caldera_user_stat *st) { return caldera_syscall3(CALDERA_SYS_FSTAT, (uint64_t)fd, (uint64_t)st, 0); }
static inline int64_t sys_stat(const char *path, caldera_user_stat *st) { return caldera_syscall3(CALDERA_SYS_STAT, (uint64_t)path, (uint64_t)st, 0); }
static inline int64_t sys_readdir(int64_t fd, caldera_user_dirent *e) { return caldera_syscall3(CALDERA_SYS_READDIR, (uint64_t)fd, (uint64_t)e, 0); }
static inline int64_t sys_mkdir(const char *path) { return caldera_syscall3(CALDERA_SYS_MKDIR, (uint64_t)path, 0, 0); }
static inline int64_t sys_unlink(const char *path) { return caldera_syscall3(CALDERA_SYS_UNLINK, (uint64_t)path, 0, 0); }
static inline int64_t sys_pipe(int fds[2]) { return caldera_syscall3(CALDERA_SYS_PIPE, (uint64_t)fds, 0, 0); }
static inline int64_t sys_dup2(int64_t old_fd, int64_t new_fd) { return caldera_syscall3(CALDERA_SYS_DUP2, (uint64_t)old_fd, (uint64_t)new_fd, 0); }
static inline int64_t sys_chdir(const char *path) { return caldera_syscall3(CALDERA_SYS_CHDIR, (uint64_t)path, 0, 0); }
static inline int64_t sys_time(void) { return caldera_syscall3(CALDERA_SYS_TIME, 0, 0, 0); }
static inline int64_t sys_sleep(uint64_t ms) { return caldera_syscall3(CALDERA_SYS_SLEEP, ms, 0, 0); }
static inline int64_t sys_socket(int type) { return caldera_syscall3(CALDERA_SYS_SOCKET, (uint64_t)type, 0, 0); }
static inline int64_t sys_bind(int fd, uint64_t port) { return caldera_syscall3(CALDERA_SYS_BIND, (uint64_t)fd, port, 0); }
static inline int64_t sys_connect(int fd, uint64_t ip, uint64_t port) { return caldera_syscall3(CALDERA_SYS_CONNECT, (uint64_t)fd, ip, port); }
static inline int64_t sys_sendto(int fd, const void *buf, uint64_t len, uint64_t ip, uint64_t port) { return caldera_syscall5(CALDERA_SYS_SENDTO, (uint64_t)fd, (uint64_t)buf, len, ip, port); }
static inline int64_t sys_recvfrom(int fd, void *buf, uint64_t cap, caldera_sockaddr *from) { return caldera_syscall5(CALDERA_SYS_RECVFROM, (uint64_t)fd, (uint64_t)buf, cap, (uint64_t)from, 0); }
static inline int64_t sys_socktimeout(int fd, uint64_t ms) { return caldera_syscall3(CALDERA_SYS_SOCKTIMEOUT, (uint64_t)fd, ms, 0); }
static inline int64_t sys_listen(int fd, uint64_t port) { return caldera_syscall3(CALDERA_SYS_LISTEN, (uint64_t)fd, port, 0); }
static inline int64_t sys_accept(int fd) { return caldera_syscall3(CALDERA_SYS_ACCEPT, (uint64_t)fd, 0, 0); }
static inline int64_t sys_rename(const char *from, const char *to, uint64_t flags) { return caldera_syscall3(CALDERA_SYS_RENAME, (uint64_t)from, (uint64_t)to, flags); }
static inline int64_t sys_install_list(caldera_install_disks *d) { return caldera_syscall3(CALDERA_SYS_INSTALL, CALDERA_INSTALL_LIST, 0, (uint64_t)d); }
static inline int64_t sys_install_start(uint64_t index) { return caldera_syscall3(CALDERA_SYS_INSTALL, CALDERA_INSTALL_START, index, 0); }
static inline int64_t sys_install_status(caldera_install_status *st) { return caldera_syscall3(CALDERA_SYS_INSTALL, CALDERA_INSTALL_STATUS, 0, (uint64_t)st); }
static inline int64_t sys_sysinfo(caldera_sysinfo *si) { return caldera_syscall3(CALDERA_SYS_SYSINFO, CALDERA_SYSINFO_INFO, 0, (uint64_t)si); }
static inline int64_t sys_procinfo(uint64_t index, caldera_procinfo *pi) { return caldera_syscall3(CALDERA_SYS_SYSINFO, CALDERA_SYSINFO_PROC, index, (uint64_t)pi); }   /* 1 filled, 0 past the end */
static inline int64_t sys_kill(uint64_t pid) { return caldera_syscall3(CALDERA_SYS_KILL, pid, 0, 0); }
static inline int64_t sys_getrandom(void *buf, uint64_t len, uint64_t flags) { return caldera_syscall3(CALDERA_SYS_GETRANDOM, (uint64_t)buf, len, flags); }
static inline int64_t sys_poll(caldera_pollfd *fds, uint64_t n, int64_t timeout_ms) { return caldera_syscall3(CALDERA_SYS_POLL, (uint64_t)fds, n, (uint64_t)timeout_ms); }
static inline int64_t sys_openpty(int fds[2]) { return caldera_syscall3(CALDERA_SYS_OPENPTY, (uint64_t)fds, 0, 0); }
static inline int64_t sys_setfg(int slave_fd, uint64_t pid) { return caldera_syscall3(CALDERA_SYS_SETFG, (uint64_t)slave_fd, pid, 0); }
static inline int64_t sys_bootslot(uint64_t op, uint64_t a1, uint64_t a2) { return caldera_syscall3(CALDERA_SYS_BOOTSLOT, op, a1, a2); }
static inline int64_t sys_clock_get(caldera_clock_info *ci) { return caldera_syscall3(CALDERA_SYS_CLOCK, CALDERA_CLOCK_GET, (uint64_t)ci, 0); }
static inline int64_t sys_clock_get_us(caldera_clock_info *ci) { return sys_clock_get(ci); }
static inline int64_t sys_clock_adjust(int64_t delta_us, uint64_t source) { return caldera_syscall3(CALDERA_SYS_CLOCK, CALDERA_CLOCK_ADJUST, (uint64_t)delta_us, source); }
static inline int64_t sys_clock_info(caldera_time_info *ti) { return caldera_syscall3(CALDERA_SYS_CLOCK, CALDERA_CLOCK_INFO, (uint64_t)ti, 0); }
static inline int64_t sys_clock_setzone(const void *tzif, uint64_t len) { return caldera_syscall3(CALDERA_SYS_CLOCK, CALDERA_CLOCK_SETZONE, (uint64_t)tzif, len); }
static inline int64_t sys_clock_leapnote(uint64_t li) { return caldera_syscall3(CALDERA_SYS_CLOCK, CALDERA_CLOCK_LEAPNOTE, li, 0); }
static inline int64_t sys_clock_zoneat(caldera_zone_query *q) { return caldera_syscall3(CALDERA_SYS_CLOCK, CALDERA_CLOCK_ZONEAT, (uint64_t)q, 0); }
static inline int64_t sys_window(uint64_t op, uint64_t a1, uint64_t a2, uint64_t a3) { return caldera_syscall5(CALDERA_SYS_WINDOW, op, a1, a2, a3, 0); }
static inline int64_t sys_sendto6(int64_t fd, const void *buf, uint64_t len, const caldera_sockaddr6 *to) { return caldera_syscall5(CALDERA_SYS_SENDTO6, (uint64_t)fd, (uint64_t)buf, len, (uint64_t)to, 0); }
static inline int64_t sys_recvfrom6(int64_t fd, void *buf, uint64_t cap, caldera_sockaddr6 *from) { return caldera_syscall5(CALDERA_SYS_RECVFROM6, (uint64_t)fd, (uint64_t)buf, cap, (uint64_t)from, 0); }
static inline int64_t sys_connect6(int64_t fd, const caldera_sockaddr6 *to) { return caldera_syscall3(CALDERA_SYS_CONNECT6, (uint64_t)fd, (uint64_t)to, 0); }
static inline int64_t sys_ping6(const uint8_t dst[16], uint64_t timeout_ms) { return caldera_syscall3(CALDERA_SYS_PING6, (uint64_t)dst, timeout_ms, 0); }
static inline int64_t sys_netinfo6(caldera_net6_info *info) { return caldera_syscall3(CALDERA_SYS_NETINFO6, (uint64_t)info, 0, 0); }
static inline int64_t sys_clock_set(int64_t unix_us, uint64_t source) { return caldera_syscall3(CALDERA_SYS_CLOCK, CALDERA_CLOCK_SET, (uint64_t)unix_us, source); }
static inline int64_t sys_getcwd(char *buf, uint64_t size) { return caldera_syscall3(CALDERA_SYS_GETCWD, (uint64_t)buf, size, 0); }
static inline void print(const char *s) { uint64_t n = 0; while (s[n]) ++n; sys_print(s, n); }
#endif
