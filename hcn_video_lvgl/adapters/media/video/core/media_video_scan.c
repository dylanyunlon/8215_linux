#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../media_video_scan.h"

void mv_list_init(mv_list_t *list)
{
    memset(list, 0, sizeof(*list));
}

void mv_list_free(mv_list_t *list)
{
    free(list->items);
    memset(list, 0, sizeof(*list));
}

int mv_list_append(mv_list_t *list, const media_video_item_t *item)
{
    if (list->count >= MV_SCAN_MAX_ITEMS) return -ENOSPC;
    if (list->count == list->capacity) {
        int cap = list->capacity ? list->capacity * 2 : 64;
        media_video_item_t *p = (media_video_item_t *)realloc(list->items, (size_t)cap * sizeof(*p));
        if (!p) return -ENOMEM;
        list->items = p;
        list->capacity = cap;
    }
    list->items[list->count++] = *item;
    return 0;
}

int mv_natural_compare(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            const char *ea = a;
            const char *eb = b;
            size_t la;
            size_t lb;
            int c;
            while (*a == '0') a++;
            while (*b == '0') b++;
            ea = a;
            eb = b;
            while (*ea >= '0' && *ea <= '9') ea++;
            while (*eb >= '0' && *eb <= '9') eb++;
            la = (size_t)(ea - a);
            lb = (size_t)(eb - b);
            if (la != lb) return la < lb ? -1 : 1;
            c = strncmp(a, b, la);
            if (c) return c < 0 ? -1 : 1;
            a = ea;
            b = eb;
            continue;
        }
        {
            int ca = tolower((unsigned char)*a);
            int cb = tolower((unsigned char)*b);
            if (ca != cb) return ca < cb ? -1 : 1;
        }
        a++;
        b++;
    }
    if (*a) return 1;
    if (*b) return -1;
    return 0;
}

static int item_compare(const void *pa, const void *pb)
{
    const media_video_item_t *a = (const media_video_item_t *)pa;
    const media_video_item_t *b = (const media_video_item_t *)pb;
    int c = mv_natural_compare(a->folder, b->folder);
    if (c) return c;
    c = strcmp(a->path, b->path) == 0 ? 0 : mv_natural_compare(a->title, b->title);
    if (c) return c;
    return strcmp(a->path, b->path);
}

void mv_list_sort(mv_list_t *list)
{
    if (list->count > 1) qsort(list->items, (size_t)list->count, sizeof(list->items[0]), item_compare);
}

int mv_list_folders(const mv_list_t *list, int first, char (*names)[MEDIA_VIDEO_NAME_MAX], int capacity)
{
    int seen = 0;
    int out = 0;
    int i;
    for (i = 0; i < list->count; i++) {
        int dup = 0;
        int j;
        for (j = 0; j < i && !dup; j++)
            if (strcmp(list->items[j].folder, list->items[i].folder) == 0) dup = 1;
        if (dup) continue;
        if (seen++ < first) continue;
        if (out >= capacity) break;
        snprintf(names[out], MEDIA_VIDEO_NAME_MAX, "%s", list->items[i].folder);
        out++;
    }
    return out;
}

bool mv_path_under(const char *path, const char *dir)
{
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') n--;
    if (strncmp(path, dir, n) != 0) return false;
    return path[n] == '/' || path[n] == '\0';
}

static void basename_of(const char *path, char *out, size_t cap)
{
    const char *slash = strrchr(path, '/');
    snprintf(out, cap, "%.*s", (int)cap - 1, slash ? slash + 1 : path);
}

static void make_item(const char *dir, const char *name, int64_t size, media_video_item_t *it)
{
    char *dot;
    memset(it, 0, sizeof(*it));
    snprintf(it->path, sizeof(it->path), "%s/%s", dir, name);
    snprintf(it->title, sizeof(it->title), "%.*s", (int)sizeof(it->title) - 1, name);
    dot = strrchr(it->title, '.');
    if (dot) *dot = '\0';
    basename_of(dir, it->folder, sizeof(it->folder));
    it->size = size;
}

static int scan_dir(mv_list_t *list, const char *dir, int depth, const volatile int *cancel)
{
    DIR *d;
    struct dirent *e;
    char nomedia[MEDIA_VIDEO_PATH_MAX];
    int rc = 0;
    if (depth > MV_SCAN_MAX_DEPTH) return 0;
    snprintf(nomedia, sizeof(nomedia), "%s/.nomedia", dir);
    if (access(nomedia, F_OK) == 0) return 0;
    d = opendir(dir);
    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        char full[MEDIA_VIDEO_PATH_MAX];
        struct stat st;
        if (cancel && __atomic_load_n((const int *)cancel, __ATOMIC_RELAXED)) {
            rc = -ECANCELED;
            break;
        }
        if (e->d_name[0] == '.') continue;
        if (snprintf(full, sizeof(full), "%s/%s", dir, e->d_name) >= (int)sizeof(full)) continue;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) continue;
        if (S_ISDIR(st.st_mode)) {
            rc = scan_dir(list, full, depth + 1, cancel);
            if (rc == -ECANCELED || rc == -ENOMEM) break;
            rc = 0;
        } else if (S_ISREG(st.st_mode) && st.st_size > 0 && mv_is_video_file(e->d_name)) {
            media_video_item_t it;
            make_item(dir, e->d_name, (int64_t)st.st_size, &it);
            rc = mv_list_append(list, &it);
            if (rc == -ENOSPC) {
                rc = 0;
                break;
            }
            if (rc != 0) break;
        }
    }
    closedir(d);
    return rc;
}

int mv_scan_directory(mv_list_t *list, const char *root, const volatile int *cancel)
{
    int rc;
    char clean[MEDIA_VIDEO_PATH_MAX];
    size_t n;
    if (!list || !root || !*root) return -EINVAL;
    snprintf(clean, sizeof(clean), "%s", root);
    n = strlen(clean);
    while (n > 1 && clean[n - 1] == '/') clean[--n] = '\0';
    rc = scan_dir(list, clean, 0, cancel);
    mv_list_sort(list);
    return rc;
}
