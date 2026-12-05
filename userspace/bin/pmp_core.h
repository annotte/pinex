#ifndef PINEX_PMP_CORE_H
#define PINEX_PMP_CORE_H

/* Pure helpers shared by the userspace PMP implementation and host tests. */
static int pmp_is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static unsigned long pmp_version_number(const char **p, int *valid) {
    unsigned long v = 0;
    const char *s = *p;
    if (*s < '0' || *s > '9') { *valid = 0; return 0; }
    while (*s >= '0' && *s <= '9') {
        unsigned d = (unsigned)(*s - '0');
        if (v > (0xFFFFFFFFUL - d) / 10UL) v = 0xFFFFFFFFUL;
        else v = v * 10UL + d;
        s++;
    }
    *p = s;
    *valid = 1;
    return v;
}

/* Numeric dotted versions are compared component-wise; missing components are zero.
   Non-numeric suffixes are compared lexically after the numeric prefix. */
static int pmp_version_compare(const char *a, const char *b) {
    const char *pa = a ? a : "", *pb = b ? b : "";
    for (;;) {
        unsigned long na = 0, nb = 0;
        int va = 0, vb = 0;
        while (*pa == '.') pa++;
        while (*pb == '.') pb++;
        if (!*pa && !*pb) return 0;
        if ((!*pa && *pb == '-') || (!*pb && *pa == '-')) return !*pa ? 1 : -1;
        if ((*pa >= '0' && *pa <= '9') || !*pa) {
            if (*pa) na = pmp_version_number(&pa, &va); else va = 1;
        }
        if ((*pb >= '0' && *pb <= '9') || !*pb) {
            if (*pb) nb = pmp_version_number(&pb, &vb); else vb = 1;
        }
        if (va && vb) {
            if (na < nb) return -1;
            if (na > nb) return 1;
            continue; /* Missing components are treated as zero. */
        }
        if (va && !vb) return 1;  /* A numeric component sorts after a suffix. */
        if (!va && vb) return -1;
        if (!*pa || !*pb) {
            if (!*pa && !*pb) return 0;
            return !*pa ? -1 : 1;
        }
        if (*pa < *pb) return -1;
        if (*pa > *pb) return 1;
        pa++; pb++;
    }
}

static int pmp_version_satisfies(const char *version, const char *op, const char *required) {
    int c;
    if (!op || !op[0]) return 1;
    c = pmp_version_compare(version, required);
    if (op[0] == '=' && op[1] == '=') return c == 0;
    if (op[0] == '=' ) return c == 0;
    if (op[0] == '>' && op[1] == '=') return c >= 0;
    if (op[0] == '<' && op[1] == '=') return c <= 0;
    if (op[0] == '>') return c > 0;
    if (op[0] == '<') return c < 0;
    return 0;
}

/* Parse "libfoo>=1.2" into name/op/version. A bare name accepts any version. */
static int pmp_parse_dependency(const char *input,
                                char *name, unsigned long namesz,
                                char *op, unsigned long opsz,
                                char *version, unsigned long versz) {
    const char *p, *q;
    unsigned long n = 0, o = 0, v = 0;
    if (!input || !name || !op || !version || namesz < 2 || opsz < 3 || versz < 2) return -1;
    while (*input && pmp_is_space(*input)) input++;
    p = input;
    while (*p && !pmp_is_space(*p) && *p != '>' && *p != '<' && *p != '=') p++;
    q = p;
    while (q > input && pmp_is_space(q[-1])) q--;
    n = (unsigned long)(q - input);
    if (n == 0 || n >= namesz) return -1;
    for (unsigned long i = 0; i < n; i++) {
        char c = input[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '+')) return -1;
        name[i] = c;
    }
    name[n] = '\0';
    while (*p && pmp_is_space(*p)) p++;
    if (!*p) { op[0] = '\0'; version[0] = '\0'; return 0; }
    if ((*p == '>' || *p == '<' || *p == '=') && p[1] == '=') { op[o++] = *p++; op[o++] = *p++; }
    else if (*p == '>' || *p == '<' || *p == '=') { op[o++] = *p++; }
    else return -1;
    op[o] = '\0';
    while (*p && pmp_is_space(*p)) p++;
    while (*p && !pmp_is_space(*p)) {
        if (v + 1 >= versz) return -1;
        version[v++] = *p++;
    }
    version[v] = '\0';
    while (*p && pmp_is_space(*p)) p++;
    return (v && !*p) ? 0 : -1;
}

#endif
