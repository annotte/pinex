/* Remote repository, HTTP/1.0 client, version-aware resolver and SHA-256 support. */
#define PINEX_AF_INET 2
#define PINEX_SOCK_STREAM 1
int socket(int domain, int type, int protocol);
int connect(int sock, unsigned int ip, unsigned short port);
int send(int sock, const void *buf, unsigned long len);
long recv(int sock, void *buf, unsigned long len);
int socket_close(int sock);
unsigned long net_dns_resolve(const char *name);

#define PMP_REMOTE_DIR       "/home/live/.pmp/repo"
#define PMP_REMOTE_INDEX     PMP_REMOTE_DIR "/index"
#define PMP_REMOTE_URL_FILE  PMP_REMOTE_DIR "/url"
#define PMP_DOWNLOAD_DIR     "/home/live/.pmp/cache"
#define PMP_MAX_URL          768
#define PMP_MAX_INDEX_SIZE   65536UL
#define PMP_MAX_DOWNLOAD     (32UL * 1024UL * 1024UL)
#define PMP_MAX_REPO_RECORDS 256

static int read_text_file(const char *path, char *buf, unsigned long cap);
static int write_full_fd(int fd, const void *buf, unsigned long len) {
    const unsigned char *p = (const unsigned char *)buf;
    while (len) {
        long w = write(fd, p, len);
        if (w <= 0) return -1;
        p += (unsigned long)w; len -= (unsigned long)w;
    }
    return 0;
}
static char pmp_remote_index_buffer[PMP_MAX_INDEX_SIZE + 1];

struct pmp_repo_record {
    char name[PMP_MAX_NAME];
    char version[32];
    char arch[32];
    char location[PMP_MAX_URL];
    char depends[256];
    char sha256[65];
    int remote;
};

struct pmp_http_url {
    char host[160];
    char host_header[192];
    char origin[224];
    char path[512];
    unsigned short port;
    unsigned long ip;
};

static char pmp_install_stack[PMP_MAX_DEPTH][PMP_MAX_NAME];

static int pmp_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int pmp_name_ok(const char *s) {
    unsigned long n = 0;
    if (!s || !*s || strcmp(s, ".") == 0 || strcmp(s, "..") == 0) return 0;
    for (; *s; s++, n++) {
        char c = *s;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '+')) return 0;
        if (n >= PMP_MAX_NAME - 1) return 0;
    }
    return 1;
}

static int pmp_ci_equal_n(const char *a, const char *b, unsigned long n) {
    unsigned long i;
    for (i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
        if (x != y) return 0;
        if (!x || !y) return x == y;
    }
    return 1;
}

static int pmp_has_prefix_ci(const char *s, const char *prefix) {
    return pmp_ci_equal_n(s, prefix, strlen(prefix));
}

static unsigned long pmp_parse_decimal(const char *s, unsigned long maxv, int *ok) {
    unsigned long v = 0;
    *ok = 0;
    if (!s || !*s) return 0;
    while (*s) {
        unsigned long d;
        if (*s < '0' || *s > '9') return 0;
        d = (unsigned long)(*s++ - '0');
        if (v > (maxv - d) / 10UL) return 0;
        v = v * 10UL + d;
    }
    *ok = 1;
    return v;
}

static unsigned long pmp_ipv4_parse(const char *s) {
    unsigned long ip = 0, oct = 0;
    int parts = 0, digits = 0;
    if (!s || !*s) return 0;
    while (*s) {
        if (*s >= '0' && *s <= '9') {
            oct = oct * 10UL + (unsigned long)(*s++ - '0');
            digits = 1;
            if (oct > 255) return 0;
        } else if (*s == '.') {
            if (!digits || parts >= 3) return 0;
            ip = (ip << 8) | oct;
            oct = 0; digits = 0; parts++; s++;
        } else return 0;
    }
    if (!digits || parts != 3 || oct > 255) return 0;
    return (ip << 8) | oct;
}

static int pmp_parse_http_url(const char *url, struct pmp_http_url *u, int resolve_host) {
    const char *a, *e, *p;
    char authority[192];
    unsigned long alen;
    unsigned short port = 80;
    if (!url || !u || strncmp(url, "http://", 7) != 0) return -1;
    memset(u, 0, sizeof(*u));
    a = url + 7;
    e = a;
    while (*e && *e != '/' && *e != '?' && *e != '#') e++;
    alen = (unsigned long)(e - a);
    if (!alen || alen >= sizeof(authority)) return -1;
    for (unsigned long ai = 0; ai < alen; ai++) if (a[ai] == '@') return -1;
    memcpy(authority, a, alen); authority[alen] = '\0';
    p = strchr(authority, ':');
    if (p) {
        char portbuf[8];
        unsigned long pn = (unsigned long)(strlen(p + 1));
        int ok;
        if (pn == 0 || pn >= sizeof(portbuf)) return -1;
        memcpy(portbuf, p + 1, pn + 1);
        port = (unsigned short)pmp_parse_decimal(portbuf, 65535, &ok);
        if (!ok || port == 0) return -1;
        if ((unsigned long)(p - authority) >= sizeof(u->host)) return -1;
        memcpy(u->host, authority, (unsigned long)(p - authority));
        u->host[p - authority] = '\0';
    } else {
        if (strlen(authority) >= sizeof(u->host)) return -1;
        strcpy(u->host, authority);
    }
    if (!u->host[0]) return -1;
    for (unsigned long hi = 0; u->host[hi]; hi++) {
        char hc = u->host[hi];
        if (!((hc >= 'a' && hc <= 'z') || (hc >= 'A' && hc <= 'Z') ||
              (hc >= '0' && hc <= '9') || hc == '.' || hc == '-')) return -1;
    }
    u->port = port;
    if (port == 80) {
        if (snprintf(u->host_header, sizeof(u->host_header), "%s", u->host) < 0 ||
            snprintf(u->origin, sizeof(u->origin), "http://%s", u->host) < 0) return -1;
    } else {
        if (snprintf(u->host_header, sizeof(u->host_header), "%s:%u", u->host, (unsigned)port) < 0 ||
            snprintf(u->origin, sizeof(u->origin), "http://%s:%u", u->host, (unsigned)port) < 0) return -1;
    }
    if (*e == '/') {
        if (strlen(e) >= sizeof(u->path)) return -1;
        strcpy(u->path, e);
    } else strcpy(u->path, "/");
    if (strchr(u->path, '#')) return -1;
    for (unsigned long pi = 0; u->path[pi]; pi++) {
        char pc = u->path[pi];
        if (!((pc >= 'a' && pc <= 'z') || (pc >= 'A' && pc <= 'Z') ||
              (pc >= '0' && pc <= '9') || pc == '/' || pc == '.' || pc == '_' ||
              pc == '-' || pc == '~' || pc == '%' || pc == '+' || pc == '?' ||
              pc == '&' || pc == '=')) return -1;
    }
    if (resolve_host) {
        u->ip = pmp_ipv4_parse(u->host);
        if (!u->ip) u->ip = net_dns_resolve(u->host);
        if (!u->ip) return -1;
    }
    return 0;
}

static int pmp_normalize_base(const char *input, char *out, unsigned long cap) {
    struct pmp_http_url u;
    unsigned long n;
    char tmp[PMP_MAX_URL];
    if (!input || !out || cap < 12 || strchr(input, '?') || strchr(input, '#')) return -1;
    while (*input && pmp_is_space(*input)) input++;
    n = strlen(input);
    while (n && pmp_is_space(input[n-1])) n--;
    if (!n || n >= sizeof(tmp)) return -1;
    memcpy(tmp, input, n); tmp[n] = '\0';
    if (pmp_parse_http_url(tmp, &u, 0) < 0) return -1;
    if (n >= cap) return -1;
    if (tmp[n-1] != '/') {
        if (n + 1 >= cap) return -1;
        tmp[n++] = '/'; tmp[n] = '\0';
    }
    strcpy(out, tmp);
    return 0;
}

static int pmp_join_url(const char *base, const char *location, char *out, unsigned long cap) {
    struct pmp_http_url u;
    int n;
    if (!base || !location || !out || cap < 2) return -1;
    if (strncmp(location, "http://", 7) == 0) {
        if (strlen(location) >= cap) return -1;
        strcpy(out, location); return 0;
    }
    if (pmp_parse_http_url(base, &u, 0) < 0) return -1;
    if (location[0] == '/') n = snprintf(out, cap, "%s%s", u.origin, location);
    else {
        unsigned long bl = strlen(base);
        if (bl && base[bl-1] == '/') n = snprintf(out, cap, "%s%s", base, location);
        else n = snprintf(out, cap, "%s/%s", base, location);
    }
    return (n < 0 || (unsigned long)n >= cap) ? -1 : 0;
}

static int pmp_read_remote_base(char *out, unsigned long cap) {
    char buf[PMP_MAX_URL];
    int n = read_text_file(PMP_REMOTE_URL_FILE, buf, sizeof(buf));
    if (n < 0) return -1;
    return pmp_normalize_base(buf, out, cap);
}

static int pmp_save_remote_base(const char *input) {
    char base[PMP_MAX_URL];
    int fd;
    if (pmp_normalize_base(input, base, sizeof(base)) < 0) return -1;
    if (mkdir_p(PMP_REMOTE_DIR) < 0) return -1;
    fd = open(PMP_REMOTE_URL_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    if (write_full_fd(fd, base, strlen(base)) < 0 || write_full_fd(fd, "\n", 1) < 0) {
        close(fd); return -1;
    }
    close(fd);
    return 0;
}

/* Small, streaming SHA-256 implementation used to authenticate package bytes
   against the digest in the fetched repository index. */
#include "pmp_sha256.h"

static int pmp_sha256_file(const char *path, char hex[65]) {
    static const char digits[] = "0123456789abcdef";
    struct pmp_sha256_ctx ctx;
    unsigned char block[2048], digest[32];
    int fd = open(path, O_RDONLY);
    long n;
    unsigned int i;
    if (fd < 0) return -1;
    pmp_sha256_init(&ctx);
    while ((n = read(fd, block, sizeof(block))) > 0) pmp_sha256_update(&ctx, block, (unsigned long)n);
    close(fd);
    if (n < 0) return -1;
    pmp_sha256_final(&ctx, digest);
    for (i = 0; i < 32; i++) { hex[i*2]=digits[digest[i]>>4]; hex[i*2+1]=digits[digest[i]&15]; }
    hex[64]='\0'; return 0;
}
static int pmp_digest_equal(const char *a, const char *b) {
    unsigned long i;
    if (!a || !b || strlen(a) != 64 || strlen(b) != 64) return 0;
    for (i = 0; i < 64; i++) { int x=pmp_hex_digit(a[i]), y=pmp_hex_digit(b[i]); if (x < 0 || y < 0 || x != y) return 0; }
    return 1;
}

static int pmp_write_body(int fd, const void *buf, unsigned long n) {
    const unsigned char *p = (const unsigned char *)buf;
    while (n) {
        long w = write(fd, p, n);
        if (w <= 0) return -1;
        p += (unsigned long)w; n -= (unsigned long)w;
    }
    return 0;
}

static int pmp_http_headers(const char *header, unsigned long len, unsigned long *content_len, int *has_content_len) {
    unsigned long pos = 0;
    char line[256];
    int first = 1;
    *has_content_len = 0; *content_len = 0;
    while (pos < len) {
        unsigned long n = 0;
        while (pos < len && header[pos] != '\n' && n < sizeof(line)-1) line[n++] = header[pos++];
        if (pos < len && header[pos] == '\n') pos++;
        if (n && line[n-1] == '\r') n--;
        line[n] = '\0';
        if (first) {
            first = 0;
            if (strncmp(line, "HTTP/", 5) != 0 || strlen(line) < 12 || line[9] != '2' || line[10] != '0' || line[11] != '0') return -1;
        } else if (pmp_has_prefix_ci(line, "content-length:")) {
            char *v = line + 15; int ok;
            while (*v == ' ' || *v == '\t') v++;
            *content_len = pmp_parse_decimal(v, PMP_MAX_DOWNLOAD, &ok);
            if (!ok) return -1;
            *has_content_len = 1;
        } else if (pmp_has_prefix_ci(line, "transfer-encoding:") && strstr(line, "chunked")) {
            return -1; /* HTTP/1.0 close-delimited response only; chunked is intentionally unsupported. */
        }
    }
    return first ? -1 : 0;
}

/* GET a response into memory (mem/cap) or a destination file. */
static int pmp_http_get(const char *url, char *mem, unsigned long cap, const char *dest, unsigned long *body_len) {
    struct pmp_http_url u;
    char request[1024], header[2048];
    unsigned long req_len, hlen = 0, used = 0, expected = 0;
    int sock = -1, outfd = -1, got_header = 0, has_len = 0, failed = 0;
    unsigned long total = 0;
    int nreq;
    unsigned char buf[1024];
    if ((!mem || cap < 2) && !dest) return -1;
    if (pmp_parse_http_url(url, &u, 1) < 0) { err("invalid URL or DNS lookup failed (only http:// is supported)"); return -1; }
    sock = socket(PINEX_AF_INET, PINEX_SOCK_STREAM, 0);
    if (sock < 0 || connect(sock, (unsigned int)u.ip, u.port) < 0) { if (sock >= 0) socket_close(sock); err("TCP connection failed"); return -1; }
    nreq = snprintf(request, sizeof(request), "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: Pinex-PMP/1.0\r\nConnection: close\r\n\r\n", u.path, u.host_header);
    if (nreq < 0 || (unsigned long)nreq >= sizeof(request)) { socket_close(sock); return -1; }
    req_len = (unsigned long)nreq;
    for (unsigned long pos = 0; pos < req_len;) {
        unsigned long chunk = req_len - pos; int r;
        if (chunk > 1024) chunk = 1024;
        r = send(sock, request + pos, chunk);
        if (r <= 0) { failed = 1; break; }
        pos += (unsigned long)r;
    }
    while (!failed) {
        long r = recv(sock, buf, sizeof(buf));
        unsigned long i = 0;
        if (r < 0) { failed = 1; break; }
        if (r == 0) break;
        while (i < (unsigned long)r && !got_header) {
            if (hlen + 1 >= sizeof(header)) { failed = 1; break; }
            header[hlen++] = (char)buf[i++];
            if (hlen >= 4 && header[hlen-4] == '\r' && header[hlen-3] == '\n' && header[hlen-2] == '\r' && header[hlen-1] == '\n') {
                header[hlen] = '\0';
                if (pmp_http_headers(header, hlen, &expected, &has_len) < 0) { failed = 1; break; }
                if (has_len && expected > PMP_MAX_DOWNLOAD) { failed = 1; break; }
                if (dest) {
                    char parent[PMP_MAX_PATH];
                    if (parent_dir(dest, parent, sizeof(parent)) < 0 || mkdir_p(parent) < 0) { failed = 1; break; }
                    outfd = open(dest, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                    if (outfd < 0) { failed = 1; break; }
                }
                got_header = 1;
            }
        }
        if (failed) break;
        if (got_header && i < (unsigned long)r) {
            unsigned long chunk = (unsigned long)r - i;
            if (total + chunk > PMP_MAX_DOWNLOAD || (mem && total + chunk >= cap)) { failed = 1; break; }
            if (mem) { memcpy(mem + used, buf + i, chunk); used += chunk; }
            else if (pmp_write_body(outfd, buf + i, chunk) < 0) { failed = 1; break; }
            total += chunk;
        }
    }
    if (!got_header) failed = 1;
    if (has_len && total != expected) failed = 1;
    if (outfd >= 0) close(outfd);
    socket_close(sock);
    if (failed) {
        if (dest) unlink(dest);
        err("HTTP request failed, response invalid, or body too large");
        return -1;
    }
    if (mem) mem[used] = '\0';
    if (body_len) *body_len = total;
    return 0;
}

static int pmp_parse_repo_line(char *line, struct pmp_repo_record *r, int remote) {
    char *fields[6];
    unsigned long i, nf = 1;
    char *p;
    if (!line || !r) return -1;
    while (*line && pmp_is_space(*line)) line++;
    if (!*line || *line == '#') return 1;
    for (p = line; *p; p++) if (*p == '\r') *p = '\0';
    fields[0] = line;
    for (p = line; *p && nf < 6; p++) if (*p == '|') { *p = '\0'; fields[nf++] = p + 1; }
    if (nf < 4 || !fields[0][0] || !fields[1][0] || !fields[2][0] || !fields[3][0]) return -1;
    memset(r, 0, sizeof(*r));
    if (!pmp_name_ok(fields[0]) || strlen(fields[0]) >= sizeof(r->name) || strlen(fields[1]) >= sizeof(r->version) || strlen(fields[2]) >= sizeof(r->arch) || strlen(fields[3]) >= sizeof(r->location)) return -1;
    for (i = 0; fields[1][i]; i++) {
        char vc = fields[1][i];
        if (!((vc >= 'a' && vc <= 'z') || (vc >= 'A' && vc <= 'Z') || (vc >= '0' && vc <= '9') || vc == '.' || vc == '_' || vc == '-' || vc == '+')) return -1;
    }
    for (i = 0; fields[2][i]; i++) {
        char ac = fields[2][i];
        if (!((ac >= 'a' && ac <= 'z') || (ac >= 'A' && ac <= 'Z') || (ac >= '0' && ac <= '9') || ac == '.' || ac == '_' || ac == '-' || ac == '+')) return -1;
    }
    for (i = 0; fields[3][i]; i++) {
        char lc = fields[3][i];
        if (!((lc >= 'a' && lc <= 'z') || (lc >= 'A' && lc <= 'Z') ||
              (lc >= '0' && lc <= '9') || lc == '/' || lc == '.' || lc == '_' ||
              lc == '-' || lc == '+' || lc == '~' || lc == '%' || lc == ':' || lc == '?')) return -1;
    }
    strcpy(r->name, fields[0]); strcpy(r->version, fields[1]); strcpy(r->arch, fields[2]); strcpy(r->location, fields[3]);
    if (nf >= 5 && strcmp(fields[4], "-") != 0) {
        if (strlen(fields[4]) >= sizeof(r->depends)) return -1;
        strcpy(r->depends, fields[4]);
    }
    if (nf >= 6 && fields[5][0] && strcmp(fields[5], "-") != 0) {
        if (strlen(fields[5]) != 64) return -1;
        for (i = 0; i < 64; i++) if (pmp_hex_digit(fields[5][i]) < 0) return -1;
        strcpy(r->sha256, fields[5]);
    }
    r->remote = remote;
    return 0;
}

static int pmp_validate_index(const char *text, unsigned long len, int *count_out) {
    unsigned long pos = 0;
    int count = 0;
    char line[PMP_MAX_LINE];
    while (pos < len) {
        unsigned long n = 0;
        struct pmp_repo_record r;
        while (pos < len && text[pos] != '\n') {
            if (n >= sizeof(line)-1) return -1;
            line[n++] = text[pos++];
        }
        if (pos < len && text[pos] == '\n') pos++;
        line[n] = '\0';
        if (n && line[n-1] == '\r') line[n-1] = '\0';
        if (!line[0] || line[0] == '#') continue;
        { int pr = pmp_parse_repo_line(line, &r, 1); if (pr == 1) continue; if (pr < 0) return -1; }
        if (strcmp(r.arch, "x86_64") == 0) count++;
        if (count > PMP_MAX_REPO_RECORDS) return -1;
    }
    if (count_out) *count_out = count;
    return count > 0 ? 0 : -1;
}

static int pmp_repo_find_file(const char *index_path, int remote, const char *name,
                              const char *op, const char *required,
                              struct pmp_repo_record *best, int *have_best) {
    int fd = open(index_path, O_RDONLY);
    char line[PMP_MAX_LINE];
    unsigned long pos = 0;
    if (fd < 0) return 0;
    for (;;) {
        char ch;
        long r = read(fd, &ch, 1);
        if (r <= 0 || ch == '\n') {
            if (pos) {
                struct pmp_repo_record rec;
                line[pos] = '\0'; pos = 0;
                if (pmp_parse_repo_line(line, &rec, remote) == 0 && strcmp(rec.name, name) == 0 &&
                    strcmp(rec.arch, "x86_64") == 0 && pmp_version_satisfies(rec.version, op, required)) {
                    if (!*have_best || pmp_version_compare(rec.version, best->version) > 0) {
                        *best = rec; *have_best = 1;
                    }
                }
            }
            if (r <= 0) break;
        } else {
            if (pos >= sizeof(line)-1) { close(fd); return -1; }
            line[pos++] = ch;
        }
    }
    close(fd);
    return 0;
}

static int pmp_copy_file(const char *src, const char *dst) {
    int in = open(src, O_RDONLY), out;
    unsigned char b[2048];
    if (in < 0) return -1;
    out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { close(in); return -1; }
    for (;;) {
        long n = read(in, b, sizeof(b));
        if (n < 0) { close(in); close(out); return -1; }
        if (n == 0) break;
        if (pmp_write_body(out, b, (unsigned long)n) < 0) { close(in); close(out); return -1; }
    }
    close(in); close(out); return 0;
}

static int pmp_materialize_record(const struct pmp_repo_record *rec, char *out, unsigned long outsz) {
    char base[PMP_MAX_URL], url[PMP_MAX_URL], final[PMP_MAX_PATH], part[PMP_MAX_PATH], digest[65];
    struct stat st;
    if (!rec || !out) return -1;
    if (!rec->remote) {
        int fd;
        if (strlen(rec->location) >= outsz) return -1;
        fd = open(rec->location, O_RDONLY);
        if (fd < 0) return -1;
        close(fd);
        strcpy(out, rec->location);
        return 0;
    }
    if (!pmp_name_ok(rec->name)) return -1;
    for (const char *v = rec->version; *v; v++) if (!((*v >= 'a' && *v <= 'z') || (*v >= 'A' && *v <= 'Z') || (*v >= '0' && *v <= '9') || *v == '.' || *v == '-' || *v == '_' || *v == '+')) return -1;
    if (snprintf(final, sizeof(final), "%s/%s-%s-x86_64.pmp", PMP_DOWNLOAD_DIR, rec->name, rec->version) < 0) return -1;
    if (snprintf(part, sizeof(part), "%s.part", final) < 0) return -1;
    if (strlen(final) >= sizeof(final) || strlen(final) >= outsz) return -1;
    if (rec->sha256[0] && stat(final, &st) == 0 && pmp_sha256_file(final, digest) == 0 && pmp_digest_equal(digest, rec->sha256)) {
        strcpy(out, final); return 0;
    }
    if (pmp_read_remote_base(base, sizeof(base)) < 0 || pmp_join_url(base, rec->location, url, sizeof(url)) < 0) { err("remote URL is not configured; use 'pmp remote set http://host:port/'"); return -1; }
    if (mkdir_p(PMP_DOWNLOAD_DIR) < 0) return -1;
    if (pmp_http_get(url, NULL, 0, part, NULL) < 0) { unlink(part); return -1; }
    if (rec->sha256[0]) {
        if (pmp_sha256_file(part, digest) < 0 || !pmp_digest_equal(digest, rec->sha256)) {
            unlink(part); err("package SHA-256 mismatch; download rejected"); return -1;
        }
    } else {
        err("warning: remote package has no SHA-256 in index; integrity check skipped");
    }
    if (pmp_copy_file(part, final) < 0) { unlink(part); err("could not cache downloaded package"); return -1; }
    unlink(part);
    if (strlen(final) >= outsz) return -1;
    strcpy(out, final);
    printf("pmp: downloaded %s %s\n", rec->name, rec->version);
    return 0;
}

static int resolve_repo(const char *name, const char *op, const char *required,
                        char *pkg_path, unsigned long pathsz,
                        char *version, unsigned long versz,
                        char *depends, unsigned long depsz) {
    struct pmp_repo_record best;
    int have = 0;
    char local_index[PMP_MAX_PATH];
    if (!name || !pkg_path || !pmp_name_ok(name)) return -1;
    (void)pmp_repo_find_file(PMP_REMOTE_INDEX, 1, name, op, required, &best, &have);
    (void)pmp_repo_find_file(PMP_REPO_INDEX, 0, name, op, required, &best, &have);
    if (!have) return -1;
    if (pmp_materialize_record(&best, pkg_path, pathsz) < 0) return -1;
    if (version && versz) { strncpy(version, best.version, versz-1); version[versz-1] = '\0'; }
    if (depends && depsz) { strncpy(depends, best.depends, depsz-1); depends[depsz-1] = '\0'; }
    (void)local_index;
    return 0;
}

static int package_path_from_arg(const char *arg, char *pkg, unsigned long pkgsz) {
    if (!arg || !pkg || !pkgsz) return -1;
    if (strchr(arg, '/')) {
        if (strlen(arg) >= pkgsz) return -1;
        strcpy(pkg, arg);
        return 0;
    }
    return resolve_repo(arg, NULL, NULL, pkg, pkgsz, NULL, 0, NULL, 0);
}

static int pmp_remote_set_command(const char *url) {
    if (!url || pmp_save_remote_base(url) < 0) { err("invalid remote URL; expected http://host[:port]/base/"); return 1; }
    printf("pmp: remote URL saved\n");
    return 0;
}

static int pmp_remote_show_command(void) {
    char base[PMP_MAX_URL];
    if (pmp_read_remote_base(base, sizeof(base)) < 0) { err("no remote URL configured; use 'pmp remote set http://host:8000/'"); return 1; }
    printf("%s\n", base); return 0;
}

static int pmp_update_command(const char *input_url) {
    char base[PMP_MAX_URL], url[PMP_MAX_URL];
    char temp_index[PMP_MAX_PATH];
    char *body = pmp_remote_index_buffer;
    unsigned long n = 0;
    int count = 0, fd;
    if (input_url) {
        if (pmp_save_remote_base(input_url) < 0) { err("invalid remote URL; only http:// is supported"); return 1; }
    }
    if (pmp_read_remote_base(base, sizeof(base)) < 0) { err("no remote URL configured; use 'pmp update http://host:8000/'"); return 1; }
    if (pmp_join_url(base, "index", url, sizeof(url)) < 0) { err("could not build repository index URL"); return 1; }
    if (pmp_http_get(url, body, sizeof(pmp_remote_index_buffer), NULL, &n) < 0) return 1;
    if (pmp_validate_index(body, n, &count) < 0) { err("repository index is invalid or empty"); return 1; }
    if (mkdir_p(PMP_REMOTE_DIR) < 0) { err("cannot create writable repository cache"); return 1; }
    snprintf(temp_index, sizeof(temp_index), "%s.new", PMP_REMOTE_INDEX);
    fd = open(temp_index, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || pmp_write_body(fd, body, n) < 0) { if (fd >= 0) close(fd); unlink(temp_index); err("cannot save repository index"); return 1; }
    close(fd);
    if (pmp_copy_file(temp_index, PMP_REMOTE_INDEX) < 0) { unlink(temp_index); err("cannot activate repository index"); return 1; }
    unlink(temp_index);
    printf("pmp: repository index updated (%d x86_64 packages)\n", count);
    return 0;
}

static int pmp_show_index(const char *path, const char *source, const char *query, int *printed) {
    int fd = open(path, O_RDONLY);
    char line[PMP_MAX_LINE]; unsigned long pos = 0;
    if (fd < 0) return 0;
    for (;;) {
        char ch; long rr = read(fd, &ch, 1);
        if (rr <= 0 || ch == '\n') {
            if (pos) {
                struct pmp_repo_record r;
                line[pos] = '\0'; pos = 0;
                if (pmp_parse_repo_line(line, &r, strcmp(source, "remote") == 0) == 0 && strcmp(r.arch, "x86_64") == 0) {
                    if (!query || strstr(r.name, query) || strstr(r.version, query)) {
                        printf("%s|%s|%s|%s\n", r.name, r.version, r.arch, source);
                        if (printed) (*printed)++;
                    }
                }
            }
            if (rr <= 0) break;
        } else {
            if (pos >= sizeof(line)-1) { pos = 0; continue; }
            line[pos++] = ch;
        }
    }
    close(fd); return 0;
}

static int pmp_search_command(const char *query) {
    int count = 0;
    if (!query || !*query) { err("usage: pmp search <name-fragment>"); return 1; }
    printf("NAME|VERSION|ARCH|SOURCE\n");
    (void)pmp_show_index(PMP_REMOTE_INDEX, "remote", query, &count);
    (void)pmp_show_index(PMP_REPO_INDEX, "local", query, &count);
    if (!count) printf("pmp: no matching packages\n");
    return 0;
}

static int pmp_repo_command(void) {
    int count = 0;
    printf("NAME|VERSION|ARCH|SOURCE\n");
    (void)pmp_show_index(PMP_REMOTE_INDEX, "remote", NULL, &count);
    (void)pmp_show_index(PMP_REPO_INDEX, "local", NULL, &count);
    if (!count) { err("repository indexes not available; run 'pmp update'"); return 1; }
    return 0;
}
