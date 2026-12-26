/* Preloaded into a dovecot that was unpacked, not installed: it looks for
 * its TLS module in the directory it was built for; this names the one in
 * DOVECOT_MODULES instead. */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *moved(const char *path, char *buf, size_t size) {
    static const char old[] = "/usr/lib/dovecot/modules";
    const char *dir = getenv("DOVECOT_MODULES");
    if (dir && path && strncmp(path, old, sizeof(old) - 1) == 0) {
        snprintf(buf, size, "%s%s", dir, path + sizeof(old) - 1);
        return buf;
    }
    return path;
}

DIR *opendir(const char *path) {
    char buf[4096];
    DIR *(*real)(const char *) = (DIR * (*)(const char *)) dlsym(RTLD_NEXT, "opendir");
    return real(moved(path, buf, sizeof buf));
}

void *dlopen(const char *path, int flags) {
    char buf[4096];
    void *(*real)(const char *, int) = (void *(*)(const char *, int)) dlsym(RTLD_NEXT, "dlopen");
    return real(moved(path, buf, sizeof buf), flags);
}
