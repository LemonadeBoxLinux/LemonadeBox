#include "lpm.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

void pkg_info_init(PkgInfo *info)
{
    info->name = NULL;
    info->maintainer = NULL;
    info->version = NULL;
    info->updated = NULL;
    info->depends = NULL;
}

void pkg_info_free(PkgInfo *info)
{
    free(info->name);
    free(info->maintainer);
    free(info->version);
    free(info->updated);
    free(info->depends);
    pkg_info_init(info);
}

static void set_field(char **field, const char *value)
{
    free(*field);
    *field = xstrdup(value);
}

int pkg_parse_pkginfo_text(const char *text, PkgInfo *info)
{
    pkg_info_init(info);
    if (!text)
        return -1;
    char *copy = xstrdup(text);
    char *save = NULL;
    char *line = strtok_r(copy, "\n", &save);
    while (line) {
        char *s = trim(line);
        if (*s && *s != '#') {
            char *colon = strchr(s, ':');
            if (colon) {
                *colon = '\0';
                char *key = trim(s);
                char *value = trim(colon + 1);
                if (strcasecmp(key, "Package") == 0)
                    set_field(&info->name, value);
                else if (strcasecmp(key, "Maintainer") == 0)
                    set_field(&info->maintainer, value);
                else if (strcasecmp(key, "Version") == 0)
                    set_field(&info->version, value);
                else if (strcasecmp(key, "Updated") == 0)
                    set_field(&info->updated, value);
                else if (strcasecmp(key, "Depends") == 0)
                    set_field(&info->depends, value);
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
    free(copy);
    if (!info->name || !*info->name || !info->version || !*info->version) {
        pkg_info_free(info);
        return -1;
    }
    return 0;
}

int pkg_parse_pkginfo_file(const char *path, PkgInfo *info)
{
    char *data = read_file(path, NULL);
    if (!data) {
        pkg_info_init(info);
        return -1;
    }
    int rc = pkg_parse_pkginfo_text(data, info);
    free(data);
    return rc;
}

static int parse_depends(const char *depends, StrList *out)
{
    if (!depends)
        return 0;
    char *copy = xstrdup(depends);
    char *save = NULL;
    char *token = strtok_r(copy, ", \t\r\n", &save);
    while (token) {
        char *s = trim(token);
        if (*s) {
            char *op = strpbrk(s, "<>=");
            if (op)
                *op = '\0';
            s = trim(s);
            if (!package_name_valid(s)) {
                fprintf(stderr, "lpm: invalid dependency name '%s'\n", s);
                free(copy);
                return -1;
            }
            strlist_push_unique(out, s);
        }
        token = strtok_r(NULL, ", \t\r\n", &save);
    }
    free(copy);
    return 0;
}

static char *record_dir(const char *name)
{
    char *base = root_path(LPM_RECORDS);
    char *dir = path_join(base, name);
    free(base);
    return dir;
}

int pkg_is_installed(const char *name)
{
    char *path = root_path(LPM_INSTALLED);
    StrList lines;
    strlist_init(&lines);
    int found = 0;
    if (read_lines(path, &lines) == 0)
        found = strlist_contains(&lines, name);
    strlist_free(&lines);
    free(path);
    return found;
}

char *pkg_installed_version(const char *name)
{
    char *path = root_path(LPM_VERSIONS);
    StrList lines;
    strlist_init(&lines);
    char *version = NULL;
    if (read_lines(path, &lines) == 0) {
        for (size_t i = 0; i < lines.len; i++) {
            char *copy = xstrdup(lines.items[i]);
            char *sep = copy;
            while (*sep && !isspace((unsigned char)*sep) && *sep != '=')
                sep++;
            if (*sep) {
                char old = *sep;
                *sep = '\0';
                char *v = trim(sep + 1);
                if (strcmp(copy, name) == 0 && *v)
                    version = xstrdup(v);
                (void)old;
            }
            free(copy);
            if (version)
                break;
        }
    }
    strlist_free(&lines);
    free(path);
    return version;
}

int pkg_set_installed(const char *name, const char *version)
{
    char *installed_path = root_path(LPM_INSTALLED);
    StrList installed;
    strlist_init(&installed);
    read_lines(installed_path, &installed);
    strlist_push_unique(&installed, name);
    strlist_sort(&installed);
    int rc = write_lines_atomic(installed_path, &installed);
    strlist_free(&installed);
    free(installed_path);
    if (rc != 0)
        return -1;

    char *versions_path = root_path(LPM_VERSIONS);
    StrList versions;
    strlist_init(&versions);
    read_lines(versions_path, &versions);
    for (size_t i = 0; i < versions.len;) {
        char *copy = xstrdup(versions.items[i]);
        char *sep = copy;
        while (*sep && !isspace((unsigned char)*sep) && *sep != '=')
            sep++;
        int remove = 0;
        if (*sep) {
            *sep = '\0';
            remove = strcmp(copy, name) == 0;
        }
        free(copy);
        if (remove) {
            free(versions.items[i]);
            memmove(&versions.items[i], &versions.items[i + 1],
                    (versions.len - i - 1) * sizeof(char *));
            versions.len--;
        } else {
            i++;
        }
    }
    char *line = xasprintf("%s %s", name, version);
    strlist_push(&versions, line);
    free(line);
    strlist_sort(&versions);
    rc = write_lines_atomic(versions_path, &versions);
    strlist_free(&versions);
    free(versions_path);
    return rc;
}

int pkg_unset_installed(const char *name)
{
    int rc = 0;
    char *installed_path = root_path(LPM_INSTALLED);
    StrList installed;
    strlist_init(&installed);
    if (read_lines(installed_path, &installed) == 0) {
        if (strlist_remove(&installed, name) && write_lines_atomic(installed_path, &installed) != 0)
            rc = -1;
    }
    strlist_free(&installed);
    free(installed_path);

    char *versions_path = root_path(LPM_VERSIONS);
    StrList versions;
    strlist_init(&versions);
    if (read_lines(versions_path, &versions) == 0) {
        int changed = 0;
        for (size_t i = 0; i < versions.len;) {
            char *copy = xstrdup(versions.items[i]);
            char *sep = copy;
            while (*sep && !isspace((unsigned char)*sep) && *sep != '=')
                sep++;
            if (*sep) {
                *sep = '\0';
                if (strcmp(copy, name) == 0) {
                    free(copy);
                    free(versions.items[i]);
                    memmove(&versions.items[i], &versions.items[i + 1],
                            (versions.len - i - 1) * sizeof(char *));
                    versions.len--;
                    changed = 1;
                    continue;
                }
            }
            free(copy);
            i++;
        }
        if (changed && write_lines_atomic(versions_path, &versions) != 0)
            rc = -1;
    }
    strlist_free(&versions);
    free(versions_path);
    return rc;
}

int pkg_load_files(const char *name, StrList *files)
{
    char *dir = record_dir(name);
    char *path = path_join(dir, "files");
    int rc = read_lines(path, files);
    if (rc != 0 && !path_exists(path))
        rc = 0;
    free(path);
    free(dir);
    return rc;
}

int pkg_load_dirs(const char *name, StrList *dirs)
{
    char *dir = record_dir(name);
    char *path = path_join(dir, "dirs");
    int rc = read_lines(path, dirs);
    if (rc != 0 && !path_exists(path))
        rc = 0;
    free(path);
    free(dir);
    return rc;
}

int pkg_owned_by_other(const char *name, const char *rel)
{
    char *base = root_path(LPM_RECORDS);
    DIR *dir = opendir(base);
    if (!dir) {
        free(base);
        return 0;
    }
    int owned = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        if (strcmp(ent->d_name, name) == 0)
            continue;
        char *pkgdir = path_join(base, ent->d_name);
        char *files_path = path_join(pkgdir, "files");
        StrList files;
        strlist_init(&files);
        if (read_lines(files_path, &files) == 0 && strlist_contains(&files, rel))
            owned = 1;
        strlist_free(&files);
        free(files_path);
        free(pkgdir);
        if (owned)
            break;
    }
    closedir(dir);
    free(base);
    return owned;
}

int pkg_reverse_deps(const char *name, const StrList *exclude, StrList *out)
{
    char *installed_path = root_path(LPM_INSTALLED);
    StrList installed;
    strlist_init(&installed);
    int rc = 0;
    if (read_lines(installed_path, &installed) == 0) {
        for (size_t i = 0; i < installed.len; i++) {
            const char *pkg = installed.items[i];
            if (strcmp(pkg, name) == 0)
                continue;
            if (exclude && strlist_contains(exclude, pkg))
                continue;
            char *dir = record_dir(pkg);
            char *pkginfo = path_join(dir, "LEMONADE/pkginfo");
            PkgInfo info;
            pkg_info_init(&info);
            if (pkg_parse_pkginfo_file(pkginfo, &info) == 0) {
                StrList deps;
                strlist_init(&deps);
                if (parse_depends(info.depends, &deps) == 0 && strlist_contains(&deps, name))
                    strlist_push_unique(out, pkg);
                strlist_free(&deps);
            }
            pkg_info_free(&info);
            free(pkginfo);
            free(dir);
        }
    } else {
        rc = -1;
    }
    strlist_free(&installed);
    free(installed_path);
    return rc;
}

static int run_package_script(const char *name, const char *script)
{
    char *dir = record_dir(name);
    char *path = path_join(dir, "LEMONADE");
    char *script_path = path_join(path, script);
    free(path);
    free(dir);
    if (!path_exists(script_path)) {
        free(script_path);
        return 0;
    }
    printf("Running %s for %s...\n", script, name);
    fflush(stdout);
    int rc = run_script(script_path);
    free(script_path);
    return rc;
}

static int ensure_dir_path(const char *rel, StrList *created)
{
    char *copy = xstrdup(rel);
    size_t len = strlen(copy);
    for (size_t i = 1; i <= len; i++) {
        if (i == len || copy[i] == '/') {
            char saved = copy[i];
            copy[i] = '\0';
            char *path = root_path(copy);
            struct stat st;
            if (lstat(path, &st) == 0) {
                if (!S_ISDIR(st.st_mode)) {
                    free(path);
                    free(copy);
                    return -1;
                }
            } else {
                if (mkdir(path, 0755) != 0) {
                    free(path);
                    free(copy);
                    return -1;
                }
                strlist_push_unique(created, copy);
            }
            free(path);
            copy[i] = saved;
        }
    }
    free(copy);
    return 0;
}

static int default_exec_path(const char *rel)
{
    return starts_with(rel, "bin/") || starts_with(rel, "sbin/") ||
           starts_with(rel, "usr/bin/") || starts_with(rel, "usr/sbin/") ||
           starts_with(rel, "usr/libexec/") ||
           starts_with(rel, "usr/local/bin/") || starts_with(rel, "usr/local/sbin/");
}

static mode_t mode_for_rel(const char *rel, mode_t srcmode)
{
    (void)srcmode;
    return default_exec_path(rel) ? 0755 : 0644;
}

static char *parent_rel(const char *rel)
{
    char *copy = xstrdup(rel);
    char *slash = strrchr(copy, '/');
    if (!slash) {
        free(copy);
        return xstrdup("");
    }
    *slash = '\0';
    return copy;
}

static int install_walk(const char *pkgname, const char *src, const char *rel_prefix,
                        StrList *files, StrList *dirs)
{
    DIR *dir = opendir(src);
    if (!dir)
        return -1;
    int rc = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        if (!*rel_prefix && strcmp(ent->d_name, "LEMONADE") == 0)
            continue;
        char *rel = *rel_prefix ? path_join(rel_prefix, ent->d_name) : xstrdup(ent->d_name);
        if (!safe_relpath(rel) || reserved_relpath(rel)) {
            fprintf(stderr, "lpm: unsafe package path '%s'\n", rel);
            free(rel);
            rc = -1;
            break;
        }
        char *srcpath = path_join(src, ent->d_name);
        struct stat st;
        if (lstat(srcpath, &st) != 0) {
            free(srcpath);
            free(rel);
            rc = -1;
            break;
        }
        if (S_ISDIR(st.st_mode)) {
            if (ensure_dir_path(rel, dirs) != 0) {
                free(srcpath);
                free(rel);
                rc = -1;
                break;
            }
            if (install_walk(pkgname, srcpath, rel, files, dirs) != 0) {
                free(srcpath);
                free(rel);
                rc = -1;
                break;
            }
        } else if (S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)) {
            char *parent = parent_rel(rel);
            if (*parent && ensure_dir_path(parent, dirs) != 0) {
                free(parent);
                free(srcpath);
                free(rel);
                rc = -1;
                break;
            }
            free(parent);
            char *dst = root_path(rel);
            if (pkg_owned_by_other(pkgname, rel)) {
                fprintf(stderr, "lpm: '%s' is owned by another package\n", rel);
                free(dst);
                free(srcpath);
                free(rel);
                rc = -1;
                break;
            }
            if (S_ISREG(st.st_mode)) {
                if (copy_file_atomic(srcpath, dst, mode_for_rel(rel, st.st_mode)) != 0) {
                    fprintf(stderr, "lpm: cannot install '%s'\n", rel);
                    free(dst);
                    free(srcpath);
                    free(rel);
                    rc = -1;
                    break;
                }
            } else {
                size_t cap = st.st_size > 0 ? (size_t)st.st_size + 1 : 4096;
                char *target = xmalloc(cap + 1);
                ssize_t n = readlink(srcpath, target, cap);
                if (n < 0 || (size_t)n >= cap || !symlink_target_safe(rel, target)) {
                    free(target);
                    free(dst);
                    free(srcpath);
                    free(rel);
                    rc = -1;
                    break;
                }
                target[n] = '\0';
                unlink(dst);
                if (symlink(target, dst) != 0) {
                    free(target);
                    free(dst);
                    free(srcpath);
                    free(rel);
                    rc = -1;
                    break;
                }
                free(target);
            }
            strlist_push_unique(files, rel);
            free(dst);
        }
        free(srcpath);
        free(rel);
    }
    closedir(dir);
    return rc;
}

static int save_record(const char *name, const char *pkgdir, const StrList *files, const StrList *dirs)
{
    char *record = record_dir(name);
    remove_tree(record);
    if (mkdir_p(record) != 0) {
        free(record);
        return -1;
    }
    char *src_meta = path_join(pkgdir, "LEMONADE");
    char *dst_meta = path_join(record, "LEMONADE");
    int rc = copy_tree(src_meta, dst_meta);
    free(src_meta);
    free(dst_meta);
    if (rc == 0) {
        char *files_path = path_join(record, "files");
        rc = write_lines_atomic(files_path, files);
        free(files_path);
    }
    if (rc == 0) {
        char *dirs_path = path_join(record, "dirs");
        rc = write_lines_atomic(dirs_path, dirs);
        free(dirs_path);
    }
    if (rc != 0)
        remove_tree(record);
    free(record);
    return rc;
}

static void remove_record(const char *name)
{
    char *record = record_dir(name);
    remove_tree(record);
    free(record);
}

static void remove_files(const char *name, StrList *files, StrList *dirs)
{
    for (size_t i = 0; i < files->len; i++) {
        const char *rel = files->items[i];
        if (!safe_relpath(rel) || reserved_relpath(rel))
            continue;
        if (pkg_owned_by_other(name, rel))
            continue;
        char *dst = root_path(rel);
        struct stat st;
        if (lstat(dst, &st) == 0 && !S_ISDIR(st.st_mode))
            unlink(dst);
        free(dst);
    }
    for (size_t i = dirs->len; i > 0; i--) {
        const char *rel = dirs->items[i - 1];
        if (!safe_relpath(rel) || reserved_relpath(rel))
            continue;
        char *dst = root_path(rel);
        rmdir(dst);
        free(dst);
    }
}

static int install_one(const char *name)
{
    PkgInfo info;
    pkg_info_init(&info);
    char *repo = NULL;
    char *pkgurl = NULL;
    if (repo_find(name, &info, &repo, &pkgurl) != 0)
        return -1;
    free(repo);
    char *pkgdir = NULL;
    if (repo_fetch_package(pkgurl, &pkgdir) != 0) {
        free(pkgurl);
        pkg_info_free(&info);
        return -1;
    }
    free(pkgurl);
    char *pkginfo_path = path_join(pkgdir, "LEMONADE/pkginfo");
    PkgInfo actual;
    pkg_info_init(&actual);
    if (pkg_parse_pkginfo_file(pkginfo_path, &actual) != 0 || !streq(actual.name, name)) {
        fprintf(stderr, "lpm: invalid package metadata for '%s'\n", name);
        free(pkginfo_path);
        pkg_info_free(&actual);
        pkg_info_free(&info);
        remove_tree(pkgdir);
        free(pkgdir);
        return -1;
    }
    free(pkginfo_path);
    if (pkg_is_installed(name)) {
        printf("Package '%s' is already installed.\n", name);
        pkg_info_free(&actual);
        pkg_info_free(&info);
        remove_tree(pkgdir);
        free(pkgdir);
        return 0;
    }
    StrList files;
    StrList dirs;
    strlist_init(&files);
    strlist_init(&dirs);
    int rc = install_walk(name, pkgdir, "", &files, &dirs);
    if (rc == 0)
        rc = save_record(name, pkgdir, &files, &dirs);
    if (rc == 0)
        rc = pkg_set_installed(name, actual.version);
    if (rc != 0) {
        remove_files(name, &files, &dirs);
        remove_record(name);
        pkg_unset_installed(name);
        strlist_free(&files);
        strlist_free(&dirs);
        pkg_info_free(&actual);
        pkg_info_free(&info);
        remove_tree(pkgdir);
        free(pkgdir);
        return -1;
    }
    if (run_package_script(name, "exec") != 0) {
        fprintf(stderr, "lpm: installation script for '%s' failed\n", name);
        remove_files(name, &files, &dirs);
        remove_record(name);
        pkg_unset_installed(name);
        strlist_free(&files);
        strlist_free(&dirs);
        pkg_info_free(&actual);
        pkg_info_free(&info);
        remove_tree(pkgdir);
        free(pkgdir);
        return -1;
    }
    printf("Installed %s %s.\n", name, actual.version);
    strlist_free(&files);
    strlist_free(&dirs);
    pkg_info_free(&actual);
    pkg_info_free(&info);
    remove_tree(pkgdir);
    free(pkgdir);
    return 0;
}

static int resolve_deps(const char *name, StrList *plan, StrList *visiting)
{
    if (pkg_is_installed(name))
        return 0;
    if (strlist_contains(visiting, name)) {
        fprintf(stderr, "lpm: dependency cycle involving '%s'\n", name);
        return -1;
    }
    strlist_push(visiting, name);
    PkgInfo info;
    pkg_info_init(&info);
    char *repo = NULL;
    char *pkgurl = NULL;
    if (repo_find(name, &info, &repo, &pkgurl) != 0) {
        strlist_remove(visiting, name);
        return -1;
    }
    free(repo);
    free(pkgurl);
    StrList deps;
    strlist_init(&deps);
    int rc = parse_depends(info.depends, &deps);
    if (rc == 0) {
        for (size_t i = 0; i < deps.len; i++) {
            if (resolve_deps(deps.items[i], plan, visiting) != 0) {
                rc = -1;
                break;
            }
        }
    }
    strlist_free(&deps);
    pkg_info_free(&info);
    strlist_remove(visiting, name);
    if (rc == 0)
        strlist_push_unique(plan, name);
    return rc;
}

static int install_plan(const StrList *plan)
{
    for (size_t i = 0; i < plan->len; i++) {
        if (install_one(plan->items[i]) != 0)
            return -1;
    }
    return 0;
}

int cmd_install(int argc, char **argv, int yes)
{
    if (argc < 1) {
        fprintf(stderr, "lpm: install requires at least one package\n");
        return 1;
    }
    for (int i = 0; i < argc; i++) {
        if (!package_name_valid(argv[i])) {
            fprintf(stderr, "lpm: invalid package name '%s'\n", argv[i]);
            return 1;
        }
    }
    StrList plan;
    StrList visiting;
    strlist_init(&plan);
    strlist_init(&visiting);
    for (int i = 0; i < argc; i++) {
        if (resolve_deps(argv[i], &plan, &visiting) != 0) {
            strlist_free(&plan);
            strlist_free(&visiting);
            return 1;
        }
    }
    if (plan.len == 0) {
        printf("All requested packages are already installed.\n");
        strlist_free(&plan);
        strlist_free(&visiting);
        return 0;
    }
    printf("The following packages will be installed:\n");
    for (size_t i = 0; i < plan.len; i++)
        printf("  %s\n", plan.items[i]);
    if (!prompt_confirm("Proceed with installation?", yes)) {
        printf("Installation cancelled.\n");
        strlist_free(&plan);
        strlist_free(&visiting);
        return 1;
    }
    int rc = install_plan(&plan);
    strlist_free(&plan);
    strlist_free(&visiting);
    if (rc != 0) {
        fprintf(stderr, "lpm: installation failed\n");
        return 1;
    }
    printf("Installation complete.\n");
    return 0;
}

static int remove_one(const char *name)
{
    if (run_package_script(name, "execrm") != 0) {
        fprintf(stderr, "lpm: removal script for '%s' failed\n", name);
        return -1;
    }
    StrList files;
    StrList dirs;
    strlist_init(&files);
    strlist_init(&dirs);
    pkg_load_files(name, &files);
    pkg_load_dirs(name, &dirs);
    remove_files(name, &files, &dirs);
    strlist_free(&files);
    strlist_free(&dirs);
    remove_record(name);
    pkg_unset_installed(name);
    printf("Removed %s.\n", name);
    return 0;
}

int cmd_remove(int argc, char **argv, int yes)
{
    if (argc < 1) {
        fprintf(stderr, "lpm: remove requires at least one package\n");
        return 1;
    }
    StrList targets;
    strlist_init(&targets);
    for (int i = 0; i < argc; i++) {
        if (!package_name_valid(argv[i])) {
            fprintf(stderr, "lpm: invalid package name '%s'\n", argv[i]);
            strlist_free(&targets);
            return 1;
        }
        if (!pkg_is_installed(argv[i])) {
            fprintf(stderr, "lpm: package '%s' is not installed\n", argv[i]);
            strlist_free(&targets);
            return 1;
        }
        strlist_push_unique(&targets, argv[i]);
    }
    for (size_t i = 0; i < targets.len; i++) {
        StrList dependents;
        strlist_init(&dependents);
        pkg_reverse_deps(targets.items[i], &targets, &dependents);
        if (dependents.len > 0) {
            fprintf(stderr, "lpm: cannot remove '%s': required by", targets.items[i]);
            for (size_t j = 0; j < dependents.len; j++)
                fprintf(stderr, " %s", dependents.items[j]);
            fprintf(stderr, "\n");
            strlist_free(&dependents);
            strlist_free(&targets);
            return 1;
        }
        strlist_free(&dependents);
    }
    printf("The following packages will be removed:\n");
    for (size_t i = 0; i < targets.len; i++)
        printf("  %s\n", targets.items[i]);
    if (!prompt_confirm("Proceed with removal?", yes)) {
        printf("Removal cancelled.\n");
        strlist_free(&targets);
        return 1;
    }
    for (size_t i = 0; i < targets.len; i++) {
        if (remove_one(targets.items[i]) != 0) {
            strlist_free(&targets);
            return 1;
        }
    }
    printf("Removal complete.\n");
    strlist_free(&targets);
    return 0;
}

typedef struct {
    char *name;
    char *old_version;
    char *new_version;
    char *repo;
    char *pkgurl;
    PkgInfo info;
} Upgrade;

static void upgrade_free(Upgrade *u)
{
    free(u->name);
    free(u->old_version);
    free(u->new_version);
    free(u->repo);
    free(u->pkgurl);
    pkg_info_free(&u->info);
}

static int upgrade_one(Upgrade *u)
{
    char *pkgdir = NULL;
    if (repo_fetch_package(u->pkgurl, &pkgdir) != 0)
        return -1;
    char *pkginfo_path = path_join(pkgdir, "LEMONADE/pkginfo");
    PkgInfo actual;
    pkg_info_init(&actual);
    if (pkg_parse_pkginfo_file(pkginfo_path, &actual) != 0 || !streq(actual.name, u->name)) {
        fprintf(stderr, "lpm: invalid package metadata for '%s'\n", u->name);
        free(pkginfo_path);
        pkg_info_free(&actual);
        remove_tree(pkgdir);
        free(pkgdir);
        return -1;
    }
    free(pkginfo_path);
    if (run_package_script(u->name, "execrm") != 0) {
        fprintf(stderr, "lpm: removal script for '%s' failed\n", u->name);
        pkg_info_free(&actual);
        remove_tree(pkgdir);
        free(pkgdir);
        return -1;
    }
    StrList old_files;
    StrList old_dirs;
    StrList new_files;
    StrList new_dirs;
    strlist_init(&old_files);
    strlist_init(&old_dirs);
    strlist_init(&new_files);
    strlist_init(&new_dirs);
    pkg_load_files(u->name, &old_files);
    pkg_load_dirs(u->name, &old_dirs);
    int rc = install_walk(u->name, pkgdir, "", &new_files, &new_dirs);
    if (rc == 0) {
        for (size_t i = 0; i < old_files.len; i++) {
            const char *rel = old_files.items[i];
            if (strlist_contains(&new_files, rel))
                continue;
            if (!safe_relpath(rel) || reserved_relpath(rel))
                continue;
            if (pkg_owned_by_other(u->name, rel))
                continue;
            char *dst = root_path(rel);
            struct stat st;
            if (lstat(dst, &st) == 0 && !S_ISDIR(st.st_mode))
                unlink(dst);
            free(dst);
        }
        for (size_t i = old_dirs.len; i > 0; i--) {
            const char *rel = old_dirs.items[i - 1];
            if (strlist_contains(&new_dirs, rel))
                continue;
            if (!safe_relpath(rel) || reserved_relpath(rel))
                continue;
            char *dst = root_path(rel);
            rmdir(dst);
            free(dst);
        }
    }
    if (rc == 0)
        rc = save_record(u->name, pkgdir, &new_files, &new_dirs);
    if (rc == 0)
        rc = pkg_set_installed(u->name, actual.version);
    if (rc == 0 && run_package_script(u->name, "exec") != 0) {
        fprintf(stderr, "lpm: installation script for '%s' failed\n", u->name);
        rc = -1;
    }
    if (rc == 0)
        printf("Upgraded %s from %s to %s.\n", u->name, u->old_version, actual.version);
    strlist_free(&old_files);
    strlist_free(&old_dirs);
    strlist_free(&new_files);
    strlist_free(&new_dirs);
    pkg_info_free(&actual);
    remove_tree(pkgdir);
    free(pkgdir);
    return rc;
}

static int ensure_dependency(const char *dep)
{
    if (pkg_is_installed(dep))
        return 0;
    StrList plan;
    StrList visiting;
    strlist_init(&plan);
    strlist_init(&visiting);
    int rc = resolve_deps(dep, &plan, &visiting);
    if (rc == 0 && plan.len > 0)
        rc = install_plan(&plan);
    strlist_free(&plan);
    strlist_free(&visiting);
    return rc;
}

int cmd_upgrade(int argc, char **argv, int yes)
{
    StrList targets;
    strlist_init(&targets);
    if (argc > 0) {
        for (int i = 0; i < argc; i++) {
            if (!package_name_valid(argv[i])) {
                fprintf(stderr, "lpm: invalid package name '%s'\n", argv[i]);
                strlist_free(&targets);
                return 1;
            }
            if (!pkg_is_installed(argv[i])) {
                fprintf(stderr, "lpm: package '%s' is not installed\n", argv[i]);
                strlist_free(&targets);
                return 1;
            }
            strlist_push_unique(&targets, argv[i]);
        }
    } else {
        char *path = root_path(LPM_INSTALLED);
        if (read_lines(path, &targets) != 0) {
            free(path);
            printf("No packages installed.\n");
            return 0;
        }
        free(path);
    }
    if (targets.len == 0) {
        printf("No packages installed.\n");
        strlist_free(&targets);
        return 0;
    }
    if (!repo_index_exists()) {
        fprintf(stderr, "lpm: package index not found. Run 'lpm update' first.\n");
        strlist_free(&targets);
        return 1;
    }
    Upgrade *ups = xcalloc(targets.len, sizeof(Upgrade));
    size_t up_count = 0;
    for (size_t i = 0; i < targets.len; i++) {
        const char *name = targets.items[i];
        PkgInfo info;
        pkg_info_init(&info);
        char *repo = NULL;
        char *pkgurl = NULL;
        if (repo_find(name, &info, &repo, &pkgurl) != 0) {
            fprintf(stderr, "lpm: warning: cannot check upgrades for '%s'\n", name);
            pkg_info_free(&info);
            continue;
        }
        char *oldver = pkg_installed_version(name);
        if (!oldver)
            oldver = xstrdup("");
        if (version_compare(info.version, oldver) > 0) {
            Upgrade *u = &ups[up_count++];
            u->name = xstrdup(name);
            u->old_version = oldver;
            u->new_version = xstrdup(info.version);
            u->repo = repo;
            u->pkgurl = pkgurl;
            u->info = info;
        } else {
            free(oldver);
            free(repo);
            free(pkgurl);
            pkg_info_free(&info);
        }
    }
    strlist_free(&targets);
    if (up_count == 0) {
        printf("All packages are up to date.\n");
        free(ups);
        return 0;
    }
    printf("The following packages will be upgraded:\n");
    for (size_t i = 0; i < up_count; i++)
        printf("  %s %s -> %s\n", ups[i].name, ups[i].old_version, ups[i].new_version);
    if (!prompt_confirm("Proceed with upgrade?", yes)) {
        printf("Upgrade cancelled.\n");
        for (size_t i = 0; i < up_count; i++)
            upgrade_free(&ups[i]);
        free(ups);
        return 1;
    }
    for (size_t i = 0; i < up_count; i++) {
        StrList deps;
        strlist_init(&deps);
        if (parse_depends(ups[i].info.depends, &deps) == 0) {
            for (size_t j = 0; j < deps.len; j++) {
                if (ensure_dependency(deps.items[j]) != 0) {
                    fprintf(stderr, "lpm: cannot satisfy dependency '%s' for '%s'\n",
                            deps.items[j], ups[i].name);
                    strlist_free(&deps);
                    for (size_t k = 0; k < up_count; k++)
                        upgrade_free(&ups[k]);
                    free(ups);
                    return 1;
                }
            }
        }
        strlist_free(&deps);
        if (upgrade_one(&ups[i]) != 0) {
            for (size_t k = 0; k < up_count; k++)
                upgrade_free(&ups[k]);
            free(ups);
            return 1;
        }
    }
    for (size_t i = 0; i < up_count; i++)
        upgrade_free(&ups[i]);
    free(ups);
    printf("Upgrade complete.\n");
    return 0;
}

int cmd_update(void)
{
    return repo_update();
}
