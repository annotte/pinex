// fetch.c - команда для отображения информации о системе с цветами
#include <stddef.h>
#include "syscall.h"

// ANSI цвета
#define RESET   "\033[0m"
#define RED     "\033[31m"
#define GREEN   "\033[32m"
#define YELLOW  "\033[33m"
#define BLUE    "\033[34m"
#define MAGENTA "\033[35m"
#define CYAN    "\033[36m"
#define BOLD    "\033[1m"

// Вспомогательные функции для вывода
static void write_s(const char *s) {
    unsigned long len = 0;
    while (s[len]) len++;
    syscall(SYS_WRITE, 1, (long)s, len);
}

static void write_c(char c) {
    syscall(SYS_WRITE, 1, (long)&c, 1);
}

// Функция для вывода числа
static void write_digit(unsigned long v) {
    char tmp[24];
    int i = 0;
    if (v == 0) tmp[i++] = '0';
    while (v > 0) { tmp[i++] = '0' + (v % 10); v /= 10; }
    while (i > 0) write_c(tmp[--i]);
}

// Твой логотип (11 строк) - теперь цветной!
static const char* logo_lines[] = {
    "    " CYAN "-###+" RESET "     ",
    "       " CYAN "###" RESET "    ",
    "        " CYAN "##+" RESET "   ",
    "        " CYAN ".##." RESET "  ",
    "        " CYAN "####" RESET "  ",
    "       " CYAN "-#####" RESET " ",
    "      " CYAN ".##  ##." RESET "",
    "     " CYAN ".##.  -##" RESET "",
    "     " CYAN "##.    ###" RESET"",
    "    " CYAN "##+     .##-" RESET "    ",
    "   " CYAN "###       -##" RESET "     ",
};

#define LOGO_LINES 11

// Функция для вывода одной строки с логотипом и информацией
static void print_line_with_logo(int line, const char* label, const char* value) {
    // Выводим логотип
    if (line < LOGO_LINES) {
        write_s(logo_lines[line]);
    } else {
        write_s("                    ");
    }
    
    // Отступ между логотипом и информацией
    write_s("  ");
    
    // Выводим информацию с цветами
    if (label && value) {
        write_s(BOLD);
        write_s(label);
        write_s(RESET);
        write_s(": ");
        write_s(CYAN);
        write_s(value);
        write_s(RESET);
    }
    write_c('\n');
}

// Функция для получения информации через системные вызовы
static void fetch_info(void) {
    // Получаем информацию о системе через uname
    struct {
        char sysname[64];
        char nodename[64];
        char release[64];
        char version[64];
        char machine[64];
    } uname_info;
    
    char os_info[128];
    char kernel_info[128];
    char arch_info[128];
    char proc_info[32];
    char pid_info[32];
    char user_info[64];
    char cwd_info[256];
    
    if (syscall(SYS_UNAME, (long)&uname_info, 0, 0) == 0) {
        sprintf(os_info, "%s %s", uname_info.sysname, uname_info.release);
        sprintf(kernel_info, "%s", uname_info.version);
        sprintf(arch_info, "%s", uname_info.machine);
    }
    
    // Получаем информацию о процессах
    struct taskinfo {
        unsigned long pid;
        unsigned long ppid;
        unsigned long state;
        char name[64];
    } tasks[32];
    
    long count = syscall(SYS_TASKLIST, (long)tasks, 32, 0);
    if (count > 0) {
        sprintf(proc_info, "%ld", count);
    } else {
        sprintf(proc_info, "0");
    }
    
    // Получаем информацию о PID текущего процесса
    long pid = syscall(SYS_GETPID, 0, 0, 0);
    if (pid >= 0) {
        sprintf(pid_info, "%ld", pid);
    } else {
        sprintf(pid_info, "?");
    }
    
    // Получаем имя пользователя
    char username[32];
    if (syscall(SYS_USERNAME, (long)username, sizeof(username), 0) == 0) {
        sprintf(user_info, "%s", username);
    } else {
        sprintf(user_info, "unknown");
    }
    
    // Получаем текущую директорию
    char cwd[256];
    long cwd_len = syscall(SYS_GETCWD, (long)cwd, sizeof(cwd), 0);
    if (cwd_len >= 0) {
        sprintf(cwd_info, "%s", cwd);
    } else {
        sprintf(cwd_info, "/");
    }
    
    // Выводим строки с логотипом и информацией (цветной вывод)
    print_line_with_logo(0, "OS", os_info);
    print_line_with_logo(1, "Kernel", kernel_info);
    print_line_with_logo(2, "Arch", arch_info);
    print_line_with_logo(3, "Processes", proc_info);
    print_line_with_logo(4, "PID", pid_info);
    print_line_with_logo(5, "User", user_info);
    print_line_with_logo(6, "Shell", cwd_info);
    
    // Остальные строки логотипа без информации
    for (int i = 7; i < LOGO_LINES; i++) {
        print_line_with_logo(i, 0, 0);
    }
}

static long fetch_main(long argc, char **argv) {
    (void)argc; (void)argv;
    fetch_info();
    return 0;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call fetch_main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}