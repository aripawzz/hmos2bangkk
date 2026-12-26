#include <stdarg.h>

extern void *stderr;
extern int fprintf(void *stream, const char *fmt, ...);
extern int vfprintf(void *stream, const char *fmt, va_list ap);
extern int fflush(void *stream);
extern int strcmp(const char *a, const char *b);
extern char *strcpy(char *dst, const char *src);
extern unsigned long strlen(const char *s);

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "[%d/%s] ", prio, tag ? tag : "");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    fflush(stderr);
    return 0;
}

int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap) {
    fprintf(stderr, "[%d/%s] ", prio, tag ? tag : "");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    fflush(stderr);
    return 0;
}

int __android_log_write(int prio, const char *tag, const char *text) {
    fprintf(stderr, "[%d/%s] %s\n", prio, tag ? tag : "", text ? text : "");
    fflush(stderr);
    return 0;
}

void __android_log_assert(const char *cond, const char *tag, const char *fmt, ...) {
    fprintf(stderr, "[ASSERT/%s] %s: ", tag ? tag : "", cond ? cond : "");
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vfprintf(stderr, fmt, ap);
        va_end(ap);
    }
    fprintf(stderr, "\n");
    fflush(stderr);
}

int property_get(const char *key, char *value, const char *default_value) {
    const char *v = default_value ? default_value : "";
    if (key) {
        if (strcmp(key, "vendor.sys.listeners.registered") == 0) v = "true";
        else if (strcmp(key, "ro.build.version.release") == 0) v = "15";
        else if (strcmp(key, "ro.build.version.security_patch") == 0) v = "2025-01-05";
        else if (strcmp(key, "ro.vendor.build.security_patch") == 0) v = "2025-01-05";
    }
    if (value) strcpy(value, v);
    return (int)strlen(v);
}

int property_set(const char *key, const char *value) {
    (void)key; (void)value;
    return 0;
}

/* Keep qseecomd running as root without failing drop-privileges under OHOS init */
int setgid(unsigned int g) { (void)g; return 0; }
int setuid(unsigned int u) { (void)u; return 0; }
int setegid(unsigned int g) { (void)g; return 0; }
int seteuid(unsigned int u) { (void)u; return 0; }
int setregid(unsigned int rg, unsigned int eg) { (void)rg; (void)eg; return 0; }
int setreuid(unsigned int ru, unsigned int eu) { (void)ru; (void)eu; return 0; }
int setresgid(unsigned int rg, unsigned int eg, unsigned int sg) { (void)rg; (void)eg; (void)sg; return 0; }
int setresuid(unsigned int ru, unsigned int eu, unsigned int su) { (void)ru; (void)eu; (void)su; return 0; }
int setgroups(unsigned long n, const unsigned int *list) { (void)n; (void)list; return 0; }
