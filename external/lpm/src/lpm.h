#ifndef LPM_H
#define LPM_H

#include <stddef.h>
#include <sys/types.h>

#define LPM_VERSION "0.1.0"
#define LPM_ETC "etc/lpm"
#define LPM_MIRRORS LPM_ETC "/mirrors"
#define LPM_INDEX LPM_ETC "/packages.in"
#define LPM_INSTALLED LPM_ETC "/packages.txt"
#define LPM_VERSIONS LPM_ETC "/packagesver.txt"
#define LPM_RECORDS LPM_ETC "/pkginfo"

typedef struct {
    char **items;
    size_t len;
    size_t cap;
} StrList;

typedef struct {
    char *name;
    char *maintainer;
    char *version;
    char *updated;
    char *depends;
} PkgInfo;

typedef struct {
    char *name;
    char *href;
    char *path;
    char *download_url;
    char *target;
    char *type;
    int is_dir;
} DirEntry;

typedef struct {
    DirEntry *items;
    size_t len;
    size_t cap;
} DirList;

extern char *lpm_root;

void *xmalloc(size_t size);
void *xcalloc(size_t count, size_t size);
void *xrealloc(void *ptr, size_t size);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *xasprintf(const char *fmt, ...);

char *trim(char *s);
int starts_with(const char *s, const char *prefix);
int ends_with(const char *s, const char *suffix);
int streq(const char *a, const char *b);

void strlist_init(StrList *list);
void strlist_push(StrList *list, const char *s);
int strlist_push_unique(StrList *list, const char *s);
int strlist_contains(const StrList *list, const char *s);
int strlist_remove(StrList *list, const char *s);
void strlist_free(StrList *list);
void strlist_sort(StrList *list);

void dirlist_init(DirList *list);
void dirlist_push(DirList *list, DirEntry *entry);
void dirlist_free(DirList *list);

char *path_join(const char *a, const char *b);
char *root_path(const char *rel);
char *url_join(const char *base, const char *rel);
char *url_encode(const char *s);
char *url_decode(const char *s);
char *url_to_local(const char *url);
int url_is_http(const char *url);
int url_is_local(const char *url);
int safe_relpath(const char *rel);
int reserved_relpath(const char *rel);
int symlink_target_safe(const char *rel, const char *target);
int path_exists(const char *path);
int is_dir(const char *path);
int is_regular(const char *path);
int mkdir_p(const char *path);
int remove_tree(const char *path);
int clear_dir(const char *path);
char *read_file(const char *path, size_t *len_out);
int write_file_atomic(const char *path, const char *data, size_t len, mode_t mode);
int write_lines_atomic(const char *path, const StrList *lines);
int copy_file_atomic(const char *src, const char *dst, mode_t mode);
int copy_tree(const char *src, const char *dst);
int run_program(char *const argv[]);
int run_script(const char *path);
int fetch_url_to_file(const char *url, const char *dest);
char *make_temp_dir(void);
char *make_temp_file(void);
int version_compare(const char *a, const char *b);
int package_name_valid(const char *name);
char *get_arch(void);
int prompt_confirm(const char *question, int assume_yes);
char *read_first_line(const char *path);
int read_lines(const char *path, StrList *out);

void pkg_info_init(PkgInfo *info);
void pkg_info_free(PkgInfo *info);
int pkg_parse_pkginfo_file(const char *path, PkgInfo *info);
int pkg_parse_pkginfo_text(const char *text, PkgInfo *info);

int repo_update(void);
int repo_find(const char *name, PkgInfo *info, char **repo_out, char **pkgurl_out);
int repo_fetch_package(const char *pkgurl, char **dir_out);
int repo_index_exists(void);
int download_package_tree(const char *url, const char *dest);

int pkg_is_installed(const char *name);
char *pkg_installed_version(const char *name);
int pkg_set_installed(const char *name, const char *version);
int pkg_unset_installed(const char *name);
int pkg_load_files(const char *name, StrList *files);
int pkg_load_dirs(const char *name, StrList *dirs);
int pkg_owned_by_other(const char *name, const char *rel);
int pkg_reverse_deps(const char *name, const StrList *exclude, StrList *out);

int cmd_install(int argc, char **argv, int yes);
int cmd_remove(int argc, char **argv, int yes);
int cmd_update(void);
int cmd_upgrade(int argc, char **argv, int yes);

#endif
