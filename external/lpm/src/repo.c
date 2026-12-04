#include "lpm.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static int github_parse_url(const char *url, char **owner_out, char **repo_out, char **prefix_out);
static int fetch_with_github(const char *url, const char *dest);

int repo_index_exists(void)
{
    char *path = root_path(LPM_INDEX);
    int ok = is_regular(path);
    free(path);
    return ok;
}

static int index_contains(const char *name)
{
    char *path = root_path(LPM_INDEX);
    StrList lines;
    strlist_init(&lines);
    int ok = 0;
    if (read_lines(path, &lines) == 0)
        ok = strlist_contains(&lines, name);
    strlist_free(&lines);
    free(path);
    return ok;
}

static int load_mirrors(StrList *mirrors)
{
    char *dirpath = root_path(LPM_MIRRORS);
    DIR *dir = opendir(dirpath);
    if (!dir) {
        free(dirpath);
        return -1;
    }
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        if (!ends_with(ent->d_name, ".l"))
            continue;
        char *path = path_join(dirpath, ent->d_name);
        char *line = read_first_line(path);
        free(path);
        if (!line)
            continue;
        char *s = trim(line);
        if (*s && *s != '#')
            strlist_push_unique(mirrors, s);
        free(line);
    }
    closedir(dir);
    free(dirpath);
    strlist_sort(mirrors);
    return 0;
}

int repo_update(void)
{
    StrList mirrors;
    StrList merged;
    strlist_init(&mirrors);
    strlist_init(&merged);
    if (load_mirrors(&mirrors) != 0) {
        fprintf(stderr, "lpm: cannot read %s\n", LPM_MIRRORS);
        strlist_free(&mirrors);
        return 1;
    }
    if (mirrors.len == 0) {
        fprintf(stderr, "lpm: no repositories configured in %s\n", LPM_MIRRORS);
        strlist_free(&mirrors);
        return 1;
    }
    int ok = 0;
    for (size_t i = 0; i < mirrors.len; i++) {
        char *index_url = url_join(mirrors.items[i], "index");
        char *tmp = make_temp_file();
        if (!tmp || fetch_with_github(index_url, tmp) != 0) {
            fprintf(stderr, "lpm: warning: cannot fetch %s\n", index_url);
            if (tmp)
                unlink(tmp);
            free(tmp);
            free(index_url);
            continue;
        }
        StrList lines;
        strlist_init(&lines);
        if (read_lines(tmp, &lines) == 0) {
            for (size_t j = 0; j < lines.len; j++) {
                char *line = trim(lines.items[j]);
                if (!*line || *line == '#')
                    continue;
                if (!package_name_valid(line)) {
                    fprintf(stderr, "lpm: warning: invalid package name '%s' in %s\n", line, index_url);
                    continue;
                }
                strlist_push_unique(&merged, line);
            }
            ok++;
        } else {
            fprintf(stderr, "lpm: warning: cannot read index from %s\n", index_url);
        }
        strlist_free(&lines);
        unlink(tmp);
        free(tmp);
        free(index_url);
    }
    strlist_free(&mirrors);
    if (ok == 0) {
        fprintf(stderr, "lpm: no repository index could be fetched\n");
        strlist_free(&merged);
        return 1;
    }
    strlist_sort(&merged);
    char *path = root_path(LPM_INDEX);
    int rc = write_lines_atomic(path, &merged);
    free(path);
    if (rc != 0) {
        fprintf(stderr, "lpm: cannot write %s\n", LPM_INDEX);
        strlist_free(&merged);
        return 1;
    }
    printf("Updated package index with %zu package(s) from %d repository(ies).\n", merged.len, ok);
    strlist_free(&merged);
    return 0;
}

static char *package_url(const char *repo, const char *name)
{
    char *arch = get_arch();
    char *packages = url_join(repo, "packages");
    char *arch_url = url_join(packages, arch);
    char *file = xasprintf("%s.lbp", name);
    char *url = url_join(arch_url, file);
    free(arch);
    free(packages);
    free(arch_url);
    free(file);
    return url;
}

static int fetch_pkginfo_url(const char *url, PkgInfo *info)
{
    if (url_is_local(url)) {
        char *path = url_to_local(url);
        if (!path)
            return -1;
        int rc = pkg_parse_pkginfo_file(path, info);
        free(path);
        return rc;
    }
    char *tmp = make_temp_file();
    if (!tmp)
        return -1;
    int rc = -1;
    if (fetch_with_github(url, tmp) == 0)
        rc = pkg_parse_pkginfo_file(tmp, info);
    unlink(tmp);
    free(tmp);
    return rc;
}

int repo_find(const char *name, PkgInfo *info, char **repo_out, char **pkgurl_out)
{
    if (repo_out)
        *repo_out = NULL;
    if (pkgurl_out)
        *pkgurl_out = NULL;
    if (!repo_index_exists()) {
        fprintf(stderr, "lpm: package index not found. Run 'lpm update' first.\n");
        return -1;
    }
    if (!index_contains(name)) {
        fprintf(stderr, "lpm: package '%s' not found in the index\n", name);
        return -1;
    }
    StrList mirrors;
    strlist_init(&mirrors);
    if (load_mirrors(&mirrors) != 0) {
        fprintf(stderr, "lpm: cannot read %s\n", LPM_MIRRORS);
        strlist_free(&mirrors);
        return -1;
    }
    for (size_t i = 0; i < mirrors.len; i++) {
        char *pkgurl = package_url(mirrors.items[i], name);
        char *pkginfo_url = url_join(pkgurl, "LEMONADE/pkginfo");
        pkg_info_init(info);
        if (fetch_pkginfo_url(pkginfo_url, info) == 0) {
            if (info->name && streq(info->name, name) && info->version && *info->version) {
                if (repo_out)
                    *repo_out = xstrdup(mirrors.items[i]);
                if (pkgurl_out)
                    *pkgurl_out = pkgurl;
                free(pkginfo_url);
                strlist_free(&mirrors);
                return 0;
            }
            pkg_info_free(info);
            pkg_info_init(info);
        }
        free(pkginfo_url);
        free(pkgurl);
    }
    strlist_free(&mirrors);
    fprintf(stderr, "lpm: package '%s' is not available from any repository\n", name);
    return -1;
}

int repo_fetch_package(const char *pkgurl, char **dir_out)
{
    if (dir_out)
        *dir_out = NULL;
    char *dir = make_temp_dir();
    if (!dir)
        return -1;
    if (download_package_tree(pkgurl, dir) != 0) {
        fprintf(stderr, "lpm: cannot download package from %s\n", pkgurl);
        remove_tree(dir);
        free(dir);
        return -1;
    }
    char *pkginfo = path_join(dir, "LEMONADE/pkginfo");
    if (!is_regular(pkginfo)) {
        fprintf(stderr, "lpm: package at %s has no LEMONADE/pkginfo\n", pkgurl);
        free(pkginfo);
        remove_tree(dir);
        free(dir);
        return -1;
    }
    free(pkginfo);
    if (dir_out)
        *dir_out = dir;
    else {
        remove_tree(dir);
        free(dir);
    }
    return 0;
}

static int safe_component(const char *name)
{
    if (!name || !*name)
        return 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return 0;
    if (strchr(name, '/') || strchr(name, '\\'))
        return 0;
    return 1;
}

static int github_parse_url(const char *url, char **owner_out, char **repo_out, char **prefix_out)
{
    *owner_out = NULL;
    *repo_out = NULL;
    *prefix_out = NULL;
    const char *p = strstr(url, "://");
    if (!p)
        return -1;
    p += 3;
    const char *slash = strchr(p, '/');
    if (!slash)
        return -1;
    char *host = xstrndup(p, (size_t)(slash - p));
    const char *path = slash + 1;
    char *owner = NULL;
    char *repo = NULL;
    char *prefix = NULL;
    if (strcasecmp(host, "github.com") == 0 || strcasecmp(host, "www.github.com") == 0) {
        const char *s1 = strchr(path, '/');
        if (!s1) {
            free(host);
            return -1;
        }
        owner = xstrndup(path, (size_t)(s1 - path));
        const char *s2 = strchr(s1 + 1, '/');
        if (s2) {
            repo = xstrndup(s1 + 1, (size_t)(s2 - s1 - 1));
            prefix = xstrdup(s2 + 1);
        } else {
            repo = xstrdup(s1 + 1);
            prefix = xstrdup("");
        }
    } else if (ends_with(host, ".github.io")) {
        host[strlen(host) - strlen(".github.io")] = '\0';
        owner = xstrdup(host);
        const char *s1 = strchr(path, '/');
        if (s1) {
            repo = xstrndup(path, (size_t)(s1 - path));
            prefix = xstrdup(s1 + 1);
        } else {
            repo = xstrdup(path);
            prefix = xstrdup("");
        }
    } else {
        free(host);
        return -1;
    }
    free(host);
    while (prefix && *prefix == '/')
        memmove(prefix, prefix + 1, strlen(prefix));
    size_t plen = prefix ? strlen(prefix) : 0;
    while (plen > 0 && prefix[plen - 1] == '/')
        prefix[--plen] = '\0';
    if (!owner || !*owner || !repo || !*repo) {
        free(owner);
        free(repo);
        free(prefix);
        return -1;
    }
    char *downer = url_decode(owner);
    char *drepo = url_decode(repo);
    char *dprefix = url_decode(prefix);
    free(owner);
    free(repo);
    free(prefix);
    *owner_out = downer;
    *repo_out = drepo;
    *prefix_out = dprefix;
    return 0;
}

static int fetch_with_github(const char *url, const char *dest)
{
    if (fetch_url_to_file(url, dest) == 0)
        return 0;
    char *owner = NULL;
    char *repo = NULL;
    char *prefix = NULL;
    if (github_parse_url(url, &owner, &repo, &prefix) != 0)
        return -1;
    char *encoded = url_encode(prefix);
    char *raw = xasprintf("https://raw.githubusercontent.com/%s/%s/HEAD/%s", owner, repo, encoded);
    int rc = fetch_url_to_file(raw, dest);
    free(raw);
    free(encoded);
    free(owner);
    free(repo);
    free(prefix);
    return rc;
}

static int json_skip_ws(const char **p)
{
    while (**p && isspace((unsigned char)**p))
        (*p)++;
    return 0;
}

static void append_utf8(char **buf, size_t *len, size_t *cap, unsigned int cp)
{
    unsigned char bytes[4];
    size_t n = 0;
    if (cp <= 0x7F) {
        bytes[n++] = (unsigned char)cp;
    } else if (cp <= 0x7FF) {
        bytes[n++] = (unsigned char)(0xC0 | (cp >> 6));
        bytes[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        bytes[n++] = (unsigned char)(0xE0 | (cp >> 12));
        bytes[n++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        bytes[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    } else {
        bytes[n++] = (unsigned char)(0xF0 | (cp >> 18));
        bytes[n++] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        bytes[n++] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        bytes[n++] = (unsigned char)(0x80 | (cp & 0x3F));
    }
    if (*len + n + 1 > *cap) {
        while (*len + n + 1 > *cap)
            *cap *= 2;
        *buf = xrealloc(*buf, *cap);
    }
    memcpy(*buf + *len, bytes, n);
    *len += n;
    (*buf)[*len] = '\0';
}

static char *json_parse_string(const char **p)
{
    if (**p != '"')
        return NULL;
    (*p)++;
    size_t cap = 32;
    size_t len = 0;
    char *buf = xmalloc(cap);
    buf[0] = '\0';
    while (**p && **p != '"') {
        unsigned char c = (unsigned char)**p;
        if (c == '\\') {
            (*p)++;
            char esc = **p;
            if (!esc) {
                free(buf);
                return NULL;
            }
            (*p)++;
            if (esc == '"' || esc == '\\' || esc == '/') {
                char tmp[2] = { esc, '\0' };
                if (len + 2 > cap) {
                    cap *= 2;
                    buf = xrealloc(buf, cap);
                }
                buf[len++] = tmp[0];
                buf[len] = '\0';
            } else if (esc == 'b' || esc == 'f' || esc == 'n' || esc == 'r' || esc == 't') {
                char out = esc == 'b' ? '\b' : esc == 'f' ? '\f' : esc == 'n' ? '\n' : esc == 'r' ? '\r' : '\t';
                if (len + 2 > cap) {
                    cap *= 2;
                    buf = xrealloc(buf, cap);
                }
                buf[len++] = out;
                buf[len] = '\0';
            } else if (esc == 'u') {
                unsigned int cp = 0;
                for (int i = 0; i < 4; i++) {
                    int c2 = (unsigned char)**p;
                    int hv = c2 >= '0' && c2 <= '9' ? c2 - '0' :
                             c2 >= 'a' && c2 <= 'f' ? c2 - 'a' + 10 :
                             c2 >= 'A' && c2 <= 'F' ? c2 - 'A' + 10 : -1;
                    if (hv < 0) {
                        free(buf);
                        return NULL;
                    }
                    cp = (cp << 4) | (unsigned int)hv;
                    (*p)++;
                }
                append_utf8(&buf, &len, &cap, cp);
            } else {
                free(buf);
                return NULL;
            }
        } else {
            if (len + 2 > cap) {
                cap *= 2;
                buf = xrealloc(buf, cap);
            }
            buf[len++] = (char)c;
            buf[len] = '\0';
            (*p)++;
        }
    }
    if (**p != '"') {
        free(buf);
        return NULL;
    }
    (*p)++;
    return buf;
}

static int json_skip_value(const char **p)
{
    json_skip_ws(p);
    if (**p == '"') {
        char *s = json_parse_string(p);
        free(s);
        return s ? 0 : -1;
    }
    if (**p == '{' || **p == '[') {
        char open = **p;
        char close = open == '{' ? '}' : ']';
        (*p)++;
        json_skip_ws(p);
        if (**p == close) {
            (*p)++;
            return 0;
        }
        for (;;) {
            json_skip_ws(p);
            if (open == '{') {
                char *key = json_parse_string(p);
                if (!key)
                    return -1;
                free(key);
                json_skip_ws(p);
                if (**p != ':')
                    return -1;
                (*p)++;
            }
            if (json_skip_value(p) != 0)
                return -1;
            json_skip_ws(p);
            if (**p == ',') {
                (*p)++;
                continue;
            }
            if (**p == close) {
                (*p)++;
                return 0;
            }
            return -1;
        }
    }
    while (**p && **p != ',' && **p != '}' && **p != ']' && !isspace((unsigned char)**p))
        (*p)++;
    return 0;
}

static void dir_entry_free(DirEntry *e)
{
    free(e->name);
    free(e->href);
    free(e->path);
    free(e->download_url);
    free(e->target);
    free(e->type);
    memset(e, 0, sizeof(*e));
}

static int parse_contents_json(const char *json, DirList *out)
{
    const char *p = json;
    json_skip_ws(&p);
    if (*p != '[')
        return -1;
    p++;
    for (;;) {
        json_skip_ws(&p);
        if (*p == ']') {
            p++;
            break;
        }
        if (*p != '{')
            return -1;
        p++;
        DirEntry e;
        memset(&e, 0, sizeof(e));
        for (;;) {
            json_skip_ws(&p);
            if (*p == '}') {
                p++;
                break;
            }
            if (*p != '"') {
                dir_entry_free(&e);
                return -1;
            }
            char *key = json_parse_string(&p);
            if (!key) {
                dir_entry_free(&e);
                return -1;
            }
            json_skip_ws(&p);
            if (*p != ':') {
                free(key);
                dir_entry_free(&e);
                return -1;
            }
            p++;
            json_skip_ws(&p);
            if (strcmp(key, "name") == 0) {
                free(e.name);
                e.name = json_parse_string(&p);
            } else if (strcmp(key, "path") == 0) {
                free(e.path);
                e.path = json_parse_string(&p);
            } else if (strcmp(key, "type") == 0 || strcmp(key, "contentType") == 0) {
                free(e.type);
                e.type = json_parse_string(&p);
            } else if (strcmp(key, "download_url") == 0) {
                free(e.download_url);
                if (*p == '"')
                    e.download_url = json_parse_string(&p);
                else
                    json_skip_value(&p);
            } else if (strcmp(key, "target") == 0) {
                free(e.target);
                if (*p == '"')
                    e.target = json_parse_string(&p);
                else
                    json_skip_value(&p);
            } else {
                json_skip_value(&p);
            }
            free(key);
            json_skip_ws(&p);
            if (*p == ',') {
                p++;
                continue;
            }
            if (*p == '}') {
                p++;
                break;
            }
            dir_entry_free(&e);
            return -1;
        }
        if (e.name && *e.name) {
            if (e.type && (strcmp(e.type, "dir") == 0 || strcmp(e.type, "directory") == 0))
                e.is_dir = 1;
            dirlist_push(out, &e);
        } else {
            dir_entry_free(&e);
        }
        json_skip_ws(&p);
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p == ']') {
            p++;
            break;
        }
        return -1;
    }
    return 0;
}

static int download_github_contents(const char *owner, const char *repo, const char *path,
                                    const char *dest, const char *rel)
{
    char *encoded = url_encode(path);
    char *api;
    if (encoded && *encoded)
        api = xasprintf("https://api.github.com/repos/%s/%s/contents/%s", owner, repo, encoded);
    else
        api = xasprintf("https://api.github.com/repos/%s/%s/contents", owner, repo);
    free(encoded);
    char *tmp = make_temp_file();
    if (!tmp) {
        free(api);
        return -1;
    }
    if (fetch_url_to_file(api, tmp) != 0) {
        unlink(tmp);
        free(tmp);
        free(api);
        return -1;
    }
    char *json = read_file(tmp, NULL);
    unlink(tmp);
    free(tmp);
    free(api);
    if (!json)
        return -1;
    DirList list;
    dirlist_init(&list);
    if (parse_contents_json(json, &list) != 0) {
        free(json);
        dirlist_free(&list);
        return -1;
    }
    free(json);
    int rc = 0;
    for (size_t i = 0; i < list.len; i++) {
        DirEntry *e = &list.items[i];
        if (!safe_component(e->name)) {
            rc = -1;
            break;
        }
        char *dst = path_join(dest, e->name);
        char *rr = *rel ? path_join(rel, e->name) : xstrdup(e->name);
        if (e->is_dir) {
            if (mkdir_p(dst) != 0 || !e->path ||
                download_github_contents(owner, repo, e->path, dst, rr) != 0)
                rc = -1;
        } else if (e->type && strcmp(e->type, "symlink") == 0) {
            if (!e->target || !symlink_target_safe(rr, e->target)) {
                rc = -1;
            } else {
                unlink(dst);
                if (symlink(e->target, dst) != 0)
                    rc = -1;
            }
        } else if (e->download_url) {
            if (fetch_url_to_file(e->download_url, dst) != 0)
                rc = -1;
        } else {
            rc = -1;
        }
        free(dst);
        free(rr);
        if (rc != 0)
            break;
    }
    dirlist_free(&list);
    return rc;
}

static int http_list_dir(const char *url, DirList *out)
{
    char *tmp = make_temp_file();
    if (!tmp)
        return -1;
    if (fetch_url_to_file(url, tmp) != 0) {
        unlink(tmp);
        free(tmp);
        return -1;
    }
    char *html = read_file(tmp, NULL);
    unlink(tmp);
    free(tmp);
    if (!html)
        return -1;
    const char *p = html;
    while ((p = strcasestr(p, "href")) != NULL) {
        p += 4;
        while (*p && isspace((unsigned char)*p))
            p++;
        if (*p != '=') {
            continue;
        }
        p++;
        while (*p && isspace((unsigned char)*p))
            p++;
        char quote = *p;
        if (quote != '"' && quote != '\'')
            continue;
        p++;
        const char *start = p;
        while (*p && *p != quote)
            p++;
        if (!*p)
            break;
        char *href = xstrndup(start, (size_t)(p - start));
        p++;
        char *q = strpbrk(href, "?#");
        if (q)
            *q = '\0';
        if (!*href || href[0] == '/' || href[0] == '#') {
            free(href);
            continue;
        }
        if (strncasecmp(href, "http://", 7) == 0 || strncasecmp(href, "https://", 8) == 0 ||
            strncasecmp(href, "mailto:", 7) == 0 || strncasecmp(href, "javascript:", 11) == 0) {
            free(href);
            continue;
        }
        if (strcmp(href, "..") == 0 || strcmp(href, "../") == 0 ||
            strcmp(href, ".") == 0 || strcmp(href, "./") == 0) {
            free(href);
            continue;
        }
        int isdir = ends_with(href, "/");
        size_t hlen = strlen(href);
        if (isdir)
            href[--hlen] = '\0';
        if (!*href) {
            free(href);
            continue;
        }
        char *name = url_decode(href);
        if (!safe_component(name)) {
            free(name);
            free(href);
            continue;
        }
        int seen = 0;
        for (size_t i = 0; i < out->len; i++) {
            if (strcmp(out->items[i].name, name) == 0) {
                seen = 1;
                break;
            }
        }
        if (!seen) {
            DirEntry e;
            memset(&e, 0, sizeof(e));
            e.name = name;
            e.href = xstrdup(href);
            if (isdir) {
                char *with_slash = xasprintf("%s/", href);
                free(e.href);
                e.href = with_slash;
                e.is_dir = 1;
            }
            dirlist_push(out, &e);
        } else {
            free(name);
        }
        free(href);
    }
    free(html);
    return 0;
}

static int download_http_tree(const char *url, const char *dest)
{
    DirList list;
    dirlist_init(&list);
    if (http_list_dir(url, &list) != 0) {
        dirlist_free(&list);
        return -1;
    }
    int rc = 0;
    for (size_t i = 0; i < list.len; i++) {
        DirEntry *e = &list.items[i];
        char *dst = path_join(dest, e->name);
        char *child = url_join(url, e->href);
        if (e->is_dir) {
            if (mkdir_p(dst) != 0 || download_http_tree(child, dst) != 0)
                rc = -1;
        } else {
            if (fetch_url_to_file(child, dst) != 0)
                rc = -1;
        }
        free(dst);
        free(child);
        if (rc != 0)
            break;
    }
    dirlist_free(&list);
    return rc;
}

static int fetch_github_tree_html(const char *owner, const char *repo, const char *path,
                                  DirList *out)
{
    char *encoded = url_encode(path);
    char *url;
    if (encoded && *encoded)
        url = xasprintf("https://github.com/%s/%s/tree/HEAD/%s", owner, repo, encoded);
    else
        url = xasprintf("https://github.com/%s/%s/tree/HEAD", owner, repo);
    free(encoded);
    char *tmp = make_temp_file();
    if (!tmp) {
        free(url);
        return -1;
    }
    if (fetch_url_to_file(url, tmp) != 0) {
        unlink(tmp);
        free(tmp);
        free(url);
        return -1;
    }
    char *html = read_file(tmp, NULL);
    unlink(tmp);
    free(tmp);
    free(url);
    if (!html)
        return -1;
    const char *marker = strstr(html, "\"tree\":{\"items\":");
    const char *p = marker ? strchr(marker, '[') : NULL;
    int rc = p ? parse_contents_json(p, out) : -1;
    free(html);
    return rc;
}

static int download_github_html_contents(const char *owner, const char *repo,
                                         const char *path, const char *dest)
{
    DirList list;
    dirlist_init(&list);
    if (fetch_github_tree_html(owner, repo, path, &list) != 0) {
        dirlist_free(&list);
        return -1;
    }
    int rc = 0;
    for (size_t i = 0; i < list.len; i++) {
        DirEntry *e = &list.items[i];
        if (!safe_component(e->name)) {
            rc = -1;
            break;
        }
        char *dst = path_join(dest, e->name);
        if (e->is_dir) {
            if (!e->path || mkdir_p(dst) != 0 ||
                download_github_html_contents(owner, repo, e->path, dst) != 0)
                rc = -1;
        } else if (e->path) {
            char *enc = url_encode(e->path);
            char *raw = xasprintf("https://raw.githubusercontent.com/%s/%s/HEAD/%s",
                                  owner, repo, enc);
            free(enc);
            if (fetch_url_to_file(raw, dst) != 0)
                rc = -1;
            free(raw);
        } else {
            rc = -1;
        }
        free(dst);
        if (rc != 0)
            break;
    }
    dirlist_free(&list);
    return rc;
}

int download_package_tree(const char *url, const char *dest)
{
    if (url_is_local(url)) {
        char *path = url_to_local(url);
        if (!path)
            return -1;
        int rc = is_dir(path) ? copy_tree(path, dest) : -1;
        free(path);
        return rc;
    }
    if (!url_is_http(url))
        return -1;
    char *owner = NULL;
    char *repo = NULL;
    char *prefix = NULL;
    if (github_parse_url(url, &owner, &repo, &prefix) == 0) {
        int rc = download_github_contents(owner, repo, prefix, dest, "");
        if (rc != 0) {
            clear_dir(dest);
            rc = download_github_html_contents(owner, repo, prefix, dest);
        }
        free(owner);
        free(repo);
        free(prefix);
        if (rc == 0)
            return 0;
        fprintf(stderr, "lpm: warning: GitHub download failed, trying HTTP listing\n");
        clear_dir(dest);
    }
    return download_http_tree(url, dest);
}
