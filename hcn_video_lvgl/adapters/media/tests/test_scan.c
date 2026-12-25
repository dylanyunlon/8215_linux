#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>

#include "check.h"
#include "media_video_scan.h"

static void touch(const char *path, int bytes)
{
    int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    char buf[64];
    memset(buf, 'x', sizeof(buf));
    for (int i = 0; i < bytes; i++) (void)!write(fd, buf, 1);
    close(fd);
}

static void build_tree(const char *root)
{
    char p[512];
    snprintf(p, sizeof(p), "rm -rf %s && mkdir -p %s/a/.hiddendir %s/b/deep %s/nomedia %s/c", root, root, root, root, root);
    (void)!system(p);
    snprintf(p, sizeof(p), "%s/a/v10.mp4", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/a/v2.MP4", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/a/V1.mkv", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/a/.hidden.mp4", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/a/.hiddendir/x.mp4", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/a/notes.txt", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/a/empty.mp4", root); touch(p, 0);
    snprintf(p, sizeof(p), "%s/a/noext", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/b/clip.webm", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/b/deep/movie.rmvb", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/nomedia/.nomedia", root); touch(p, 1);
    snprintf(p, sizeof(p), "%s/nomedia/x.mp4", root); touch(p, 10);
    snprintf(p, sizeof(p), "%s/c/a.avi", root); touch(p, 10);
    snprintf(p, sizeof(p), "ln -s %s %s/a/loop", root, root);
    (void)!system(p);
    snprintf(p, sizeof(p), "ln -s %s/c/a.avi %s/a/link.avi", root, root);
    (void)!system(p);
}

static void test_formats(void)
{
    int n = 0;
    const mv_format_t *f = mv_formats(&n);
    CHECK_EQ(n, 16);
    CHECK(f[0].ext != NULL);
    CHECK(mv_is_video_file("a.mp4"));
    CHECK(mv_is_video_file("a.MKV"));
    CHECK(mv_is_video_file("x.y.Rmvb"));
    CHECK(mv_is_video_file("a.3gp"));
    CHECK(!mv_is_video_file("a.mp3"));
    CHECK(!mv_is_video_file("mp4"));
    CHECK(!mv_is_video_file("a."));
    CHECK(!mv_is_video_file("a.mp4x"));
    CHECK(!mv_is_video_file(NULL));
    CHECK(!mv_is_video_file("a.m2ts"));
}

static void test_natural(void)
{
    CHECK(mv_natural_compare("v2", "v10") < 0);
    CHECK(mv_natural_compare("v10", "v2") > 0);
    CHECK(mv_natural_compare("A", "a") == 0);
    CHECK(mv_natural_compare("a1", "a01") == 0);
    CHECK(mv_natural_compare("abc", "abd") < 0);
    CHECK(mv_natural_compare("ab", "abc") < 0);
    CHECK(mv_natural_compare("file100", "file99") > 0);
}

static void test_scan(void)
{
    const char *root = "/tmp/mv_scan_tree";
    mv_list_t list;
    char names[8][MEDIA_VIDEO_NAME_MAX];
    int n;
    build_tree(root);
    mv_list_init(&list);
    CHECK_EQ(mv_scan_directory(&list, root, NULL), 0);
    CHECK_EQ(list.count, 6);
    CHECK_STR(list.items[0].folder, "a");
    CHECK_STR(list.items[0].title, "V1");
    CHECK_STR(list.items[1].title, "v2");
    CHECK_STR(list.items[2].title, "v10");
    CHECK_STR(list.items[3].folder, "b");
    CHECK_STR(list.items[3].title, "clip");
    CHECK_STR(list.items[4].folder, "c");
    CHECK_STR(list.items[5].folder, "deep");
    CHECK_STR(list.items[5].title, "movie");
    CHECK_EQ(list.items[0].size, 10);
    CHECK(strstr(list.items[0].path, "/a/V1.mkv") != NULL);
    n = mv_list_folders(&list, 0, names, 8);
    CHECK_EQ(n, 4);
    CHECK_STR(names[0], "a");
    CHECK_STR(names[3], "deep");
    n = mv_list_folders(&list, 2, names, 1);
    CHECK_EQ(n, 1);
    CHECK_STR(names[0], "c");
    mv_list_free(&list);

    volatile int cancel = 1;
    mv_list_init(&list);
    CHECK_EQ(mv_scan_directory(&list, root, &cancel), -ECANCELED);
    mv_list_free(&list);

    mv_list_init(&list);
    CHECK_EQ(mv_scan_directory(&list, "/nonexistent/dir", NULL), 0);
    CHECK_EQ(list.count, 0);
    CHECK_EQ(mv_scan_directory(&list, "", NULL), -EINVAL);
    mv_list_free(&list);

    mv_list_init(&list);
    char sub[600];
    snprintf(sub, sizeof(sub), "%s/", root);
    CHECK_EQ(mv_scan_directory(&list, sub, NULL), 0);
    CHECK_EQ(list.count, 6);
    CHECK(strstr(list.items[0].path, "//") == NULL);
    mv_list_free(&list);
}

static void test_depth_and_limit(void)
{
    const char *root = "/tmp/mv_scan_deep";
    char cmd[2048];
    char dir[512];
    mv_list_t list;
    int i;
    snprintf(dir, sizeof(dir), "%s", root);
    snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
    (void)!system(cmd);
    for (i = 0; i < 12; i++) {
        char add[16];
        snprintf(add, sizeof(add), "/d%d", i);
        strcat(dir, add);
    }
    snprintf(cmd, sizeof(cmd), "mkdir -p %s && echo x > %s/deep.mp4 && echo x > %s/top.mp4", dir, dir, root);
    (void)!system(cmd);
    mv_list_init(&list);
    CHECK_EQ(mv_scan_directory(&list, root, NULL), 0);
    CHECK_EQ(list.count, 1);
    CHECK_STR(list.items[0].title, "top");
    mv_list_free(&list);

    snprintf(cmd, sizeof(cmd), "rm -rf %s && mkdir -p %s", root, root);
    (void)!system(cmd);
    for (i = 0; i < MV_SCAN_MAX_ITEMS + 10; i++) {
        char p[600];
        snprintf(p, sizeof(p), "%s/f%05d.mp4", root, i);
        touch(p, 1);
    }
    mv_list_init(&list);
    CHECK_EQ(mv_scan_directory(&list, root, NULL), 0);
    CHECK_EQ(list.count, MV_SCAN_MAX_ITEMS);
    mv_list_free(&list);
}

static void test_path_under(void)
{
    CHECK(mv_path_under("/media/sd/a.mp4", "/media/sd"));
    CHECK(mv_path_under("/media/sd/a.mp4", "/media/sd/"));
    CHECK(!mv_path_under("/media/sd2/a.mp4", "/media/sd"));
    CHECK(mv_path_under("/media/sd", "/media/sd"));
    CHECK(!mv_path_under("/media", "/media/sd"));
}

int main(void)
{
    test_formats();
    test_natural();
    test_scan();
    test_depth_and_limit();
    test_path_under();
    REPORT();
}
