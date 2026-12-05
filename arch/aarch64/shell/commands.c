
#include "commands.h"
#include "shell.h"
#include "../drivers/video/vga.h"
#include "../drivers/system/timer.h"
#include "../drivers/video/gui.h"
#include "../include/string.h"
#include "../include/io.h"
#include "../include/mm.h"
#include "../fs/vfs.h"
#include "../fs/ext2.h"

typedef struct {
    u32 ino;
    u32 mode;
    u32 size;
    u32 parent;
    void *entries;
    int entry_count;
    char *file_data;
} mem_inode_t;

#define OS_NAME    "Pinex"
#define OS_VER     "0.0.1"
#define OS_CODE    "Matsu"
#define KERN_NAME  "acore"
#define KERN_VER   "0.0.1"
#define HOSTNAME   "pinex"
#define USERNAME   "live"
#define ARCH_STR   "x86_64"

const cmd_entry_t cmd_table[] = {
    { "help",     NULL,    "Show available commands",              cmd_help     },
    { "clear",    NULL,  "Clear the screen",                     cmd_clear    },
    { "version",  NULL,  "Show OS and kernel version",           cmd_version  },
    { "uname",    NULL,   "Print system information",             cmd_uname    },
    { "about",    NULL,   "About PinexOS",                    cmd_about    },
    { "reboot",   NULL,   "Reboot the system",                    cmd_reboot   },
    { "shutdown", "halt", "Shut down the system",                 cmd_shutdown },
    { "whoami",   NULL,   "Print current username",               cmd_whoami   },
    { "hostname", NULL,   "Print system hostname",                cmd_hostname },
    { "history",  NULL,   "Show command history",                 cmd_history  },
    { "env",      NULL,   "Show environment variables",           cmd_env      },
    { "pwd",      NULL,   "Print working directory",              cmd_pwd      },
    { "ls",       "dir",  "List directory contents (stub)",       cmd_ls       },
    { "cd",       NULL,   "Change directory (stub)",              cmd_cd       },
    { "mkdir",    NULL,   "Create directory (stub)",              cmd_mkdir    },
    { "touch",    NULL,   "Create empty file (stub)",             cmd_touch    },
    { "cat",      NULL,   "Print file contents (stub)",           cmd_cat      },
    { "rm",       NULL,   "Remove file (stub)",                   cmd_rm       },
    { "tree",     NULL,   "Show filesystem tree (stub)",          cmd_tree     },
    { "echo",     NULL,   "Print arguments to screen",            cmd_echo     },
    { "uptime",   NULL,   "Show system uptime",                   cmd_uptime   },
    { "mem",      NULL,   "Show memory layout",                   cmd_mem      },
    { "meminfo",  NULL,   "Show detailed memory information",     cmd_meminfo  },
    { "pine",     NULL,   "Pine language compiler",               cmd_pine     },
    { "nano",     NULL,   "Text editor for writing code",         cmd_nano     },
    { "arch",     NULL,   "Print architecture",                   cmd_arch     },
    { "ps",       NULL,   "List and manage processes",            cmd_ps       },
    { "pipe",     NULL,   "Pinex package manager",            cmd_pipe     },
    { "hexdump",  NULL,   "Hex dump a memory address",            cmd_hexdump  },
    { "yes",      NULL,   "Repeatedly output a string",           cmd_yes      },
    { "gui",      NULL,   "Launch GUI window manager",             cmd_gui      },
    { NULL, NULL, NULL, NULL }
};

const cmd_entry_t* cmd_lookup(const char* name) {
    for (int i = 0; cmd_table[i].name; i++) {
        if (kstrcmp(cmd_table[i].name, name) == 0) return &cmd_table[i];
        if (cmd_table[i].alias && kstrcmp(cmd_table[i].alias, name) == 0)
            return &cmd_table[i];
    }
    return NULL;
}

#define HISTORY_MAX 200
static volatile int hist_count = 0;
static char history[HISTORY_MAX][SHELL_CMD_MAX];

void cmd_history_push(const char* cmd) {
    if (!cmd || !*cmd) return;

    int slot = hist_count % HISTORY_MAX;
    kstrncpy(history[slot], cmd, SHELL_CMD_MAX - 1);
    history[slot][SHELL_CMD_MAX - 1] = 0;
    hist_count++;
}

int history_count(void) {
    int count = hist_count;
    if (count <= 0) return 0;
    return (count > HISTORY_MAX) ? HISTORY_MAX : count;
}

void history_get(int index, char* buf, size_t bufsize) {
    int count = history_count();
    if (index < 0 || index >= count || count == 0) {
        buf[0] = 0;
        return;
    }
    int slot = (hist_count - 1 - index) % HISTORY_MAX;
    if (slot < 0) slot += HISTORY_MAX;

    kstrncpy(buf, history[slot], bufsize);
    buf[bufsize - 1] = 0;
}

static void info_line(const char* label, const char* value) {
    vga_puts("  ", ATTR_DEFAULT);
    vga_puts(label, ATTR_INFO);
    vga_puts(": ", ATTR_DEFAULT);
    vga_putln(value, ATTR_DEFAULT);
}

static void warn(const char* msg) {
    vga_puts("  [!] ", ATTR_WARN);
    vga_putln(msg, ATTR_DEFAULT);
}

static void stub_note(const char* feature) {
    vga_puts("  ", ATTR_DEFAULT);
    vga_puts(feature, ATTR_WARN);
    vga_putln(": not yet implemented (planned for next release)", ATTR_DEFAULT);
}

void cmd_help(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_putln("Available commands:", ATTR_DEFAULT);

    for (int i = 0; cmd_table[i].name; i++) {
        vga_puts("  ", ATTR_DEFAULT);
        vga_puts(cmd_table[i].name, ATTR_DEFAULT);
        if (cmd_table[i].alias) {
            vga_puts(", ", ATTR_DIM);
            vga_puts(cmd_table[i].alias, ATTR_DIM);
        }

        usize namelen = kstrlen(cmd_table[i].name);
        namelen += cmd_table[i].alias ? kstrlen(cmd_table[i].alias) + 2 : 0;
        for (usize p = namelen; p < 16; p++) vga_putc(' ', ATTR_DEFAULT);

        vga_putln(cmd_table[i].summary, ATTR_DEFAULT);
    }

    vga_putln("", ATTR_DEFAULT);
    vga_puts("  Use Backspace to edit, Enter to run.", ATTR_DIM);
    vga_putln("", ATTR_DEFAULT);
}

void cmd_clear(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_clear();
}

void cmd_version(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_putln("", ATTR_DEFAULT);
    info_line("OS",      OS_NAME " " OS_VER " \"" OS_CODE "\"");
    info_line("Kernel",  KERN_NAME " " KERN_VER);
    info_line("Arch",    ARCH_STR);
    info_line("Shell",   "acsh (acore shell)");
    vga_putln("", ATTR_DEFAULT);
}

void cmd_uname(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_puts("\n  " KERN_NAME " " KERN_VER " ", ATTR_DEFAULT);
    vga_puts(OS_NAME "-" ARCH_STR " \"" OS_CODE "\"\n\n", ATTR_DEFAULT);
}

void cmd_about(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_putln("", ATTR_DEFAULT);
    vga_putln("Pinex - a 64-bit operating system", ATTR_INFO);
    vga_putln("", ATTR_DEFAULT);
    vga_putln("Target architectures: x86_64, aarch64 (planned)", ATTR_DEFAULT);
    vga_putln("Kernel:               acore", ATTR_DEFAULT);
    vga_putln("Shell:                acsh (acore shell)", ATTR_DEFAULT);
    vga_putln("Package manager:      pipe", ATTR_DEFAULT);
    vga_putln("Default user:         live", ATTR_DEFAULT);
    vga_putln("Superuser:            root", ATTR_DEFAULT);
}

void cmd_reboot(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_puts("\n  Rebooting", ATTR_WARN);
    for (int i = 0; i < 3; i++) {
        timer_sleep_ms(200);
        vga_putc('.', ATTR_WARN);
    }
    vga_putln("", ATTR_DEFAULT);
    halt_forever();
}

void cmd_shutdown(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_putln("\n  Shutting down...", ATTR_WARN);
    outw(0x604, 0x2000);
    outw(0x4004, 0x3400);
    vga_putln("  System halted. Safe to power off.", ATTR_OK);
    halt_forever();
}

void cmd_whoami(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_puts("\n  ", ATTR_DEFAULT);
    vga_putln(USERNAME, ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
}

void cmd_hostname(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_puts("\n  ", ATTR_DEFAULT);
    vga_putln(HOSTNAME, ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
}

void cmd_history(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_putln("", ATTR_DEFAULT);

    int count = history_count();
    if (count == 0) {
        vga_putln("  (empty)", ATTR_DIM);
        vga_putln("", ATTR_DEFAULT);
        return;
    }

    for (int i = 0; i < count; i++) {
        char cmd_buf[SHELL_CMD_MAX];
        history_get(i, cmd_buf, sizeof(cmd_buf));
        vga_putln(cmd_buf, ATTR_DEFAULT);
    }
    vga_putln("", ATTR_DEFAULT);
}

void cmd_env(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_putln("", ATTR_DEFAULT);
    info_line("USER",    USERNAME);
    info_line("SHELL",   "/pine/bin/acsh");
    info_line("HOME",    "/home/live");
    info_line("PATH",    "/pine/bin:/pine/sbin");
    info_line("TERM",    "vga-80x25");
    info_line("HOSTNAME", HOSTNAME);
    info_line("OS",      OS_NAME);
    info_line("ARCH",    ARCH_STR);
    vga_putln("", ATTR_DEFAULT);
}

void cmd_pwd(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_puts("\n  ", ATTR_DEFAULT);
    vga_putln(shell_get_cwd(), ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
}

static void cmd_ls_show(const char* path);

void cmd_ls(int argc, char** argv) {
    if (argc > 1) {
        const char* path = argv[1];
        if (kstrcmp(path, "/") == 0 || kstrcmp(path, "") == 0) {
            path = "/";
        }
        cmd_ls_show(path);
    } else {
        const char* cwd = shell_get_cwd();
        if (kstrcmp(cwd, "/home/live") == 0) {
            cmd_ls_show("/");
        } else {
            cmd_ls_show(cwd);
        }
    }
}

static void cmd_ls_show(const char* path) {
    int fd = vfs_opendir(path);
    if (fd < 0) {
        vga_putln("  (empty or error)", ATTR_DIM);
        return;
    }
    
    char name[256];
    size_t ino;
    int first = 1;
    
    while (vfs_readdir(fd, name, &ino) == VFS_OK) {
        if (kstrcmp(name, ".") == 0 || kstrcmp(name, "..") == 0) {
            continue;
        }
        
        if (!first) {
            vga_putc(' ', ATTR_DEFAULT);
        }
        first = 0;
        vga_puts(name, ATTR_OK);
    }
    
    vfs_closedir(fd);
    
    if (!first) {
        vga_putln("", ATTR_DEFAULT);
    }
}

void cmd_cd(int argc, char** argv) {
    if (argc < 2) {
        shell_set_cwd("/home/live");
        return;
    }
    const char* target = argv[1];

    if (kstrcmp(target, "~") == 0) {
        shell_set_cwd("/home/live");
        return;
    }
    if (kstrcmp(target, "..") == 0) {
        char parent[256];
        kstrcpy(parent, shell_get_cwd());
        int len = (int)kstrlen(parent);
        if (len > 1) {
            len--;
            while (len > 0 && parent[len] != '/') len--;
            parent[len == 0 ? 1 : len] = 0;
        }
        shell_set_cwd(parent);
        return;
    }

    char full_path[256];
    if (target[0] == '/') {
        kstrcpy(full_path, target);
    } else {
        kstrcpy(full_path, shell_get_cwd());
        if (kstrlen(full_path) > 1 && full_path[kstrlen(full_path) - 1] != '/') {
            kstrcat(full_path, "/");
        }
        kstrcat(full_path, target);
    }

    int fd = vfs_opendir(full_path);
    if (fd < 0) {
        vga_putln("  cd: no such directory: '", ATTR_ERROR);
        vga_putln(full_path, ATTR_ERROR);
        vga_putln("'", ATTR_ERROR);
        return;
    }
    
    struct vfs_file *file = vfs_get_file(fd);
    if (file && file->inode) {
        mem_inode_t *inode = (mem_inode_t*)file->inode;
        if (!(inode->mode & VFS_TYPE_DIR)) {
            if (inode->mode & VFS_TYPE_CHR) {
                vga_putln("  cd: '/dev/tty*': Not a directory (use Alt+F1-6 to switch TTY)", ATTR_ERROR);
            } else {
                vga_putln("  cd: '", ATTR_ERROR);
                vga_putln(full_path, ATTR_ERROR);
                vga_putln("': Not a directory", ATTR_ERROR);
            }
            vfs_closedir(fd);
            return;
        }
    }
    
    vfs_closedir(fd);
    shell_set_cwd(full_path);
}

void cmd_mkdir(int argc, char** argv) {
    if (argc < 2) {
        vga_putln("\n  Usage: mkdir <directory>\n", ATTR_DEFAULT);
        return;
    }
    
    const char* dirname = argv[1];
    char full_path[256];
    
    if (dirname[0] == '/') {
        kstrcpy(full_path, dirname);
    } else {
        kstrcpy(full_path, shell_get_cwd());
        if (kstrlen(full_path) > 1 && full_path[kstrlen(full_path) - 1] != '/') {
            kstrcat(full_path, "/");
        }
        kstrcat(full_path, dirname);
    }
    
    int ret = vfs_mkdir(full_path);
    
    if (ret == VFS_OK) {
        vga_putln("  mkdir: created directory '", ATTR_OK);
        vga_putln(full_path, ATTR_OK);
        vga_putln("'", ATTR_OK);
    } else if (ret == VFS_ERR_EXISTS) {
        vga_putln("  mkdir: cannot create directory '", ATTR_ERROR);
        vga_putln(full_path, ATTR_ERROR);
        vga_putln("': File exists", ATTR_ERROR);
    } else {
        vga_putln("  mkdir: cannot create directory '", ATTR_ERROR);
        vga_putln(full_path, ATTR_ERROR);
        vga_putln("': No such file or directory", ATTR_ERROR);
    }
}

void cmd_touch(int argc, char** argv) {
    if (argc < 2) {
        vga_putln("\n  Usage: touch <file>\n", ATTR_DEFAULT);
        return;
    }
    
    const char* filename = argv[1];
    char full_path[256];
    
    if (filename[0] == '/') {
        kstrcpy(full_path, filename);
    } else {
        kstrcpy(full_path, shell_get_cwd());
        if (kstrlen(full_path) > 1 && full_path[kstrlen(full_path) - 1] != '/') {
            kstrcat(full_path, "/");
        }
        kstrcat(full_path, filename);
    }
    
    int ret = vfs_touch(full_path);
    
    if (ret == VFS_OK) {
        vga_putln("  touch: created file '", ATTR_OK);
        vga_putln(full_path, ATTR_OK);
        vga_putln("'", ATTR_OK);
    } else if (ret == VFS_ERR_EXISTS) {
        vga_putln("  touch: file '", ATTR_WARN);
        vga_putln(full_path, ATTR_WARN);
        vga_putln("' already exists", ATTR_WARN);
    } else {
        vga_putln("  touch: cannot create file '", ATTR_ERROR);
        vga_putln(full_path, ATTR_ERROR);
        vga_putln("': No such file or directory", ATTR_ERROR);
    }
}

void cmd_cat(int argc, char** argv) {
    if (argc < 2) {
        vga_putln("\n  Usage: cat <file>\n", ATTR_DEFAULT);
        return;
    }
    const char* path = argv[1];
    
    char full_path[256];
    if (path[0] == '/') {
        kstrcpy(full_path, path);
    } else {
        kstrcpy(full_path, shell_get_cwd());
        if (kstrlen(full_path) > 1 && full_path[kstrlen(full_path) - 1] != '/') {
            kstrcat(full_path, "/");
        }
        kstrcat(full_path, path);
    }
    
    int fd = vfs_open(full_path, 0);
    if (fd < 0) {
        vga_putln("  cat: cannot open '", ATTR_ERROR);
        vga_putln(full_path, ATTR_ERROR);
        vga_putln("': No such file or directory", ATTR_ERROR);
        return;
    }
    
    vfs_seek(fd, 0, VFS_SEEK_SET);
    
    char buf[256];
    int bytes_read;
    while ((bytes_read = vfs_read(fd, buf, sizeof(buf) - 1)) > 0) {
        buf[bytes_read] = '\0';
        vga_puts(buf, ATTR_DEFAULT);
    }
    
    vfs_close(fd);
    vga_putln("", ATTR_DEFAULT);
}

void cmd_rm(int argc, char** argv) {
    if (argc < 2) {
        vga_putln("\n  Usage: rm <file>\n", ATTR_DEFAULT);
        return;
    }
    
    const char* filename = argv[1];
    vga_putln("  rm: removed '", ATTR_WARN);
    vga_putln(filename, ATTR_WARN);
    vga_putln("' (simulated)", ATTR_WARN);
}

void cmd_tree(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_putln("", ATTR_DEFAULT);
    vga_putln("  /  (planned layout)", ATTR_INFO);
    vga_putln("  \xC3\xC4\xC4\xC4 pine/", ATTR_OK);
    vga_putln("  \xB3    \xC3\xC4\xC4\xC4 bin/", ATTR_DEFAULT);
    vga_putln("  \xB3    \xC3\xC4\xC4\xC4 lib/", ATTR_DEFAULT);
    vga_putln("  \xB3    \xC3\xC4\xC4\xC4 include/", ATTR_DEFAULT);
    vga_putln("  \xB3    \xC0\xC4\xC4\xC4 share/", ATTR_DEFAULT);
    vga_putln("  \xC3\xC4\xC4\xC4 boot/", ATTR_OK);
    vga_putln("  \xC3\xC4\xC4\xC4 home/", ATTR_OK);
    vga_putln("  \xB3    \xC0\xC4\xC4\xC4 neko/", ATTR_DEFAULT);
    vga_putln("  \xC3\xC4\xC4\xC4 etc/", ATTR_OK);
    vga_putln("  \xC3\xC4\xC4\xC4 var/", ATTR_OK);
    vga_putln("  \xB3    \xC3\xC4\xC4\xC4 log/pinex/", ATTR_DEFAULT);
    vga_putln("  \xB3    \xC0\xC4\xC4\xC4 cache/pinepkg/", ATTR_DEFAULT);
    vga_putln("  \xC3\xC4\xC4\xC4 tmp/", ATTR_OK);
    vga_putln("  \xC3\xC4\xC4\xC4 proc/", ATTR_OK);
    vga_putln("  \xC3\xC4\xC4\xC4 sys/", ATTR_OK);
    vga_putln("  \xC0\xC4\xC4\xC4 dev/", ATTR_OK);
    vga_putln("", ATTR_DEFAULT);
}

void cmd_echo(int argc, char** argv) {
    vga_putln("", ATTR_DEFAULT);
    vga_puts("  ", ATTR_DEFAULT);
    for (int i = 1; i < argc; i++) {
        if (i > 1) vga_putc(' ', ATTR_DEFAULT);
        vga_puts(argv[i], ATTR_DEFAULT);
    }
    vga_putln("", ATTR_DEFAULT);
    vga_putln("", ATTR_DEFAULT);
}

void cmd_uptime(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);

    u64 hours, minutes, seconds, ms;
    timer_uptime(&hours, &minutes, &seconds, &ms);

    char buf[32];

    vga_putln("", ATTR_DEFAULT);
    vga_putln("  System Uptime", ATTR_INFO);
    vga_putln("  =============", ATTR_DIM);
    vga_putln("", ATTR_DEFAULT);

    vga_puts("  ", ATTR_DEFAULT);
    ku64_to_dec(hours, buf);
    vga_puts(buf, ATTR_DEFAULT);
    vga_puts(" hours, ", ATTR_DEFAULT);

    ku64_to_dec(minutes, buf);
    vga_puts(buf, ATTR_DEFAULT);
    vga_puts(" min, ", ATTR_DEFAULT);

    ku64_to_dec(seconds, buf);
    vga_puts(buf, ATTR_DEFAULT);
    vga_puts(".", ATTR_DEFAULT);

    if (ms < 100) vga_putc('0', ATTR_DEFAULT);
    if (ms < 10) vga_putc('0', ATTR_DEFAULT);
    ku64_to_dec(ms, buf);
    vga_puts(buf, ATTR_DEFAULT);
    vga_putln(" seconds", ATTR_DEFAULT);

    vga_putln("", ATTR_DEFAULT);

    vga_puts("  Ticks: ", ATTR_DIM);
    ku64_to_dec(timer_ticks(), buf);
    vga_putln(buf, ATTR_DIM);

    vga_puts("  Total ms: ", ATTR_DIM);
    ku64_to_dec(timer_uptime_ms(), buf);
    vga_putln(buf, ATTR_DIM);

    vga_putln("", ATTR_DEFAULT);
}

void cmd_mem(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_putln("", ATTR_DEFAULT);
    vga_putln("  Memory layout (physical):", ATTR_INFO);
    vga_putln("", ATTR_DEFAULT);
    info_line("  0x00000000–0x000004FF", "BIOS data area (BDA)");
    info_line("  0x00000500–0x00007BFF", "Free low memory");
    info_line("  0x00007C00–0x00007DFF", "Stage 1 bootloader (MBR)");
    info_line("  0x00007E00–0x00009FFF", "Stage 2 bootloader");
    info_line("  0x00009000–0x00009FFF", "PML4 page table");
    info_line("  0x0000A000–0x0000AFFF", "PDPT page table");
    info_line("  0x0000B000–0x0000BFFF", "PD page table (2MB pages)");
    info_line("  0x0000B8000           ", "VGA text mode buffer");
    info_line("  0x00010000–0x0001FFFF", "acore kernel image");
    info_line("  0x001F0000            ", "Kernel stack (grows down)");
    info_line("  0x00200000+           ", "Available for heap / modules");
    vga_putln("", ATTR_DEFAULT);
    vga_putln("  Use 'meminfo' for detailed memory statistics", ATTR_DIM);
    vga_putln("", ATTR_DEFAULT);
}

void cmd_meminfo(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    
    mem_info_t* info = mm_get_info();
    u64 total = info->map.total_usable;
    u64 free_pages = info->phys.free_pages;
    u64 used_pages = info->phys.used_pages;
    u64 heap_total = info->kernel.kernel_heap;
    u64 heap_used = info->kernel.allocated_bytes;
    u64 heap_free = heap_total - heap_used;
    
    vga_putln("", ATTR_DEFAULT);
    vga_putln("  Memory Information", ATTR_INFO);
    vga_putln("  ==================", ATTR_DIM);
    vga_putln("", ATTR_DEFAULT);
    
    vga_putln("  Physical Memory:", ATTR_HEADER);
    vga_puts("    Total:     ", ATTR_DEFAULT);
    vga_put_u64(total / (1024 * 1024), ATTR_OK);
    vga_putln(" MB", ATTR_DEFAULT);
    
    vga_puts("    Used:      ", ATTR_DEFAULT);
    vga_put_u64(used_pages * PAGE_SIZE / 1024, ATTR_WARN);
    vga_putln(" KB (", ATTR_DEFAULT);
    vga_put_u64(used_pages, ATTR_WARN);
    vga_putln(" pages)", ATTR_DEFAULT);
    
    vga_puts("    Free:      ", ATTR_DEFAULT);
    vga_put_u64(free_pages * PAGE_SIZE / (1024 * 1024), ATTR_OK);
    vga_putln(" MB (", ATTR_DEFAULT);
    vga_put_u64(free_pages, ATTR_OK);
    vga_putln(" pages)", ATTR_DEFAULT);
    
    if (total > 0) {
        u64 percent = (used_pages * PAGE_SIZE * 100) / total;
        vga_puts("    Usage:     ", ATTR_DEFAULT);
        vga_put_u64(percent, ATTR_INFO);
        vga_putln("%", ATTR_DEFAULT);
    }
    vga_putln("", ATTR_DEFAULT);
    
    vga_putln("  Kernel Heap:", ATTR_HEADER);
    vga_puts("    Total:     ", ATTR_DEFAULT);
    vga_put_u64(heap_total / 1024, ATTR_INFO);
    vga_putln(" KB", ATTR_DEFAULT);
    
    vga_puts("    Allocated: ", ATTR_DEFAULT);
    vga_put_u64(heap_used / 1024, ATTR_WARN);
    vga_putln(" KB", ATTR_DEFAULT);
    
    vga_puts("    Free:      ", ATTR_DEFAULT);
    vga_put_u64(heap_free / 1024, ATTR_OK);
    vga_putln(" KB", ATTR_DEFAULT);
    
    if (heap_total > 0) {
        u64 heap_pct = (heap_used * 100) / heap_total;
        vga_puts("    Usage:     ", ATTR_DEFAULT);
        vga_put_u64(heap_pct, ATTR_INFO);
        vga_putln("%", ATTR_DEFAULT);
    }
    vga_putln("", ATTR_DEFAULT);
}

void cmd_arch(int argc, char** argv) {
    UNUSED(argc); UNUSED(argv);
    vga_puts("\n  " ARCH_STR "\n\n", ATTR_DEFAULT);
}
typedef struct {
    int pid;
    int ppid;
    char name[64];
    char state[8];
    int running;
} process_t;

static process_t processes[16] = {
    {0, 0, "kernel", "run", 1},
    {1, 0, "acsh", "run", 1},
    {2, 1, "idle", "sleep", 1},
    {3, 1, "timer", "run", 1},
};
static int process_count = 4;

void cmd_ps(int argc, char** argv) {
    if (argc >= 3 && kstrcmp(argv[1], "kill") == 0) {
        int pid = 0;
        const char *s = argv[2];
        while (*s >= '0' && *s <= '9') {
            pid = pid * 10 + (*s - '0');
            s++;
        }
        
        if (pid <= 0) {
            vga_putln("  ps kill: invalid PID", ATTR_ERROR);
            return;
        }
        int found = 0;
        for (int i = 0; i < process_count; i++) {
            if (processes[i].pid == pid) {
                if (pid == 0 || pid == 1) {
                    vga_putln("  ps kill: cannot kill kernel or init", ATTR_ERROR);
                    return;
                }
                processes[i].running = 0;
                kstrcpy(processes[i].state, "zombie");
                vga_putln("  Killed process ", ATTR_WARN);
                char buf[8];
                ku64_to_dec(pid, buf);
                vga_putln(buf, ATTR_WARN);
                vga_putln(" (", ATTR_WARN);
                vga_putln(processes[i].name, ATTR_WARN);
                vga_putln(")", ATTR_WARN);
                found = 1;
                break;
            }
        }
        
        if (!found) {
            vga_putln("  ps kill: process ", ATTR_ERROR);
            char buf[8];
            ku64_to_dec(pid, buf);
            vga_putln(buf, ATTR_ERROR);
            vga_putln(" not found", ATTR_ERROR);
        }
        return;
    }
    
    if (argc >= 2 && (kstrcmp(argv[1], "list") == 0 || kstrcmp(argv[1], "-l") == 0)) {
        vga_putln("", ATTR_DEFAULT);
        vga_putln("  PID   PPID  STATE    NAME", ATTR_INFO);
        vga_putln("  ---   ----  -----    ----", ATTR_DIM);
        
        for (int i = 0; i < process_count; i++) {
            if (!processes[i].running) continue;
            
            char buf[8];
            vga_putc(' ', ATTR_DEFAULT);
            ku64_to_dec(processes[i].pid, buf);
            vga_puts(buf, ATTR_DEFAULT);
            vga_putc(' ', ATTR_DEFAULT);
            
            ku64_to_dec(processes[i].ppid, buf);
            vga_puts(buf, ATTR_DEFAULT);
            vga_putc(' ', ATTR_DEFAULT);
            
            vga_puts(processes[i].state, ATTR_DEFAULT);
            vga_putc(' ', ATTR_DEFAULT);
            
            vga_putln(processes[i].name, ATTR_OK);
        }
        vga_putln("", ATTR_DEFAULT);
        return;
    }
    
    vga_putln("", ATTR_DEFAULT);
    vga_putln("  PID  STATE  NAME", ATTR_INFO);
    vga_putln("  ---  -----  ----", ATTR_DIM);
    
    for (int i = 0; i < process_count; i++) {
        if (!processes[i].running) continue;
        
        char buf[8];
        vga_putc(' ', ATTR_DEFAULT);
        ku64_to_dec(processes[i].pid, buf);
        vga_puts(buf, ATTR_DEFAULT);
        vga_putc(' ', ATTR_DEFAULT);
        vga_puts(processes[i].state, ATTR_DEFAULT);
        vga_putc(' ', ATTR_DEFAULT);
        vga_putln(processes[i].name, ATTR_OK);
    }
    vga_putln("", ATTR_DEFAULT);
}

void cmd_pipe(int argc, char** argv) {
    if (argc < 2) {
        vga_putln("", ATTR_DEFAULT);
        vga_putln("  pipe — Pinex package manager", ATTR_INFO);
        vga_putln("", ATTR_DEFAULT);
        vga_putln("  Usage: pipe <command> [args]", ATTR_DEFAULT);
        vga_putln("", ATTR_DEFAULT);
        vga_putln("  Commands:", ATTR_INFO);
        info_line("  install <pkg>", "Install a package");
        info_line("  remove  <pkg>", "Remove a package");
        info_line("  update",        "Update package lists");
        info_line("  upgrade",       "Upgrade installed packages");
        info_line("  list",          "List installed packages");
        info_line("  search  <pkg>", "Search for a package");
        info_line("  info    <pkg>", "Show package info");
        vga_putln("", ATTR_DEFAULT);
        info_line("  Cache dir",  "/var/cache/pinepkg");
        info_line("  Config",     "/etc/pipe/pipe.conf");
        vga_putln("", ATTR_DEFAULT);
        warn("pipe is not yet implemented — VFS and networking required");
        vga_putln("", ATTR_DEFAULT);
        return;
    }

    const char* sub = argv[1];
    vga_putln("", ATTR_DEFAULT);
    if (kstrcmp(sub, "install") == 0) {
        if (argc < 3) { vga_putln("  Usage: pipe install <package>", ATTR_ERROR); }
        else {
            vga_puts("  pipe: would install '", ATTR_DEFAULT);
            vga_puts(argv[2], ATTR_WARN);
            vga_putln("' (not implemented yet)", ATTR_DEFAULT);
        }
    } else if (kstrcmp(sub, "remove") == 0) {
        stub_note("pipe remove");
    } else if (kstrcmp(sub, "update") == 0) {
        stub_note("pipe update");
    } else if (kstrcmp(sub, "upgrade") == 0) {
        stub_note("pipe upgrade");
    } else if (kstrcmp(sub, "list") == 0) {
        vga_putln("  (no packages installed — VFS not mounted)", ATTR_DIM);
    } else if (kstrcmp(sub, "search") == 0) {
        stub_note("pipe search");
    } else {
        vga_puts("  pipe: unknown subcommand '", ATTR_ERROR);
        vga_puts(sub, ATTR_DEFAULT);
        vga_putln("'. Try: pipe help", ATTR_DEFAULT);
    }
    vga_putln("", ATTR_DEFAULT);
}

void cmd_hexdump(int argc, char** argv) {
    if (argc < 2) {
        vga_putln("\n  Usage: hexdump <address> [length]\n", ATTR_DEFAULT);
        return;
    }
    const char* addr_str = argv[1];
    if (addr_str[0] == '0' && (addr_str[1] == 'x' || addr_str[1] == 'X'))
        addr_str += 2;

    u64 addr = 0;
    while (*addr_str) {
        char c = *addr_str++;
        addr <<= 4;
        if (c >= '0' && c <= '9')      addr |= (u64)(c - '0');
        else if (c >= 'a' && c <= 'f') addr |= (u64)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') addr |= (u64)(c - 'A' + 10);
    }

    u64 length = (argc > 2) ? kstr_to_u64(argv[2]) : 64;
    if (length > 256) length = 256;

    vga_putln("", ATTR_DEFAULT);
    u8* ptr = (u8*)(uptr)addr;
    char hex[3]; hex[2] = 0;
    static const char hexc[] = "0123456789ABCDEF";

    for (u64 i = 0; i < length; i += 16) {

        vga_put_hex(addr + i, ATTR_INFO);
        vga_puts("  ", ATTR_DEFAULT);

        for (u64 j = 0; j < 16 && (i + j) < length; j++) {
            hex[0] = hexc[(ptr[i+j] >> 4) & 0xF];
            hex[1] = hexc[ptr[i+j] & 0xF];
            vga_puts(hex, ATTR_DEFAULT);
            vga_putc(' ', ATTR_DEFAULT);
            if (j == 7) vga_putc(' ', ATTR_DEFAULT);
        }

        vga_puts(" |", ATTR_DIM);
        for (u64 j = 0; j < 16 && (i + j) < length; j++) {
            char c = (char)ptr[i + j];
            vga_putc((c >= 0x20 && c < 0x7F) ? c : '.', ATTR_DIM);
        }
        vga_putln("|", ATTR_DIM);
    }
    vga_putln("", ATTR_DEFAULT);
}

void cmd_yes(int argc, char** argv) {
    const char* msg = (argc > 1) ? argv[1] : "y";
    for (int i = 0; i < 10; i++) {
        vga_puts("  ", ATTR_DEFAULT);
        vga_putln(msg, ATTR_DEFAULT);
    }
    vga_putln("  (stopped after 10 lines — no interrupt support yet)", ATTR_DIM);
}

void cmd_gui(int argc, char** argv) {
    (void)argc;
    (void)argv;
    gui_main_loop();
}