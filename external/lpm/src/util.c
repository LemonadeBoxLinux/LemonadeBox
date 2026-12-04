#include "lpm.h"

#include <curl/curl.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

char *lpm_root = NULL;

void *xmalloc(size_t size)
{
    void *ptr = malloc(size ? size : 1);
    if (!ptr) {
        fprintf(stderr, "lpm: out of memory\n");
        exit(1);
    }
    return ptr;
}

void *xcalloc(size_t count, size_t size)
{
    void *ptr = calloc(count ? count : 1, size ? size : 1);
    if (!ptr) {
        fprintf(stderr, "lpm: out of memory\n");
        exit(1);
    }
    return ptr;
}

void *xrealloc(void *ptr, size_t size)
{
    void *out = realloc(ptr, size ? size : 1);
    if (!out) {
        fprintf(stderr, "lpm: out of memory\n");
        exit(1);
    }
    return out;
}

char *xstrdup(const char *s)
{
    if (!s)
        return NULL;
    size_t len = strlen(s);
    char *out = xmalloc(len + 1);
    memcpy(out, s, len + 1);
    return out;
}

char *xstrndup(const char *s, size_t n)
{
    size_t len = strnlen(s, n);
    char *out = xmalloc(len + 1);
    memcpy(out, s, len);
    out[len] = '\0';
    return out;
}

char *xasprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    va_list cp;
    va_copy(cp, ap);
    int len = vsnprintf(NULL, 0, fmt, cp);
    va_end(cp);
    if (len < 0) {
        va_end(ap);
        return xstrdup("");
    }
    char *out = xmalloc((size_t)len + 1);
    vsnprintf(out, (size_t)len + 1, fmt, ap);
    va_end(ap);
    return out;
}

char *trim(char *s)
{
    if (!s)
        return NULL;
    while (*s && isspace((unsigned char)*s))
        s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1]))
        end--;
    *end = '\0';
    return s;
}

int starts_with(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

int ends_with(const char *s, const char *suffix)
{
    size_t sl = strlen(s);
    size_t fl = strlen(suffix);
    return sl >= fl && strcmp(s + sl - fl, suffix) == 0;
}

int streq(const char *a, const char *b)
{
    return a && b && strcmp(a, b) == 0;
}

void strlist_init(StrList *list)
{
    list->items = NULL;
    list->len = 0;
    list->cap = 0;
}

void strlist_push(StrList *list, const char *s)
{
    if (list->len == list->cap) {
        list->cap = list->cap ? list->cap * 2 : 8;
        list->items = xrealloc(list->items, list->cap * sizeof(char *));
    }
    list->items[list->len++] = xstrdup(s);
}

int strlist_push_unique(StrList *list, const char *s)
{
    if (strlist_contains(list, s))
        return 0;
    strlist_push(list, s);
    return 1;
}

int strlist_contains(const StrList *list, const char *s)
{
    for (size_t i = 0; i < list->len; i++) {
        if (strcmp(list->items[i], s) == 0)
            return 1;
    }
    return 0;
}

int strlist_remove(StrList *list, const char *s)
{
    for (size_t i = 0; i < list->len; i++) {
        if (strcmp(list->items[i], s) == 0) {
            free(list->items[i]);
            memmove(&list->items[i], &list->items[i + 1],
                    (list->len - i - 1) * sizeof(char *));
            list->len--;
            return 1;
        }
    }
    return 0;
}

void strlist_free(StrList *list)
{
    for (size_t i = 0; i < list->len; i++)
        free(list->items[i]);
    free(list->items);
    strlist_init(list);
}

static int cmp_str(const void *a, const void *b)
{
    const char *const *sa = a;
    const char *const *sb = b;
    return strcmp(*sa, *sb);
}

void strlist_sort(StrList *list)
{
    if (list->len > 1)
        qsort(list->items, list->len, sizeof(char *), cmp_str);
}

void dirlist_init(DirList *list)
{
    list->items = NULL;
    list->len = 0;
    list->cap = 0;
}

void dirlist_push(DirList *list, DirEntry *entry)
{
    if (list->len == list->cap) {
        list->cap = list->cap ? list->cap * 2 : 8;
        list->items = xrealloc(list->items, list->cap * sizeof(DirEntry));
    }
    list->items[list->len++] = *entry;
}

void dirlist_free(DirList *list)
{
    for (size_t i = 0; i < list->len; i++) {
        free(list->items[i].name);
        free(list->items[i].href);
        free(list->items[i].path);
        free(list->items[i].download_url);
        free(list->items[i].target);
        free(list->items[i].type);
    }
    free(list->items);
    dirlist_init(list);
}

char *path_join(const char *a, const char *b)
{
    if (!a || !*a)
        return xstrdup(b ? b : "");
    if (!b || !*b)
        return xstrdup(a);
    size_t al = strlen(a);
    int a_slash = a[al - 1] == '/';
    int b_slash = b[0] == '/';
    if (a_slash && b_slash)
        return xasprintf("%s%s", a, b + 1);
    if (a_slash || b_slash)
        return xasprintf("%s%s", a, b);
    return xasprintf("%s/%s", a, b);
}

char *root_path(const char *rel)
{
    if (!lpm_root || !*lpm_root) {
        if (!rel || !*rel || strcmp(rel, ".") == 0)
            return xstrdup("/");
        if (rel[0] == '/')
            return xstrdup(rel);
        return xasprintf("/%s", rel);
    }
    if (!rel || !*rel || strcmp(rel, ".") == 0)
        return xstrdup(lpm_root);
    return path_join(lpm_root, rel);
}

char *url_join(const char *base, const char *rel)
{
    if (!base || !*base)
        return xstrdup(rel ? rel : "");
    if (!rel || !*rel)
        return xstrdup(base);
    size_t bl = strlen(base);
    int b_slash = base[bl - 1] == '/';
    int r_slash = rel[0] == '/';
    if (b_slash && r_slash)
        return xasprintf("%s%s", base, rel + 1);
    if (b_slash || r_slash)
        return xasprintf("%s%s", base, rel);
    return xasprintf("%s/%s", base, rel);
}

char *url_encode(const char *s)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t len = strlen(s);
    char *out = xmalloc(len * 3 + 1);
    char *p = out;
    for (const unsigned char *c = (const unsigned char *)s; *c; c++) {
        if (isalnum(*c) || *c == '-' || *c == '_' || *c == '.' || *c == '~' || *c == '/') {
            *p++ = (char)*c;
        } else {
            *p++ = '%';
            *p++ = hex[*c >> 4];
            *p++ = hex[*c & 15];
        }
    }
    *p = '\0';
    return out;
}

static int hex_value(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

char *url_decode(const char *s)
{
    size_t len = strlen(s);
    char *out = xmalloc(len + 1);
    char *p = out;
    for (size_t i = 0; i < len; i++) {
        if (s[i] == '%' && i + 2 < len) {
            int hi = hex_value((unsigned char)s[i + 1]);
            int lo = hex_value((unsigned char)s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                *p++ = (char)((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        *p++ = s[i];
    }
    *p = '\0';
    return out;
}

int url_is_http(const char *url)
{
    return starts_with(url, "http://") || starts_with(url, "https://");
}

char *url_to_local(const char *url)
{
    if (!url)
        return NULL;
    if (starts_with(url, "file://")) {
        const char *p = url + 7;
        if (starts_with(p, "localhost/"))
            p += strlen("localhost");
        return url_decode(p);
    }
    if (strstr(url, "://"))
        return NULL;
    return xstrdup(url);
}

int url_is_local(const char *url)
{
    if (!url)
        return 0;
    if (url_is_http(url))
        return 0;
    if (starts_with(url, "file://"))
        return 1;
    return strstr(url, "://") == NULL;
}

int safe_relpath(const char *rel)
{
    if (!rel || !*rel || rel[0] == '/')
        return 0;
    if (strchr(rel, '\\'))
        return 0;
    char *copy = xstrdup(rel);
    char *save = NULL;
    char *part = strtok_r(copy, "/", &save);
    int ok = 1;
    while (part) {
        if (!*part || strcmp(part, ".") == 0 || strcmp(part, "..") == 0) {
            ok = 0;
            break;
        }
        part = strtok_r(NULL, "/", &save);
    }
    free(copy);
    return ok;
}

int reserved_relpath(const char *rel)
{
    return strcmp(rel, "etc/lpm") == 0 || starts_with(rel, "etc/lpm/");
}

int symlink_target_safe(const char *rel, const char *target)
{
    if (!target || !*target || target[0] == '/')
        return 0;
    if (strchr(target, '\\'))
        return 0;
    StrList parts;
    strlist_init(&parts);
    char *base = xstrdup(rel);
    char *slash = strrchr(base, '/');
    if (slash)
        *slash = '\0';
    else
        base[0] = '\0';
    char *save = NULL;
    char *part = strtok_r(base, "/", &save);
    while (part) {
        if (*part && strcmp(part, ".") != 0)
            strlist_push(&parts, part);
        part = strtok_r(NULL, "/", &save);
    }
    free(base);
    char *tcopy = xstrdup(target);
    part = strtok_r(tcopy, "/", &save);
    int ok = 1;
    while (part) {
        if (strcmp(part, "..") == 0) {
            if (parts.len == 0) {
                ok = 0;
                break;
            }
            free(parts.items[--parts.len]);
        } else if (*part && strcmp(part, ".") != 0) {
            strlist_push(&parts, part);
        }
        part = strtok_r(NULL, "/", &save);
    }
    free(tcopy);
    strlist_free(&parts);
    return ok;
}

int path_exists(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

int is_dir(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int is_regular(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int mkdir_one(const char *path)
{
    struct stat st;
    if (lstat(path, &st) == 0) {
        if (S_ISDIR(st.st_mode))
            return 0;
        return -1;
    }
    if (mkdir(path, 0755) == 0)
        return 0;
    if (errno == EEXIST)
        return is_dir(path) ? 0 : -1;
    return -1;
}

int mkdir_p(const char *path)
{
    if (!path || !*path)
        return 0;
    char *copy = xstrdup(path);
    size_t len = strlen(copy);
    while (len > 1 && copy[len - 1] == '/')
        copy[--len] = '\0';
    for (char *p = copy + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir_one(copy) != 0) {
                free(copy);
                return -1;
            }
            *p = '/';
        }
    }
    int rc = mkdir_one(copy);
    free(copy);
    return rc;
}

int remove_tree(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(st.st_mode))
        return unlink(path) == 0 ? 0 : -1;
    DIR *dir = opendir(path);
    if (!dir)
        return -1;
    int rc = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char *child = path_join(path, ent->d_name);
        if (remove_tree(child) != 0)
            rc = -1;
        free(child);
    }
    closedir(dir);
    if (rmdir(path) != 0)
        rc = -1;
    return rc;
}

int clear_dir(const char *path)
{
    if (remove_tree(path) != 0)
        return -1;
    return mkdir_p(path);
}

char *read_file(const char *path, size_t *len_out)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return NULL;
    struct stat st;
    size_t cap = 4096;
    size_t len = 0;
    char *buf = xmalloc(cap + 1);
    if (fstat(fd, &st) == 0 && st.st_size > 0)
        cap = (size_t)st.st_size + 1;
    buf = xrealloc(buf, cap + 1);
    for (;;) {
        if (len == cap) {
            cap *= 2;
            buf = xrealloc(buf, cap + 1);
        }
        ssize_t n = read(fd, buf + len, cap - len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            return NULL;
        }
        if (n == 0)
            break;
        len += (size_t)n;
    }
    close(fd);
    buf[len] = '\0';
    if (len_out)
        *len_out = len;
    return buf;
}

static char *dir_name_dup(const char *path)
{
    char *copy = xstrdup(path);
    char *slash = strrchr(copy, '/');
    if (!slash) {
        free(copy);
        return xstrdup(".");
    }
    if (slash == copy) {
        slash[1] = '\0';
        return copy;
    }
    *slash = '\0';
    return copy;
}

int write_file_atomic(const char *path, const char *data, size_t len, mode_t mode)
{
    char *dir = dir_name_dup(path);
    if (mkdir_p(dir) != 0) {
        free(dir);
        return -1;
    }
    free(dir);
    char *tmpl = xasprintf("%s.tmp.XXXXXX", path);
    int fd = mkstemp(tmpl);
    if (fd < 0) {
        free(tmpl);
        return -1;
    }
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, data + off, len - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            unlink(tmpl);
            free(tmpl);
            return -1;
        }
        off += (size_t)n;
    }
    if (fchmod(fd, mode) != 0) {
        close(fd);
        unlink(tmpl);
        free(tmpl);
        return -1;
    }
    if (close(fd) != 0) {
        unlink(tmpl);
        free(tmpl);
        return -1;
    }
    if (rename(tmpl, path) != 0) {
        unlink(tmpl);
        free(tmpl);
        return -1;
    }
    free(tmpl);
    return 0;
}

int write_lines_atomic(const char *path, const StrList *lines)
{
    size_t total = 0;
    for (size_t i = 0; i < lines->len; i++)
        total += strlen(lines->items[i]) + 1;
    char *buf = xmalloc(total + 1);
    char *p = buf;
    for (size_t i = 0; i < lines->len; i++) {
        size_t len = strlen(lines->items[i]);
        memcpy(p, lines->items[i], len);
        p += len;
        *p++ = '\n';
    }
    *p = '\0';
    int rc = write_file_atomic(path, buf, (size_t)(p - buf), 0644);
    free(buf);
    return rc;
}

int copy_file_atomic(const char *src, const char *dst, mode_t mode)
{
    int in = open(src, O_RDONLY);
    if (in < 0)
        return -1;
    char *dir = dir_name_dup(dst);
    if (mkdir_p(dir) != 0) {
        free(dir);
        close(in);
        return -1;
    }
    free(dir);
    char *tmpl = xasprintf("%s.tmp.XXXXXX", dst);
    int out = mkstemp(tmpl);
    if (out < 0) {
        free(tmpl);
        close(in);
        return -1;
    }
    char buf[65536];
    int rc = 0;
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            rc = -1;
            break;
        }
        if (n == 0)
            break;
        size_t off = 0;
        while (off < (size_t)n) {
            ssize_t w = write(out, buf + off, (size_t)n - off);
            if (w < 0) {
                if (errno == EINTR)
                    continue;
                rc = -1;
                break;
            }
            off += (size_t)w;
        }
        if (rc != 0)
            break;
    }
    close(in);
    if (rc == 0 && fchmod(out, mode) != 0)
        rc = -1;
    if (close(out) != 0)
        rc = -1;
    if (rc == 0 && rename(tmpl, dst) != 0)
        rc = -1;
    if (rc != 0)
        unlink(tmpl);
    free(tmpl);
    return rc;
}

static int copy_tree_inner(const char *src, const char *dst, const char *rel)
{
    DIR *dir = opendir(src);
    if (!dir)
        return -1;
    int rc = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char *ss = path_join(src, ent->d_name);
        char *dd = path_join(dst, ent->d_name);
        char *rr = *rel ? path_join(rel, ent->d_name) : xstrdup(ent->d_name);
        struct stat st;
        if (lstat(ss, &st) != 0) {
            rc = -1;
        } else if (S_ISDIR(st.st_mode)) {
            if (mkdir_p(dd) != 0 || copy_tree_inner(ss, dd, rr) != 0)
                rc = -1;
        } else if (S_ISREG(st.st_mode)) {
            mode_t mode = st.st_mode & 0777;
            if (mode == 0)
                mode = 0644;
            if (copy_file_atomic(ss, dd, mode) != 0)
                rc = -1;
        } else if (S_ISLNK(st.st_mode)) {
            size_t cap = st.st_size > 0 ? (size_t)st.st_size + 1 : PATH_MAX;
            char *target = xmalloc(cap + 1);
            ssize_t n = readlink(ss, target, cap);
            if (n < 0 || (size_t)n >= cap) {
                free(target);
                rc = -1;
            } else {
                target[n] = '\0';
                if (!symlink_target_safe(rr, target)) {
                    free(target);
                    rc = -1;
                } else {
                    unlink(dd);
                    if (symlink(target, dd) != 0)
                        rc = -1;
                    free(target);
                }
            }
        }
        free(ss);
        free(dd);
        free(rr);
    }
    closedir(dir);
    return rc;
}

int copy_tree(const char *src, const char *dst)
{
    if (!is_dir(src))
        return -1;
    if (mkdir_p(dst) != 0)
        return -1;
    return copy_tree_inner(src, dst, "");
}

int run_program(char *const argv[])
{
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return -1;
    }
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return -1;
}

int run_script(const char *path)
{
    if (!path_exists(path))
        return 0;
    const char *root = (lpm_root && *lpm_root) ? lpm_root : "/";
    char cwd[PATH_MAX];
    char *saved = getcwd(cwd, sizeof(cwd));
    if (chdir(root) != 0)
        return -1;
    char *argv[] = { (char *)"sh", (char *)path, NULL };
    int rc = run_program(argv);
    if (rc == 127) {
        char *argv2[] = { (char *)"/bin/sh", (char *)path, NULL };
        rc = run_program(argv2);
    }
    if (saved)
        chdir(cwd);
    return rc;
}

static size_t curl_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    FILE *fp = userdata;
    return fwrite(ptr, 1, size * nmemb, fp);
}

static int curl_ready = 0;

static int curl_init(void)
{
    if (!curl_ready) {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != 0)
            return -1;
        curl_ready = 1;
    }
    return 0;
}

static int curl_download(const char *url, const char *dest)
{
    CURL *curl = curl_easy_init();
    if (!curl)
        return -1;
    FILE *fp = fopen(dest, "wb");
    if (!fp) {
        curl_easy_cleanup(curl);
        return -1;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "lpm/" LPM_VERSION);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    CURLcode rc = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    int ok = (rc == CURLE_OK) && !ferror(fp);
    if (fclose(fp) != 0)
        ok = 0;
    if (!ok) {
        unlink(dest);
        return -1;
    }
    return 0;
}

int fetch_url_to_file(const char *url, const char *dest)
{
    if (url_is_local(url)) {
        char *local = url_to_local(url);
        if (!local)
            return -1;
        int rc = copy_file_atomic(local, dest, 0644);
        free(local);
        return rc;
    }
    if (!url_is_http(url))
        return -1;
    char *dir = dir_name_dup(dest);
    if (mkdir_p(dir) != 0) {
        free(dir);
        return -1;
    }
    free(dir);
    unlink(dest);
    if (curl_init() != 0)
        return -1;
    return curl_download(url, dest);
}

static char *temp_base(void)
{
    if (lpm_root && *lpm_root) {
        char *base = root_path("tmp");
        mkdir_p(base);
        return base;
    }
    const char *env = getenv("TMPDIR");
    if (env && *env) {
        mkdir_p(env);
        return xstrdup(env);
    }
    mkdir_p("/tmp");
    return xstrdup("/tmp");
}

char *make_temp_dir(void)
{
    char *base = temp_base();
    char *tmpl = xasprintf("%s/lpm-XXXXXX", base);
    free(base);
    char *out = mkdtemp(tmpl);
    if (!out) {
        free(tmpl);
        return NULL;
    }
    return xstrdup(out);
}

char *make_temp_file(void)
{
    char *base = temp_base();
    char *tmpl = xasprintf("%s/lpm-file-XXXXXX", base);
    free(base);
    int fd = mkstemp(tmpl);
    if (fd < 0) {
        free(tmpl);
        return NULL;
    }
    close(fd);
    return tmpl;
}

static int digit_value(int c)
{
    return c >= '0' && c <= '9';
}

int version_compare(const char *a, const char *b)
{
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    while (*pa || *pb) {
        if (!*pa)
            return -1;
        if (!*pb)
            return 1;
        if (*pa == '~' || *pb == '~') {
            if (*pa == *pb)
                return 0;
            return *pa == '~' ? -1 : 1;
        }
        if (digit_value(*pa) && digit_value(*pb)) {
            const unsigned char *sa = pa;
            const unsigned char *sb = pb;
            while (*sa == '0')
                sa++;
            while (*sb == '0')
                sb++;
            const unsigned char *ea = sa;
            const unsigned char *eb = sb;
            while (digit_value(*ea))
                ea++;
            while (digit_value(*eb))
                eb++;
            size_t la = (size_t)(ea - sa);
            size_t lb = (size_t)(eb - sb);
            if (la != lb)
                return la < lb ? -1 : 1;
            int cmp = memcmp(sa, sb, la);
            if (cmp != 0)
                return cmp < 0 ? -1 : 1;
            pa = ea;
            pb = eb;
        } else if (!digit_value(*pa) && !digit_value(*pb)) {
            const unsigned char *sa = pa;
            const unsigned char *sb = pb;
            while (*sa && !digit_value(*sa))
                sa++;
            while (*sb && !digit_value(*sb))
                sb++;
            size_t la = (size_t)(sa - pa);
            size_t lb = (size_t)(sb - pb);
            size_t ml = la < lb ? la : lb;
            int cmp = memcmp(pa, pb, ml);
            if (cmp != 0)
                return cmp < 0 ? -1 : 1;
            if (la != lb)
                return la < lb ? -1 : 1;
            pa = sa;
            pb = sb;
        } else if (digit_value(*pa)) {
            return 1;
        } else {
            return -1;
        }
    }
    return 0;
}

int package_name_valid(const char *name)
{
    if (!name || !*name)
        return 0;
    size_t len = strlen(name);
    if (len > 128)
        return 0;
    if (!isalnum((unsigned char)name[0]))
        return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (!isalnum(c) && c != '.' && c != '_' && c != '+' && c != '-')
            return 0;
    }
    return 1;
}

char *get_arch(void)
{
    const char *override = getenv("LPM_ARCH");
    if (override && *override)
        return xstrdup(override);
    struct utsname u;
    if (uname(&u) != 0)
        return xstrdup("unknown");
    if (strcmp(u.machine, "aarch64") == 0 || strcmp(u.machine, "arm64") == 0)
        return xstrdup("arm64");
    if (strcmp(u.machine, "x86_64") == 0 || strcmp(u.machine, "amd64") == 0)
        return xstrdup("x86_64");
    if (strcmp(u.machine, "i386") == 0 || strcmp(u.machine, "i686") == 0)
        return xstrdup("x86");
    if (strcmp(u.machine, "armv7l") == 0 || strcmp(u.machine, "armv7") == 0)
        return xstrdup("armv7");
    if (strcmp(u.machine, "riscv64") == 0)
        return xstrdup("riscv64");
    return xstrdup(u.machine);
}

int prompt_confirm(const char *question, int assume_yes)
{
    if (assume_yes)
        return 1;
    printf("%s [Y/n] ", question);
    fflush(stdout);
    char buf[64];
    if (!fgets(buf, sizeof(buf), stdin))
        return 0;
    char *s = trim(buf);
    if (!*s)
        return 1;
    return s[0] == 'y' || s[0] == 'Y';
}

char *read_first_line(const char *path)
{
    char *data = read_file(path, NULL);
    if (!data)
        return NULL;
    char *nl = strchr(data, '\n');
    if (nl)
        *nl = '\0';
    char *out = xstrdup(trim(data));
    free(data);
    return out;
}

int read_lines(const char *path, StrList *out)
{
    char *data = read_file(path, NULL);
    if (!data)
        return -1;
    char *save = NULL;
    char *line = strtok_r(data, "\n", &save);
    while (line) {
        char *s = trim(line);
        if (*s)
            strlist_push(out, s);
        line = strtok_r(NULL, "\n", &save);
    }
    free(data);
    return 0;
}
