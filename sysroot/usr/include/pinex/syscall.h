#ifndef PINEX_SYSABI_H
#define PINEX_SYSABI_H

/* Pinex x86_64 userspace syscall ABI, Stage 3.
 *
 * Calling convention for the low-level syscall6 entry point:
 *   rax = syscall number
 *   rdi,rsi,rdx,r10,r8,r9 = arguments 1..6
 *   return value in rax
 *
 * User programs should normally use libc wrappers rather than invoking
 * this interface directly. The numbers and wire-format structures are
 * stable ABI definitions shared by kernel and userspace.
 */

#define PINEX_ABI_VERSION_MAJOR 1
#define PINEX_ABI_VERSION_MINOR 0

#define SYS_EXIT            0
#define SYS_FORK            1
#define SYS_READ            2
#define SYS_WRITE           3
#define SYS_OPEN            4
#define SYS_CLOSE           5
#define SYS_LSEEK           6
#define SYS_GETPID          7
#define SYS_SLEEP           8
#define SYS_EXEC            9
#define SYS_MMAP           10
#define SYS_MUNMAP         11
#define SYS_BRK            12
#define SYS_GETUID         13
#define SYS_GETEUID        14
#define SYS_GETGID         15
#define SYS_CHOWN          16
#define SYS_CHMOD          17
#define SYS_SETUID         18
#define SYS_SETGID         19
#define SYS_GETDENTS       20
#define SYS_STAT           21
#define SYS_CHDIR          22
#define SYS_MKDIR          23
#define SYS_UNAME          24
#define SYS_REBOOT         25
#define SYS_SHUTDOWN       26
#define SYS_WAITPID        27
#define SYS_CLEAR          28
#define SYS_UNLINK         29
#define SYS_FSTAT          30
#define SYS_GETCWD         31
#define SYS_GUI            32
#define SYS_TASKLIST       33
#define SYS_SUDO           34
#define SYS_CHPASS         35
#define SYS_USERNAME       36
#define SYS_NET_INFO       37
#define SYS_NET_PING       38
#define SYS_NET_ICMP_REPLY 39
#define SYS_NET_UDP_SEND   40
#define SYS_NET_DNS_RESOLVE 41
#define SYS_KILL           42
#define SYS_UPTIME         43
#define SYS_MEMINFO        44
#define SYS_GETTIMEOFDAY   45
#define SYS_NANOSLEEP      46
#define SYS_IOCTL          47
#define SYS_CLOCK_GETTIME  48
#define SYS_POLL           49
#define SYS_SELECT         50
#define SYS_DUP            51
#define SYS_PIPE           52
#define SYS_ACCESS         53
#define SYS_FCNTL          54
#define SYS_GETRUSAGE      55
#define SYS_GETPAGESIZE    56
#define SYS_MOUSE          57
#define SYS_FB_MAP         58
#define SYS_FB_INFO        59
#define SYS_KEYBOARD       60
#define SYS_DUP2           61
#define SYS_SHM_MAP        62
#define SYS_SETFGPID       63
#define SYS_AUDIO_INIT     64
#define SYS_AUDIO_TONE     65
#define SYS_AUDIO_PLAY     66
#define SYS_MOUNT          67
#define SYS_UMOUNT         68
#define SYS_BLKID          69
#define SYS_STORAGE_SCAN   70
#define SYS_GETPPID        71
#define SYS_SETFGPIDS      72
#define SYS_SOCKET         73
#define SYS_CONNECT        74
#define SYS_SEND           75
#define SYS_RECV           76
#define SYS_SOCKET_CLOSE   77
#define SYS_LISTEN         78
#define SYS_ACCEPT         79
#define SYS_STORAGE_SYNC   80

#define PINEX_FD_STDIN   0
#define PINEX_FD_STDOUT  1
#define PINEX_FD_STDERR  2

#define PINEX_O_RDONLY  0
#define PINEX_O_WRONLY  1
#define PINEX_O_RDWR    2
#define PINEX_O_CREAT   0x0100
#define PINEX_O_TRUNC   0x0200
#define PINEX_O_APPEND  0x0400

#define PINEX_SEEK_SET 0
#define PINEX_SEEK_CUR 1
#define PINEX_SEEK_END 2

#define PINEX_PROT_READ   0x01
#define PINEX_PROT_WRITE  0x02
#define PINEX_PROT_EXEC   0x04
#define PINEX_MAP_SHARED  0x01
#define PINEX_MAP_PRIVATE 0x02
#define PINEX_MAP_ANONYMOUS 0x20

#define PINEX_AF_INET        2
#define PINEX_SOCK_STREAM    1
#define PINEX_SOCK_DGRAM     2

typedef struct pinex_stat {
    unsigned long long st_ino;
    unsigned long long st_size;
    unsigned int st_mode;
} pinex_stat_t;

#define PINEX_STAT_MODE_DIR  0x2000u
#define PINEX_STAT_MODE_REG  0x1000u

typedef struct pinex_dirent {
    unsigned long long d_ino;
    char d_name[64];
} pinex_dirent_t;

typedef struct pinex_utsname {
    char sysname[64];
    char nodename[64];
    char release[64];
    char version[64];
    char machine[64];
} pinex_utsname_t;

typedef struct pinex_timeval {
    long tv_sec;
    long tv_usec;
} pinex_timeval_t;

typedef struct pinex_timespec {
    long tv_sec;
    long tv_nsec;
} pinex_timespec_t;

typedef struct pinex_blkinfo {
    char name[32];
    char parent[32];
    char fstype[16];
    unsigned long long start_lba;
    unsigned long long sector_count;
    unsigned int sector_size;
    unsigned int kind;
    unsigned int readonly;
} pinex_blkinfo_t;

#define PINEX_DEVICE_KIND_DISK      0
#define PINEX_DEVICE_KIND_PARTITION 1

/* Stable VFS-to-libc errno mapping. Kernel remains free to use its
 * negative VFS error codes internally; libc presents POSIX-style -1/errno.
 */
#define EPINEX_IO         5
#define EPINEX_NOENT      2
#define EPINEX_EXIST     17
#define EPINEX_NOSPC     28
#define EPINEX_NOMEM     12
#define EPINEX_INVAL     22
#define EPINEX_NOTDIR    20
#define EPINEX_ISDIR     21
#define EPINEX_ACCES     13
#define EPINEX_ROFS      30
#define EPINEX_BUSY      16
#define EPINEX_NOTSUP    95

#endif
