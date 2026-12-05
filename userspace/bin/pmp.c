#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "pmp_core.h"

int chmod(const char *path, int mode);

#define NULL ((void *)0)
#ifndef SEEK_SET
#define SEEK_SET 0
#endif

#define PMP_PREFIX            "/home/live/.pmp/root"
#define PMP_STATE_DIR         "/home/live/.pmp/installed"
#define PMP_INDEX_FILE        "/home/live/.pmp/installed/index"
#define PMP_REPO_INDEX        "/var/lib/pmp/repo/index"
#define PMP_REPO_ROOT         "/var/cache/pmp"
#define PMP_MAX_ENTRIES       128
#define PMP_MAX_PATH          256
#define PMP_MAX_NAME          64
#define PMP_MAX_LINE          512
#define PMP_MAX_MANIFEST      4096
#define PMP_MAX_DEPTH         16
#define CPIO_HDR_SIZE         110
#define CPIO_MAGIC            "070701"

struct pmp_entry {
    char path[PMP_MAX_PATH];
    unsigned long size;
    unsigned int mode;
    unsigned long data_off;
    int is_dir;
};

struct pmp_manifest {
    char format[32];
    char name[PMP_MAX_NAME];
    char version[32];
    char arch[32];
    char description[256];
    char depends[256];
};

static void err(const char *s) {
    fputs("pmp: ", stderr);
    fputs(s, stderr);
    fputc('\n', stderr);
}

static int hex_field(const unsigned char *p, int n) {
    int i;
    unsigned long v = 0;
    for (i = 0; i < n; i++) {
        unsigned char c = p[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return -1;
        v = (v << 4) | (unsigned long)d;
    }
    return (int)v;
}

static unsigned long hex_u32(const unsigned char *p, int n, int *ok) {
    int i;
    unsigned long v = 0;
    *ok = 0;
    for (i = 0; i < n; i++) {
        unsigned char c = p[i];
        unsigned long d;
        if (c >= '0' && c <= '9') d = (unsigned long)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (unsigned long)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (unsigned long)(c - 'A' + 10);
        else return 0;
        v = (v << 4) | d;
    }
    *ok = 1;
    return v;
}

static int read_full(int fd, void *buf, unsigned long size) {
    unsigned char *p = (unsigned char *)buf;
    unsigned long done = 0;
    while (done < size) {
        long n = read(fd, p + done, size - done);
        if (n <= 0) return -1;
        done += (unsigned long)n;
    }
    return 0;
}

static int skip_full(int fd, unsigned long size) {
    unsigned char tmp[256];
    while (size) {
        unsigned long n = size > sizeof(tmp) ? sizeof(tmp) : size;
        if (read_full(fd, tmp, n) < 0) return -1;
        size -= n;
    }
    return 0;
}

static unsigned long align4(unsigned long n) { return (n + 3UL) & ~3UL; }

static int safe_payload_path(const char *path) {
    const char *p;
    if (!path || path[0] != '/') return 0;
    if (path[1] == '/') return 0;
    p = path;
    while (*p) {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0')) return 0;
        p++;
    }
    if (strstr(path, "/PMP/") || strcmp(path, "/PMP") == 0) return 0;
    return 1;
}

static int mkdir_one(const char *path) {
    struct stat st;
    if (!path || !path[0]) return -1;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    if (mkdir(path) == 0) return 0;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) ? 0 : -1;
}

static int mkdir_p(const char *path) {
    char tmp[PMP_MAX_PATH];
    unsigned long i;
    unsigned long len;
    if (!path || !path[0]) return -1;
    len = strlen(path);
    if (len >= sizeof(tmp)) return -1;
    strcpy(tmp, path);
    if (tmp[len - 1] == '/') tmp[len - 1] = '\0';
    if (strcmp(tmp, "/") == 0) return 0;
    for (i = 1; i < strlen(tmp); i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            if (mkdir_one(tmp) < 0) return -1;
            tmp[i] = '/';
        }
    }
    return mkdir_one(tmp);
}

static int parent_dir(const char *path, char *out, unsigned long outsz) {
    unsigned long len, i;
    if (!path || !out || outsz < 2) return -1;
    len = strlen(path);
    if (len == 0 || len >= outsz) return -1;
    i = len;
    while (i > 0 && path[i - 1] != '/') i--;
    if (i == 0) {
        strcpy(out, ".");
        return 0;
    }
    if (i == 1) {
        strcpy(out, "/");
        return 0;
    }
    if (i >= outsz) return -1;
    memcpy(out, path, i - 1);
    out[i - 1] = '\0';
    return 0;
}

static int parse_entry_header(const unsigned char hdr[CPIO_HDR_SIZE],
                              unsigned long *mode, unsigned long *size,
                              unsigned long *namesz) {
    int ok1, ok2, ok3;
    if (memcmp(hdr, CPIO_MAGIC, 6) != 0) return -1;
    *mode = hex_u32(hdr + 14, 8, &ok1);
    *size = hex_u32(hdr + 54, 8, &ok2);
    *namesz = hex_u32(hdr + 94, 8, &ok3);
    return (ok1 && ok2 && ok3) ? 0 : -1;
}

static int manifest_set(struct pmp_manifest *m, const char *key, const char *value) {
    if (strcmp(key, "format") == 0) { strncpy(m->format, value, sizeof(m->format)-1); m->format[sizeof(m->format)-1]=0; }
    else if (strcmp(key, "name") == 0) { strncpy(m->name, value, sizeof(m->name)-1); m->name[sizeof(m->name)-1]=0; }
    else if (strcmp(key, "version") == 0) { strncpy(m->version, value, sizeof(m->version)-1); m->version[sizeof(m->version)-1]=0; }
    else if (strcmp(key, "arch") == 0) { strncpy(m->arch, value, sizeof(m->arch)-1); m->arch[sizeof(m->arch)-1]=0; }
    else if (strcmp(key, "description") == 0) { strncpy(m->description, value, sizeof(m->description)-1); m->description[sizeof(m->description)-1]=0; }
    else if (strcmp(key, "depends") == 0) { strncpy(m->depends, value, sizeof(m->depends)-1); m->depends[sizeof(m->depends)-1]=0; }
    return 0;
}

static int parse_manifest_text(const char *text, unsigned long len, struct pmp_manifest *m) {
    char line[PMP_MAX_LINE];
    unsigned long pos = 0;
    memset(m, 0, sizeof(*m));
    while (pos < len) {
        unsigned long j = 0;
        unsigned long start = pos;
        char *eq;
        while (pos < len && text[pos] != '\n' && j < sizeof(line)-1) {
            line[j++] = text[pos++];
        }
        if (pos < len && text[pos] == '\n') pos++;
        line[j] = '\0';
        if (j == 0 || line[0] == '#') continue;
        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        while (*++eq == ' ' || *eq == '\t') {}
        while (j && (line[j-1] == ' ' || line[j-1] == '\t')) line[--j] = '\0';
        manifest_set(m, line, eq);
        (void)start;
    }
    if (strcmp(m->format, "PMP1") != 0) return -1;
    if (!m->name[0] || !m->version[0] || !m->arch[0]) return -1;
    return 0;
}

static int scan_package(const char *pkg, struct pmp_manifest *m,
                        struct pmp_entry *entries, int *entry_count,
                        unsigned long *package_size) {
    int fd, count = 0, found_manifest = 0;
    unsigned long off = 0;
    unsigned char hdr[CPIO_HDR_SIZE];
    char name[PMP_MAX_PATH];
    char manifest[PMP_MAX_MANIFEST];

    fd = open(pkg, O_RDONLY);
    if (fd < 0) return -1;
    for (;;) {
        unsigned long mode, size, namesz;
        unsigned long name_start, data_start;
        long n;
        if (read_full(fd, hdr, sizeof(hdr)) < 0) { close(fd); return -1; }
        off += sizeof(hdr);
        if (parse_entry_header(hdr, &mode, &size, &namesz) < 0 || namesz == 0 || namesz >= sizeof(name)) { close(fd); return -1; }
        name_start = off;
        if (read_full(fd, name, namesz) < 0) { close(fd); return -1; }
        off += namesz;
        name[namesz - 1] = '\0';
        off = align4(off);
        /* CPIO's mandatory end marker is not a filesystem payload path. */
        if (strcmp(name, "TRAILER!!!") == 0) {
            if (size != 0) { close(fd); return -1; }
            break;
        }
        if (!safe_payload_path(name) && strcmp(name, "PMP/MANIFEST") != 0) { close(fd); return -1; }

        /* The name field is 4-byte padded. Move past that padding before
           consuming the entry's data; otherwise MANIFEST starts with the
           padding NUL byte and every otherwise-valid package is rejected. */
        if (lseek(fd, (long)off, SEEK_SET) < 0) { close(fd); return -1; }
        data_start = off;
        if (strcmp(name, "PMP/MANIFEST") == 0) {
            if (size >= sizeof(manifest)) { close(fd); return -1; }
            if (read_full(fd, manifest, size) < 0) { close(fd); return -1; }
            manifest[size] = '\0';
            if (parse_manifest_text(manifest, size, m) < 0) { close(fd); return -1; }
            found_manifest = 1;
            off += size;
        } else {
            if (count >= PMP_MAX_ENTRIES) { close(fd); return -1; }
            strncpy(entries[count].path, name[0] == '/' ? name : name, sizeof(entries[count].path)-1);
            entries[count].path[sizeof(entries[count].path)-1] = '\0';
            entries[count].size = size;
            entries[count].mode = (unsigned int)mode;
            entries[count].data_off = data_start;
            entries[count].is_dir = ((mode & 0xF000UL) == 0x4000UL);
            count++;
            if (skip_full(fd, size) < 0) { close(fd); return -1; }
            off += size;
        }
        (void)name_start;
        n = (long)off;
        (void)n;
        off = align4(off);
        if (lseek(fd, (long)off, SEEK_SET) < 0) { close(fd); return -1; }
    }
    close(fd);
    if (!found_manifest) return -1;
    *entry_count = count;
    if (package_size) {
        struct stat st;
        if (stat(pkg, &st) == 0) *package_size = (unsigned long)st.st_size;
        else *package_size = 0;
    }
    return 0;
}

#include "pmp_remote.inc"

static int is_installed(const char *name, char *version, unsigned long versz) {
    int fd;
    char path[PMP_MAX_PATH];
    char line[128];
    snprintf(path, sizeof(path), "%s/%s.manifest", PMP_STATE_DIR, name);
    fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    while (read(fd, line, sizeof(line)-1) > 0) {
        /* metadata presence is enough; version is not required by this first resolver */
        break;
    }
    close(fd);
    if (version) version[0] = 0;
    (void)versz;
    return 1;
}

static int read_text_file(const char *path, char *buf, unsigned long cap) {
    int fd;
    long n;
    if (cap == 0) return -1;
    fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0) return -1;
    buf[n] = '\0';
    return (int)n;
}

static int installed_version(const char *name, char *out, unsigned long outsz) {
    char path[PMP_MAX_PATH];
    char text[PMP_MAX_MANIFEST];
    char *p;
    int n;
    if (!name || !pmp_name_ok(name) || !out || outsz == 0) return 0;
    snprintf(path, sizeof(path), "%s/%s.manifest", PMP_STATE_DIR, name);
    n = read_text_file(path, text, sizeof(text));
    if (n < 0) return 0;
    out[0] = '\0';
    p = text;
    while (*p) {
        char *e = strchr(p, '\n');
        unsigned long len = e ? (unsigned long)(e-p) : (unsigned long)strlen(p);
        if (len > 8 && strncmp(p, "version=", 8) == 0) {
            unsigned long vlen = len - 8;
            if (vlen >= outsz) vlen = outsz - 1;
            memcpy(out, p + 8, vlen); out[vlen] = '\0';
            return 1;
        }
        if (!e) break;
        p = e + 1;
    }
    /* The state file exists; older installations without a parsed version are
       still considered installed for unconstrained dependencies. */
    return 1;
}

static int copy_package_file(int fd, unsigned long off, unsigned long size, const char *dst, unsigned int mode) {
    int out;
    char parent[PMP_MAX_PATH];
    unsigned char buf[4096];
    unsigned long left = size;
    if (size > 524288UL) return -1;
    if (lseek(fd, (long)off, SEEK_SET) < 0) return -1;
    if (parent_dir(dst, parent, sizeof(parent)) < 0) return -1;
    if (mkdir_p(parent) < 0) return -1;
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, (int)(mode & 0777));
    if (out < 0) return -1;
    while (left) {
        unsigned long chunk = left > sizeof(buf) ? sizeof(buf) : left;
        long n = read(fd, buf, chunk);
        if (n <= 0 || (unsigned long)n != chunk) { close(out); return -1; }
        if (write(out, buf, chunk) != (long)chunk) { close(out); return -1; }
        left -= chunk;
    }
    close(out);
    (void)chmod(dst, (int)(mode & 0777));
    return 0;
}

static int write_text_file(const char *path, const char *text) {
    int fd;
    char parent[PMP_MAX_PATH];
    if (parent_dir(path, parent, sizeof(parent)) < 0) return -1;
    if (mkdir_p(parent) < 0) return -1;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    if (write(fd, text, strlen(text)) != (long)strlen(text)) { close(fd); return -1; }
    close(fd);
    return 0;
}

static int append_installed(const char *name, const char *version) {
    int fd;
    char line[160];
    fd = open(PMP_INDEX_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return -1;
    snprintf(line, sizeof(line), "%s|%s\n", name, version);
    if (write(fd, line, strlen(line)) != (long)strlen(line)) { close(fd); return -1; }
    close(fd);
    return 0;
}

static int install_dependencies(const char *depends, const char *self, int depth);

static int install_one(const char *pkg, int depth) {
    struct pmp_manifest m;
    struct pmp_entry entries[PMP_MAX_ENTRIES];
    int count = 0, fd, i;
    char dest[PMP_MAX_PATH];
    char meta[PMP_MAX_MANIFEST];
    char manifest_path[PMP_MAX_PATH];
    if (depth >= PMP_MAX_DEPTH) { err("dependency depth exceeded"); return -1; }
    if (scan_package(pkg, &m, entries, &count, NULL) < 0) { err("invalid package"); return -1; }
    if (strcmp(m.arch, "x86_64") != 0) { err("package architecture is not x86_64"); return -1; }
    for (i = 0; i < depth; i++) {
        if (strcmp(pmp_install_stack[i], m.name) == 0) { err("dependency cycle detected"); return -1; }
    }
    strncpy(pmp_install_stack[depth], m.name, sizeof(pmp_install_stack[depth])-1);
    pmp_install_stack[depth][sizeof(pmp_install_stack[depth])-1] = '\0';
    if (install_dependencies(m.depends, m.name, depth) < 0) return -1;
    if (is_installed(m.name, NULL, 0)) {
        printf("pmp: %s %s already installed\n", m.name, m.version);
        return 0;
    }

    if (mkdir_p(PMP_PREFIX) < 0 || mkdir_p(PMP_STATE_DIR) < 0) { err("cannot create package prefix"); return -1; }
    fd = open(pkg, O_RDONLY);
    if (fd < 0) { err("cannot open package"); return -1; }
    for (i = 0; i < count; i++) {
        if (!safe_payload_path(entries[i].path)) { close(fd); return -1; }
        if (entries[i].is_dir) {
            snprintf(dest, sizeof(dest), "%s%s", PMP_PREFIX, entries[i].path);
            if (mkdir_p(dest) < 0) { close(fd); return -1; }
        } else {
            snprintf(dest, sizeof(dest), "%s%s", PMP_PREFIX, entries[i].path);
            if (copy_package_file(fd, entries[i].data_off, entries[i].size, dest, entries[i].mode) < 0) {
                close(fd); err("cannot extract package file (filesystem may be read-only or file too large)"); return -1;
            }
        }
    }
    close(fd);

    snprintf(manifest_path, sizeof(manifest_path), "%s/%s.manifest", PMP_STATE_DIR, m.name);
    snprintf(meta, sizeof(meta), "format=%s\nname=%s\nversion=%s\narch=%s\ndescription=%s\ndepends=%s\n",
             m.format, m.name, m.version, m.arch, m.description, m.depends);
    {
        char files_path[PMP_MAX_PATH];
        int listfd;
        snprintf(files_path, sizeof(files_path), "%s/%s.files", PMP_STATE_DIR, m.name);
        listfd = open(files_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (listfd < 0) { err("could not write package file list"); return -1; }
        for (i = 0; i < count; i++) {
            if (!entries[i].is_dir) {
                if (write(listfd, entries[i].path, strlen(entries[i].path)) != (long)strlen(entries[i].path) ||
                    write(listfd, "\n", 1) != 1) { close(listfd); return -1; }
            }
        }
        close(listfd);
    }
    if (write_text_file(manifest_path, meta) < 0 || append_installed(m.name, m.version) < 0) {
        err("installed files but could not write package database");
        return -1;
    }
    printf("pmp: installed %s %s\n", m.name, m.version);
    printf("pmp: prefix=%s\n", PMP_PREFIX);
    return 0;
}

static int install_dependencies(const char *depends, const char *self, int depth) {
    char list[256];
    char *p;
    if (!depends || !depends[0]) return 0;
    if (depth >= PMP_MAX_DEPTH) { err("dependency depth exceeded"); return -1; }
    strncpy(list, depends, sizeof(list)-1); list[sizeof(list)-1] = '\0';
    p = list;
    while (*p) {
        char *comma = strchr(p, ',');
        char token[128], depname[PMP_MAX_NAME], op[3], required[32];
        char installed[32], pkg[PMP_MAX_PATH];
        unsigned long n;
        if (comma) *comma = '\0';
        while (*p == ' ' || *p == '\t') p++;
        n = strlen(p);
        while (n && (p[n-1] == ' ' || p[n-1] == '\t')) p[--n] = '\0';
        if (n >= sizeof(token)) { err("dependency specification too long"); return -1; }
        strcpy(token, p);
        if (token[0]) {
            if (pmp_parse_dependency(token, depname, sizeof(depname), op, sizeof(op), required, sizeof(required)) < 0) {
                err("invalid dependency specification; use name or name>=version"); return -1;
            }
            if (strcmp(depname, self) == 0) { err("dependency cycle detected"); return -1; }
            for (int si = 0; si <= depth && si < PMP_MAX_DEPTH; si++) {
                if (pmp_install_stack[si][0] && strcmp(pmp_install_stack[si], depname) == 0) {
                    err("dependency cycle detected"); return -1;
                }
            }
            if (installed_version(depname, installed, sizeof(installed))) {
                if (op[0] && (!installed[0] || !pmp_version_satisfies(installed, op, required))) {
                    printf("pmp: installed dependency %s %s does not satisfy %s%s%s\n",
                           depname, installed[0] ? installed : "(unknown)", depname, op, required);
                    err("remove the incompatible package, then retry installation");
                    return -1;
                }
            } else {
                if (resolve_repo(depname, op, required, pkg, sizeof(pkg), NULL, 0, NULL, 0) < 0) {
                    if (op[0]) printf("pmp: no repository version of %s satisfies %s%s\n", depname, op, required);
                    else printf("pmp: package %s not found in any repository\n", depname);
                    return -1;
                }
                if (install_one(pkg, depth + 1) < 0) return -1;
            }
        }
        if (!comma) break;
        p = comma + 1;
    }
    return 0;
}

static int cmd_info(const char *arg) {
    char pkg[PMP_MAX_PATH];
    struct pmp_manifest m;
    struct pmp_entry entries[PMP_MAX_ENTRIES];
    int count = 0, i;
    if (package_path_from_arg(arg, pkg, sizeof(pkg)) < 0) { err("package not found in repository"); return 1; }
    if (scan_package(pkg, &m, entries, &count, NULL) < 0) { err("invalid package"); return 1; }
    printf("name: %s\nversion: %s\narch: %s\ndescription: %s\ndepends: %s\nfiles: %d\n",
           m.name, m.version, m.arch, m.description, m.depends[0] ? m.depends : "(none)", count);
    for (i = 0; i < count; i++) printf("  %s%s\n", entries[i].is_dir ? "[dir] " : "", entries[i].path);
    return 0;
}

static int cmd_verify(const char *arg) {
    char pkg[PMP_MAX_PATH];
    struct pmp_manifest m;
    struct pmp_entry entries[PMP_MAX_ENTRIES];
    int count = 0;
    unsigned long total = 0;
    int i;
    if (package_path_from_arg(arg, pkg, sizeof(pkg)) < 0) { err("package not found"); return 1; }
    if (scan_package(pkg, &m, entries, &count, NULL) < 0) { err("invalid or corrupt PMP1 package"); return 1; }
    for (i = 0; i < count; i++) total += entries[i].size;
    printf("pmp: OK %s-%s (%d files, %lu bytes payload)\n", m.name, m.version, count, total);
    return 0;
}

static int cmd_repo(void) {
    return pmp_repo_command();
}

static int cmd_installed(void) {
    int fd;
    char c;
    fd = open(PMP_INDEX_FILE, O_RDONLY);
    if (fd < 0) {
        printf("pmp: no packages installed\n");
        return 0;
    }
    printf("NAME VERSION\n");
    while (read(fd, &c, 1) == 1) write(1, &c, 1);
    close(fd);
    return 0;
}

static int cmd_install(const char *arg) {
    char pkg[PMP_MAX_PATH];
    if (package_path_from_arg(arg, pkg, sizeof(pkg)) < 0) { err("package not found; use 'pmp repo' or a .pmp path"); return 1; }
    printf("pmp: installing %s\n", pkg);
    return install_one(pkg, 0) == 0 ? 0 : 1;
}

static int pmp_find_reverse_dependency(const char *name, char *requiring, unsigned long reqsz) {
    char index_data[16384];
    char *line;
    if (read_text_file(PMP_INDEX_FILE, index_data, sizeof(index_data)) < 0) return 0;
    line = index_data;
    while (*line) {
        char pkgname[PMP_MAX_NAME];
        char *end = strchr(line, '\n');
        unsigned long n = 0;
        char path[PMP_MAX_PATH], manifest[PMP_MAX_MANIFEST];
        struct pmp_manifest m;
        char *comma;
        if (end) *end = '\0';
        while (line[n] && line[n] != '|' && n < sizeof(pkgname)-1) { pkgname[n] = line[n]; n++; }
        pkgname[n] = '\0';
        if (pkgname[0] && strcmp(pkgname, name) != 0 && pmp_name_ok(pkgname)) {
            snprintf(path, sizeof(path), "%s/%s.manifest", PMP_STATE_DIR, pkgname);
            if (read_text_file(path, manifest, sizeof(manifest)) >= 0 && parse_manifest_text(manifest, strlen(manifest), &m) == 0) {
                char deps[256];
                strncpy(deps, m.depends, sizeof(deps)-1); deps[sizeof(deps)-1] = '\0';
                comma = deps;
                while (*comma) {
                    char *next = strchr(comma, ',');
                    char dep[PMP_MAX_NAME], op[3], ver[32];
                    if (next) *next = '\0';
                    if (pmp_parse_dependency(comma, dep, sizeof(dep), op, sizeof(op), ver, sizeof(ver)) == 0 && strcmp(dep, name) == 0) {
                        if (requiring && reqsz) { strncpy(requiring, pkgname, reqsz-1); requiring[reqsz-1] = '\0'; }
                        if (end) *end = '\n';
                        return 1;
                    }
                    if (!next) break;
                    comma = next + 1;
                }
            }
        }
        if (!end) break;
        *end = '\n'; line = end + 1;
    }
    return 0;
}

static int cmd_remove(const char *name) {
    char files_path[PMP_MAX_PATH];
    char manifest_path[PMP_MAX_PATH];
    char index_path[PMP_MAX_PATH];
    char content[16384];
    char index_data[16384];
    char *p;
    int fd;
    char requiring[PMP_MAX_NAME];
    if (!pmp_name_ok(name)) { err("invalid package name"); return 1; }
    if (pmp_find_reverse_dependency(name, requiring, sizeof(requiring))) {
        printf("pmp: cannot remove %s; required by %s\n", name, requiring);
        return 1;
    }
    snprintf(files_path, sizeof(files_path), "%s/%s.files", PMP_STATE_DIR, name);
    snprintf(manifest_path, sizeof(manifest_path), "%s/%s.manifest", PMP_STATE_DIR, name);
    if (access(manifest_path, F_OK) != 0) {
        err("package is not installed"); return 1;
    }
    if (read_text_file(files_path, content, sizeof(content)) < 0) {
        err("package has no file list; refusing unsafe remove"); return 1;
    }

    p = content;
    while (*p) {
        char path[PMP_MAX_PATH];
        unsigned long n = 0;
        while (*p && *p != '\n' && n < sizeof(path)-1) path[n++] = *p++;
        path[n] = '\0';
        if (*p == '\n') p++;
        if (!path[0]) continue;
        snprintf(path, sizeof(path), "%s%s", PMP_PREFIX, path);
        (void)unlink(path);
    }

    (void)unlink(files_path);
    (void)unlink(manifest_path);

    snprintf(index_path, sizeof(index_path), "%s", PMP_INDEX_FILE);
    if (read_text_file(index_path, index_data, sizeof(index_data)) == 0) {
        int outfd = open(index_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (outfd >= 0) {
            char *line = index_data;
            while (*line) {
                char saved;
                char *nl = strchr(line, '\n');
                if (nl) { saved = *nl; *nl = '\0'; }
                else saved = 0;
                if (!(strncmp(line, name, strlen(name)) == 0 && line[strlen(name)] == '|')) {
                    if (write(outfd, line, strlen(line)) == (long)strlen(line))
                        (void)write(outfd, "\n", 1);
                }
                if (!nl) break;
                *nl = saved;
                line = nl + 1;
            }
            close(outfd);
        }
    }
    printf("pmp: removed %s\n", name);
    return 0;
}

static void usage(void) {
    printf("Pinex Package Manager (pmp)\n\n");
    printf("usage:\n");
    printf("  pmp repo                         list local and cached remote packages\n");
    printf("  pmp remote show                  show configured HTTP repository URL\n");
    printf("  pmp remote set <url>             configure an HTTP repository\n");
    printf("  pmp update [url]                 download and validate repository index\n");
    printf("  pmp search <text>                search available packages\n");
    printf("  pmp installed                    list installed packages\n");
    printf("  pmp info <name|file.pmp>         show package metadata\n");
    printf("  pmp verify <name|file.pmp>       validate a package\n");
    printf("  pmp install <name|file.pmp>      install into %s\n", PMP_PREFIX);
    printf("  pmp remove <name>                remove from the writable Stage 5 prefix\n");
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "help") == 0 || strcmp(argv[1], "--help") == 0) { usage(); return 0; }
    if (strcmp(argv[1], "repo") == 0 || strcmp(argv[1], "list") == 0) return cmd_repo();
    if (strcmp(argv[1], "remote") == 0) {
        if (argc == 2 || (argc == 3 && strcmp(argv[2], "show") == 0)) return pmp_remote_show_command();
        if (argc == 4 && strcmp(argv[2], "set") == 0) return pmp_remote_set_command(argv[3]);
        usage(); return 1;
    }
    if (strcmp(argv[1], "update") == 0) return pmp_update_command(argc >= 3 ? argv[2] : NULL);
    if (strcmp(argv[1], "search") == 0 && argc >= 3) return pmp_search_command(argv[2]);
    if (strcmp(argv[1], "installed") == 0) return cmd_installed();
    if (strcmp(argv[1], "info") == 0 && argc >= 3) return cmd_info(argv[2]);
    if (strcmp(argv[1], "verify") == 0 && argc >= 3) return cmd_verify(argv[2]);
    if (strcmp(argv[1], "install") == 0 && argc >= 3) return cmd_install(argv[2]);
    if (strcmp(argv[1], "remove") == 0 && argc >= 3) return cmd_remove(argv[2]);
    usage();
    return 1;
}

__attribute__((naked)) void _start(void) {
    __asm__ volatile(
        "xorq %%rbp, %%rbp\n\t"
        "popq %%rdi\n\t"
        "movq %%rsp, %%rsi\n\t"
        "andq $-16, %%rsp\n\t"
        "call main\n\t"
        "movq %%rax, %%rdi\n\t"
        "movl $0, %%eax\n\t"
        "int $0x80\n\t"
        ::: "memory"
    );
}
