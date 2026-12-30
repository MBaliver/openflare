#include "fs.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef __3DS__
/* Opening a file takes the 3DS's card some 30 ms, and most are looked for right before they are read: the last one found waits
 * open for its reader. Only pictures and animations, which nothing ever writes or removes (a save is). */
static FILE *g_found;
static char g_found_path[256];

static void found(FILE *f, const char *path) {
    const char *dot = strrchr(path, '.');
    if (g_found) fclose(g_found);
    g_found = NULL;
    if (dot && (!strcasecmp(dot, ".njp") || !strcasecmp(dot, ".sdw") || !strcasecmp(dot, ".caf")) && strlen(path) < sizeof g_found_path) {
        strcpy(g_found_path, path);
        g_found = f;
    } else {
        fclose(f);
    }
}

FILE *sf_open_read(const char *path) {
    FILE *f = g_found;
    if (!f || strcmp(path, g_found_path)) return fopen(path, "rb");
    g_found = NULL;
    return f;
}
#else
static void found(FILE *f, const char *path) { (void)path; fclose(f); }
FILE *sf_open_read(const char *path) { return fopen(path, "rb"); }
#endif

uint8_t *sf_read_file(const char *path, long *len) {
    FILE *f = sf_open_read(path);
    if (!f) return NULL;
    uint8_t *buf = NULL;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (n >= 0 && fseek(f, 0, SEEK_SET) == 0) {
            buf = malloc((size_t)n + 1);
            if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) {
                free(buf);
                buf = NULL;
            } else if (buf) {
                *len = n;
            }
        }
    }
    fclose(f);
    return buf;
}

int sf_path_ci(char *out, size_t outsz, const char *dir, const char *name) {
    snprintf(out, outsz, "%s/%s", dir, name);
    FILE *f = fopen(out, "rb");
    if (f) { found(f, out); return 1; }
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while ((e = readdir(d))) {
        if (!strcasecmp(e->d_name, name)) {
            snprintf(out, outsz, "%s/%s", dir, e->d_name);
            found = 1;
            break;
        }
    }
    closedir(d);
    return found;
}
