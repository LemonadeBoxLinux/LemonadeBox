#include "lpm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void)
{
    printf("Usage: lpm [options] <command> [arguments]\n");
    printf("\n");
    printf("Commands:\n");
    printf("  install <package>...  Install packages and dependencies\n");
    printf("  remove <package>...   Remove packages\n");
    printf("  update                Update repository indexes\n");
    printf("  upgrade [package]...  Upgrade installed packages\n");
    printf("\n");
    printf("Options:\n");
    printf("  -y, --yes             Automatically confirm operations\n");
    printf("  -h, --help            Show this help\n");
    printf("  -v, --version         Show the version\n");
    printf("\n");
    printf("Files:\n");
    printf("  /etc/lpm/packages.in        Repository package index\n");
    printf("  /etc/lpm/packages.txt       Installed packages\n");
    printf("  /etc/lpm/packagesver.txt    Installed versions\n");
    printf("  /etc/lpm/pkginfo/<pkg>/     Installed package records\n");
    printf("  /etc/lpm/mirrors/*.l        Repository URLs\n");
}

static int ensure_layout(void)
{
    char *etc = root_path(LPM_ETC);
    char *mirrors = root_path(LPM_MIRRORS);
    char *records = root_path(LPM_RECORDS);
    int rc = 0;
    if (mkdir_p(etc) != 0 || mkdir_p(mirrors) != 0 || mkdir_p(records) != 0)
        rc = -1;
    free(etc);
    free(mirrors);
    free(records);
    if (rc != 0)
        fprintf(stderr, "lpm: cannot create /etc/lpm layout\n");
    return rc;
}

int main(int argc, char **argv)
{
    const char *root = getenv("LPM_ROOT");
    if (root && *root)
        lpm_root = xstrdup(root);
    int yes = 0;
    const char *command = NULL;
    StrList args;
    strlist_init(&args);
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-y") == 0 || strcmp(argv[i], "--yes") == 0) {
            yes = 1;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage();
            strlist_free(&args);
            free(lpm_root);
            return 0;
        } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
            printf("lpm %s\n", LPM_VERSION);
            strlist_free(&args);
            free(lpm_root);
            return 0;
        } else if (!command) {
            command = argv[i];
        } else {
            strlist_push(&args, argv[i]);
        }
    }
    if (!command) {
        usage();
        strlist_free(&args);
        free(lpm_root);
        return 1;
    }
    if (ensure_layout() != 0) {
        strlist_free(&args);
        free(lpm_root);
        return 1;
    }
    int rc = 1;
    if (strcmp(command, "install") == 0) {
        rc = cmd_install((int)args.len, args.items, yes);
    } else if (strcmp(command, "remove") == 0) {
        rc = cmd_remove((int)args.len, args.items, yes);
    } else if (strcmp(command, "update") == 0) {
        if (args.len != 0) {
            fprintf(stderr, "lpm: update takes no arguments\n");
            rc = 1;
        } else {
            rc = cmd_update();
        }
    } else if (strcmp(command, "upgrade") == 0) {
        rc = cmd_upgrade((int)args.len, args.items, yes);
    } else {
        fprintf(stderr, "lpm: unknown command '%s'\n", command);
        usage();
        rc = 1;
    }
    strlist_free(&args);
    free(lpm_root);
    return rc;
}
