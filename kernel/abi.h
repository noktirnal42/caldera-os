#ifndef CALDERA_ABI_H
#define CALDERA_ABI_H
#include <stdint.h>
/* Kernel/user ABI shared by the kernel and user programs. AArch64 `svc #0`: syscall number in x8,
 * arguments in x0-x5, result in x0 (negative = error). All other registers are preserved. */
enum {
    CALDERA_SYS_EXIT = 1,         /* (code) */
    CALDERA_SYS_YIELD = 2,        /* () */
    CALDERA_SYS_GETPID = 3,       /* () */
    CALDERA_SYS_DEBUG_PRINT = 4,  /* (ptr, len) needs the debug capability */
    CALDERA_SYS_CHAN_SEND = 5,    /* (handle, message*) 0, or E_AGAIN when the channel is full */
    CALDERA_SYS_CHAN_RECV = 6,    /* (handle, message*, flags) 0, or E_AGAIN when empty and not CALDERA_RECV_WAIT */
    CALDERA_SYS_SPAWN = 7,        /* (path*, arg, caps) child pid > 0; needs CALDERA_CAP_SPAWN; caps are masked by the caller's own */
    CALDERA_SYS_WAIT = 8,         /* (pid, int64* status) 0 if the child exited (status = its exit code), 1 if it was killed by a fault (status = ESR) */
    CALDERA_SYS_OPEN = 9,         /* (path*, flags) fd */
    CALDERA_SYS_CLOSE = 10,       /* (fd) */
    CALDERA_SYS_READ = 11,        /* (fd, buf*, len) bytes read; 0 at end of file */
    CALDERA_SYS_WRITE = 12,       /* (fd, buf*, len) bytes written */
    CALDERA_SYS_LSEEK = 13,       /* (fd, offset, whence) new offset */
    CALDERA_SYS_FSTAT = 14,       /* (fd, caldera_user_stat*) */
    CALDERA_SYS_STAT = 15,        /* (path*, caldera_user_stat*) */
    CALDERA_SYS_READDIR = 16,     /* (fd, caldera_user_dirent*) 1 if an entry was returned, 0 at the end */
    CALDERA_SYS_MKDIR = 17,       /* (path*) */
    CALDERA_SYS_UNLINK = 18,      /* (path*) a file or an empty directory */
    CALDERA_SYS_PIPE = 19,        /* (int32 fds[2*]) fds[0] reads, fds[1] writes */
    CALDERA_SYS_DUP2 = 20,        /* (old, new) */
    CALDERA_SYS_CHDIR = 21,       /* (path*) change the working directory */
    CALDERA_SYS_GETCWD = 22,      /* (buf*, size) length of the working directory; E_INVAL if it does not fit */
    CALDERA_SYS_TIME = 23,        /* () milliseconds since the scheduler started (monotonic) */
    CALDERA_SYS_SLEEP = 24,       /* (milliseconds) sleep at least that long (at most one hour per call); E_INVAL beyond that */
    CALDERA_SYS_SOCKET = 25,      /* (type) a socket descriptor: CALDERA_SOCK_UDP or CALDERA_SOCK_TCP; needs CALDERA_CAP_NET */
    CALDERA_SYS_BIND = 26,        /* (fd, port) UDP: receive datagrams sent to this port */
    CALDERA_SYS_CONNECT = 27,     /* (fd, ipv4, port) TCP: connect and wait; ipv4 is a host-order integer (10.0.2.2 = 0x0A000202) */
    CALDERA_SYS_SENDTO = 28,      /* (fd, buf*, len, ipv4, port) UDP datagram, at most 1472 bytes */
    CALDERA_SYS_RECVFROM = 29,    /* (fd, buf*, cap, caldera_sockaddr* or 0) the next UDP datagram's length; waits up to the socket timeout */
    CALDERA_SYS_SOCKTIMEOUT = 30, /* (fd, milliseconds) how long blocking calls on this socket wait (default 30000; 0 = no limit) */
    CALDERA_SYS_LISTEN = 31,      /* (fd, port) TCP: accept connections on this port (one waiting connection at a time) */
    CALDERA_SYS_ACCEPT = 32,      /* (fd) wait for a connection; returns a new socket descriptor for it (the listening one keeps listening) */
    CALDERA_SYS_GETRANDOM = 34,   /* (buf*, len, flags) fills up to 256 random bytes and returns the count; E_NORANDOM until the kernel holds a hardware seed unless CALDERA_GRND_WEAK; see docs/RANDOM.md */
    CALDERA_SYS_POLL = 35,        /* (caldera_pollfd* fds, nfds <= 32 (CALDERA_MAX_FDS), timeout_ms) waits until a descriptor is ready; returns how many have revents set, 0 on timeout. timeout 0 = just look, -1 = no limit, otherwise at most one hour. Regular files are always ready. */
    CALDERA_SYS_OPENPTY = 36,     /* (int32 fds[2]*) a pseudo-terminal pair: fds[0] is the master (the terminal emulator / remote side), fds[1] the slave (stdin/stdout of the program). Slave input has the console line discipline; Ctrl-C (0x03) written to the master interrupts the slave's foreground process. */
    CALDERA_SYS_SETFG = 37,       /* (slave_fd, pid) the process Ctrl-C on that terminal ends: a child of the caller, or 0 for none. */
    CALDERA_SYS_BOOTSLOT = 38,    /* (op, arg1, arg2) A/B kernel slots on the EFI System Partition; needs CALDERA_CAP_BOOT. op 0 STATUS (arg1: caldera_bootslot_status*), op 1 STAGE (arg1: path of a kernel file, arg2: trial boots 1-9): copy it into the inactive slot and put that slot on trial, op 2 CONFIRM: if this boot is a trial boot, make this kernel the active one. Returns 0/1 or a CALDERA_E_* error (E_NOSYS: no ESP access). */
    CALDERA_SYS_CLOCK = 39,       /* (op, arg) op 0 GET (arg: caldera_clock_info*): the wall clock (UTC, microsecond resolution) and its source; op 1 SET (arg: unix microseconds; the source is CLOCK_NTP or CLOCK_MANUAL, passed in the third argument) needs CALDERA_CAP_TIME. E_INVAL for a time outside 2024-2100. Further ops (see caldera_time_info below): 2 ADJUST (arg: signed microseconds the clock is behind; third: source 2 or 3; needs CALDERA_CAP_TIME): small errors are slewed at up to 500 ppm, errors over 128 ms stepped; returns 1 slewing, 0 stepped. 3 INFO (arg: caldera_time_info*). 4 SETZONE (arg: a TZif file, third: its length; needs CAP_TIME): the time zone used for local time. 5 LEAPNOTE (arg: a leap indicator 0-3 from an AUTHENTICATED time server; needs CAP_TIME). 6 ZONEAT (arg: caldera_zone_query*): the zone rules at any instant. */
    CALDERA_SYS_SENDTO6 = 41,     /* (fd, buf*, len, caldera_sockaddr6*) an IPv6 UDP datagram (socket type CALDERA_SOCK_UDP6), at most 1232 bytes */
    CALDERA_SYS_RECVFROM6 = 42,   /* (fd, buf*, cap, caldera_sockaddr6* or 0) the next IPv6 UDP datagram's length; waits up to the socket timeout */
    CALDERA_SYS_PING6 = 43,       /* (dst[16]*, timeout_ms <= 60000) an ICMPv6 echo to that address: the round trip in milliseconds, E_TIMEDOUT if no reply; needs CALDERA_CAP_NET */
    CALDERA_SYS_NETINFO6 = 44,    /* (caldera_net6_info*) the system's IPv6 addresses */
    CALDERA_SYS_CONNECT6 = 45,    /* (fd, caldera_sockaddr6*) TCP over IPv6: connect and wait (the socket is a CALDERA_SOCK_TCP one; read, write and close work as for IPv4) */
    CALDERA_SYS_WINDOW = 40,      /* (op, a1, a2, a3) windows on the desktop; needs CALDERA_CAP_GUI. op 0 CREATE (a1: width, a2: height, a3: title string): returns a window id; op 1 PRESENT (a1: id, a2: width*height 32-bit 0xRRGGBB pixels): copy the picture in; op 2 EVENT (a1: id, a2: caldera_win_event*, a3: milliseconds to wait for one, 0 = do not wait, at most one minute): 1 if an event was returned, 0 if none, E_BADHANDLE if the window is gone (closed by the user); op 3 CLOSE (a1: id). */
    CALDERA_SYS_RENAME = 46,      /* (old*, new*, flags) move or rename a file or directory; `new` must not exist unless flags has CALDERA_RENAME_REPLACE (then an existing file is replaced; not atomic: the old target is removed first). Descriptors open on the object keep working. */
    CALDERA_SYS_INSTALL = 48,     /* (op, arg, buf*) the installer; needs CALDERA_CAP_INSTALL. op 0 LIST (buf: caldera_install_disks): the blank, writable disks the system could be installed on. op 1 START (arg: a disk index from LIST): erase that disk and install the running system onto it in the background; E_AGAIN if one is running, E_INVAL if the disk is no longer a candidate. op 2 STATUS (buf: caldera_install_status): progress of the running or last installation. */
    CALDERA_SYS_SYSINFO = 47,     /* (op, arg, buf*) op 0 SYSINFO: fills caldera_sysinfo. op 1 PROCINFO: arg = index among the existing processes, fills caldera_procinfo, returns 1, or 0 past the end */
    CALDERA_SYS_KILL = 33         /* (pid) end a running child of the caller; wait() then reports it as killed. E_NOCHILD if it is not one, E_AGAIN if it is inside the kernel doing work that cannot be abandoned (try again) */
};
#define CALDERA_SLEEP_MAX_MS 3600000ull
#define CALDERA_E_BADHANDLE (-1)  /* no such handle */
#define CALDERA_E_PERM (-2)       /* the handle lacks the needed right, or the process lacks the capability */
#define CALDERA_E_FAULT (-3)      /* a pointer argument is not (fully) accessible user memory */
#define CALDERA_E_NOSYS (-4)
#define CALDERA_E_AGAIN (-5)      /* would block */
#define CALDERA_E_INVAL (-6)
#define CALDERA_E_NOCHILD (-7)    /* wait: no such child of the caller */
#define CALDERA_E_NOENT (-8)      /* spawn: no such file, or not a loadable executable */
#define CALDERA_E_NOMEM (-9)      /* spawn: out of memory or process slots */
#define CALDERA_E_EXIST (-10)
#define CALDERA_E_ISDIR (-11)
#define CALDERA_E_NOTDIR (-12)
#define CALDERA_E_MFILE (-13)     /* too many open files in this process, or in the system */
#define CALDERA_E_PIPE (-14)      /* write to a pipe nobody reads */
#define CALDERA_E_IO (-15)
#define CALDERA_E_NOSPC (-16)
#define CALDERA_E_NAMETOOLONG (-17)
#define CALDERA_E_TIMEDOUT (-18)  /* a socket operation waited too long */
#define CALDERA_E_CONNREFUSED (-19) /* TCP connection refused or reset */
#define CALDERA_E_NONET (-20)     /* no network interface is configured */
#define CALDERA_E_NORANDOM (-21)  /* getrandom: the kernel has no hardware-seeded generator (no virtio-rng); use CALDERA_GRND_WEAK only for non-secret data */
#define CALDERA_GRND_WEAK 1u      /* getrandom flag: accept output not backed by a hardware seed. Never use it for keys, nonces that must be unpredictable, or challenges. */
#define CALDERA_GETRANDOM_MAX 256u
#define CALDERA_POLLIN 1u         /* poll events/revents: data (or end of stream, or a pending connection) can be read without blocking */
#define CALDERA_POLLOUT 4u        /* ... a write will accept at least one byte */
#define CALDERA_POLLERR 8u        /* revents only: the descriptor is in error (write to a pipe nobody reads, a reset connection) */
#define CALDERA_POLLHUP 16u       /* revents only: the other end is gone */
#define CALDERA_POLLNVAL 32u      /* revents only: not an open descriptor */
typedef struct { int32_t fd; int16_t events, revents; } caldera_pollfd;   /* a negative fd is ignored */
#define CALDERA_RIGHT_SEND 1u
#define CALDERA_RIGHT_RECV 2u
#define CALDERA_RECV_WAIT 1u
#define CALDERA_PROC_HANDLES 8u
#define CALDERA_CAP_DEBUG 1u      /* process flag: may use DEBUG_PRINT */
#define CALDERA_CAP_SPAWN 2u      /* process flag: may start other programs */
#define CALDERA_CAP_NET 4u        /* process flag: may create sockets */
#define CALDERA_CAP_BOOT 8u       /* process flag: may stage and confirm kernels (BOOTSLOT) */
#define CALDERA_CAP_TIME 16u      /* process flag: may set the wall clock */
#define CALDERA_CAP_GUI 32u       /* process flag: may open windows on the desktop */
#define CALDERA_CAP_SHELL 64u
#define CALDERA_CAP_INSTALL 256u  /* process flag: may erase a blank disk and install the system on it (INSTALL) */
#define CALDERA_CAP_SCREEN 128u   /* process flag: may read the screen's pixels (window ops SNAPSHOT and READ; no window needed) */     /* process flag: may be the desktop's top bar or dock (window roles BAR and DOCK) */
#define CALDERA_WIN_CREATE 0u
#define CALDERA_WIN_PRESENT 1u
#define CALDERA_WIN_EVENT 2u
#define CALDERA_WIN_CLOSE 3u
#define CALDERA_WIN_MAP 5u         /* (id): map the window's picture into the program's address space and return its address: 32-bit 0xRRGGBB pixels, width*height of them, row after row with no padding; drawing there needs no PRESENT copy (PRESENT with a null pointer just says "redraw"). A RESIZE or closing the window unmaps it. */
#define CALDERA_WIN_RESIZE 4u      /* (id, width, height): a new picture size (after a CALDERA_WINEV_RESIZE event, or for the program's own reasons) */
#define CALDERA_WIN_SNAPSHOT 7u    /* (): copies the whole composed screen (what is on the display, without the pointer) into a kernel buffer at one instant and returns width << 16 | height; needs CALDERA_CAP_SCREEN. The snapshot belongs to the caller until another process takes one */
#define CALDERA_WIN_READ 8u        /* (y0, rows, buf*): copies `rows` scanlines of the caller's snapshot starting at row y0 into buf as 0xRRGGBB words (width x rows of them, no padding); returns the rows copied; needs CALDERA_CAP_SCREEN */
#define CALDERA_WIN_ROLE 6u        /* (id, role, pos): the window's job on the desktop. role: CALDERA_WINROLE_*. pos = (x & 0xFFFF) | y << 16, signed 16-bit halves, used by POPUP only (screen coordinates of its top-left corner). BAR and DOCK need CALDERA_CAP_SHELL (E_PERM otherwise) and are refused (E_EXIST) while another window holds the role; NORMAL gives the window back to the user. */
enum { CALDERA_WINROLE_NORMAL = 0, CALDERA_WINROLE_BAR = 1, CALDERA_WINROLE_DOCK = 2, CALDERA_WINROLE_POPUP = 3, CALDERA_WINROLE_MODAL = 4 };
/* Events (CALDERA_WIN_EVENT fills caldera_win_event: kind, x, y relative to the window picture, button_or_key, mods). DOWN/UP: button in button_or_key. KEY: the key (input_core.h codes: ASCII or INPUT_KEY_*).
 * SCROLL: the window under the pointer; button_or_key = steps (+ away from the user). FOCUS: button_or_key 1 = gained, 0 = lost. CLOSE: the user asked to close the window (close box; or a popup was dismissed by a click
 * elsewhere): the program should exit or close it. A close box clicked again while a request is pending closes the window by force, so a stuck program can always be dismissed. */
enum { CALDERA_WINEV_MOVE = 1, CALDERA_WINEV_DOWN = 2, CALDERA_WINEV_UP = 3, CALDERA_WINEV_KEY = 4, CALDERA_WINEV_RESIZE = 5, CALDERA_WINEV_SCROLL = 6, CALDERA_WINEV_FOCUS = 7, CALDERA_WINEV_CLOSE = 8 };
typedef struct { uint32_t kind; int32_t x, y, button_or_key; uint32_t mods; } caldera_win_event;   /* x, y relative to the window's picture; key: ASCII or the INPUT_KEY_* codes */
#define CALDERA_CLOCK_GET 0u
#define CALDERA_CLOCK_SET 1u
typedef struct { uint64_t seconds; uint32_t micros, source; } caldera_clock_info;   /* source: 0 never set, 1 RTC, 2 NTP, 3 manual */
#define CALDERA_CLOCK_ADJUST 2u
#define CALDERA_CLOCK_INFO 3u
#define CALDERA_CLOCK_SETZONE 4u
#define CALDERA_CLOCK_LEAPNOTE 5u
#define CALDERA_CLOCK_ZONEAT 6u
#define CALDERA_ZONE_MAX 16384u                       /* largest TZif file SETZONE takes */
/* Everything about the time now: UTC (Unix, microsecond; during an inserted leap second it stands at xx:59:59.999999 and flags has TIME_LEAP_NOW), TAI (continuous,
 * TAI-UTC seconds ahead of UTC), the correction still being slewed in, and the local time zone's offset, DST flag and abbreviation at this instant. */
typedef struct { uint64_t seconds; uint32_t micros, source; int64_t tai_us; int32_t tai_minus_utc, utoff; uint32_t flags; int32_t isdst; int64_t slew_us; char abbr[8]; } caldera_time_info;
#define CALDERA_TIME_LEAP_NOW 1u                      /* a leap second is being inserted: display :60 */
#define CALDERA_TIME_LEAP_INSERT 2u                   /* an insertion is scheduled for the coming UTC midnight */
#define CALDERA_TIME_LEAP_DELETE 4u                   /* a deletion is scheduled */
#define CALDERA_TIME_SLEWING 8u
#define CALDERA_TIME_LEAP_STALE 16u                   /* the built-in leap-second table is past its expiry: leap seconds after it are unknown unless announced */
typedef struct { int64_t unix_seconds; int32_t utoff, isdst; char abbr[8]; } caldera_zone_query;
#define CALDERA_BOOT_STATUS 0u
#define CALDERA_BOOT_STAGE 1u
#define CALDERA_BOOT_CONFIRM 2u
#define CALDERA_BOOT_STAGE_LOADER 3u      /* (op 3, arg1 path on the system disk): write a verified boot-loader image to \EFI\BOOT\BOOTAA64.EFI, keeping a backup at \EFI\BOOT\BOOTAA64.BAK. */
typedef struct { uint32_t esp_available, running_trial, tries, reserved; char running, active, trial, failed; } caldera_bootslot_status;
#define CALDERA_SOCK_UDP 1
#define CALDERA_SOCK_TCP 2
#define CALDERA_SOCK_UDP6 3
#define CALDERA_SOCK6_UDP_MAX 1232u
typedef struct { uint8_t ip[16]; uint32_t port; } caldera_sockaddr6;
typedef struct { uint8_t global[16], link_local[16], router[16]; uint32_t have_global, have_router; } caldera_net6_info;
#define CALDERA_SOCK_UDP_MAX 1472u
typedef struct { uint32_t ip, port; } caldera_sockaddr;
#define CALDERA_PATH_MAX 128u
#define CALDERA_DEBUG_MAX 200u

#define CALDERA_O_RDONLY 0u
#define CALDERA_O_WRONLY 1u
#define CALDERA_O_RDWR 2u
#define CALDERA_O_ACCMODE 3u
#define CALDERA_O_CREAT 0x40u
#define CALDERA_O_EXCL 0x80u
#define CALDERA_O_TRUNC 0x200u
#define CALDERA_O_APPEND 0x400u
#define CALDERA_O_DIRECTORY 0x10000u
#define CALDERA_SEEK_SET 0
#define CALDERA_SEEK_CUR 1
#define CALDERA_SEEK_END 2
#define CALDERA_MAX_FDS 32u
#define CALDERA_MAX_ARGS 16u
#define CALDERA_ARGS_BYTES 1024u
/* mtime / ctime: seconds since 1970 (UTC; the volume keeps no zone), 2-second resolution, 0 when the object has none (pipes, the console, the root). */
typedef struct { uint64_t size; uint32_t is_dir, reserved; int64_t mtime, ctime; } caldera_user_stat;
typedef struct { uint32_t size, is_dir; int64_t mtime; char name[256]; } caldera_user_dirent;
#define CALDERA_RENAME_REPLACE 1u
/* Version of this interface. It only grows by appending (new syscalls, new trailing struct fields, new flag bits); a program that checks
 * `abi_version >= N` for what it uses keeps working. 1 = syscalls 1-45; 2 = adds RENAME, SYSINFO, timestamps in stat/readdir. 3 = adds INSTALL. */
#define CALDERA_ABI_VERSION 3u
#define CALDERA_SYSCALL_MAX 48u                 /* the highest syscall number; tools/check-docs.py keeps docs and this in step with the enum above */
#define CALDERA_INSTALL_LIST 0
#define CALDERA_INSTALL_START 1
#define CALDERA_INSTALL_STATUS 2
#define CALDERA_INSTALL_MAX_DISKS 4
typedef struct { uint32_t index, mib; uint64_t sectors; } caldera_install_disk;
typedef struct { uint32_t count, reserved; caldera_install_disk disk[CALDERA_INSTALL_MAX_DISKS]; } caldera_install_disks;
/* state: 0 idle, 1 running, 2 done, 3 failed. stage: 1 layout, 2 partition table, 3 format, 4 mount, 5 copying the EFI System Partition, 6 copying the system volume, 7 checking. error/detail: the installer's and the driver's error numbers when failed; failed: the path being copied. */
typedef struct { uint32_t state, stage; uint32_t files, dirs; uint64_t bytes; int32_t error, detail; char failed[64]; } caldera_install_status;
#define CALDERA_SYSINFO_INFO 0
#define CALDERA_SYSINFO_PROC 1
typedef struct {
    uint32_t abi_version, syscall_max;          /* CALDERA_ABI_VERSION and the highest syscall number the kernel knows */
    uint64_t uptime_ms, mem_total, mem_free;    /* bytes of managed RAM */
    uint32_t procs_max, procs_used, windows_max, fds_max;
    uint32_t cpus, reserved;
    uint32_t screen_w, screen_h;                /* the desktop's size in pixels (0 without a desktop) */
} caldera_sysinfo;
#define CALDERA_PROC_NAME 24u
typedef struct { uint32_t pid, ppid, state, caps; uint64_t mem_bytes; char name[CALDERA_PROC_NAME]; } caldera_procinfo;   /* state: 1 running, 2 exited, 3 faulted, 4 killed (not yet reaped) */

typedef struct { uint32_t type, value; uint64_t request; } caldera_user_message; /* same layout as caldera_message */

/* User address space (one 2 MiB window: a single level-3 table): flat image at the base, then a guard
 * page, then an 8 KiB stack ending at the top. Everything else is unmapped. */
#define CALDERA_USER_BASE 0x400000ULL
#define CALDERA_USER_STACK_PAGES 2u
#define CALDERA_USER_TOP 0x600000ULL
#define CALDERA_USER_STACK_BASE (CALDERA_USER_TOP - CALDERA_USER_STACK_PAGES * 4096ULL)
#define CALDERA_USER_GUARD (CALDERA_USER_STACK_BASE - 4096ULL)
/* Flat user image: this 32-byte header at the base, then text and rodata (read/execute) padded to a page,
 * then data (read/write) from the next page. bss follows data and is not stored in the file. */
#define CALDERA_USER_MAGIC 0x444C4143u /* 'CALD' */
typedef struct { uint32_t magic, entry_offset, text_size, data_size, reserved[4]; } caldera_user_header;
#endif
