#include <stdio.h>
#include <string.h>
#include "../userspace/bin/pmp_core.h"

static int check(int ok, const char *what) {
    if (!ok) fprintf(stderr, "FAIL: %s\n", what);
    return ok ? 0 : 1;
}
int main(void) {
    char name[64], op[3], version[32];
    int failures = 0;
    failures += check(pmp_version_compare("1.10.0", "1.9.9") > 0, "numeric version components");
    failures += check(pmp_version_compare("1.0", "1.0.0") == 0, "missing trailing zero components");
    failures += check(pmp_version_satisfies("1.4.2", ">=", "1.2.0"), ">= constraint");
    failures += check(!pmp_version_satisfies("1.4.2", ">", "1.4.2"), "> constraint equality");
    failures += check(pmp_version_satisfies("2.0", "=", "2.0.0"), "equal versions");
    failures += check(pmp_parse_dependency(" libfoo >= 1.2.0 ", name, sizeof(name), op, sizeof(op), version, sizeof(version)) == 0, "parse spaced dependency");
    failures += check(strcmp(name, "libfoo") == 0 && strcmp(op, ">=") == 0 && strcmp(version, "1.2.0") == 0, "dependency fields");
    failures += check(pmp_parse_dependency("pmp-libdemo>=1.0.0", name, sizeof(name), op, sizeof(op), version, sizeof(version)) == 0 && strcmp(name, "pmp-libdemo") == 0 && strcmp(op, ">=") == 0 && strcmp(version, "1.0.0") == 0, "compact dependency syntax");
    failures += check(pmp_parse_dependency("libbar", name, sizeof(name), op, sizeof(op), version, sizeof(version)) == 0 && !op[0] && !version[0], "bare dependency");
    failures += check(pmp_parse_dependency("../evil>=1", name, sizeof(name), op, sizeof(op), version, sizeof(version)) < 0, "reject unsafe dependency name");
    if (failures) return 1;
    puts("pmp resolver core regression: PASS");
    return 0;
}
