#include "check.h"
#include "media_video_playlist.h"

static void test_empty_and_single(void)
{
    mv_playlist_t pl;
    mv_playlist_init(&pl, 7);
    CHECK_EQ(mv_playlist_next(&pl, false), -1);
    CHECK_EQ(mv_playlist_prev(&pl), -1);
    CHECK_EQ(mv_playlist_reset(&pl, 0, -1), 0);
    CHECK_EQ(mv_playlist_next(&pl, true), -1);
    CHECK_EQ(mv_playlist_reset(&pl, 1, 0), 0);
    for (int m = 0; m < 3; m++) {
        mv_playlist_set_repeat(&pl, (media_video_repeat_t)m);
        CHECK_EQ(mv_playlist_next(&pl, true), 0);
        CHECK_EQ(mv_playlist_next(&pl, false), 0);
        CHECK_EQ(mv_playlist_prev(&pl), 0);
    }
    CHECK(mv_playlist_reset(&pl, -1, 0) < 0);
    mv_playlist_free(&pl);
}

static void test_queue(void)
{
    mv_playlist_t pl;
    mv_playlist_init(&pl, 1);
    mv_playlist_reset(&pl, 4, 0);
    CHECK_EQ(mv_playlist_next(&pl, true), 1);
    CHECK_EQ(mv_playlist_next(&pl, true), 2);
    CHECK_EQ(mv_playlist_next(&pl, false), 3);
    CHECK_EQ(mv_playlist_next(&pl, true), 0);
    CHECK_EQ(mv_playlist_prev(&pl), 3);
    CHECK_EQ(mv_playlist_prev(&pl), 2);
    mv_playlist_free(&pl);

    mv_playlist_init(&pl, 1);
    mv_playlist_reset(&pl, 3, -1);
    CHECK_EQ(mv_playlist_next(&pl, false), 0);
    mv_playlist_reset(&pl, 3, -1);
    CHECK_EQ(mv_playlist_prev(&pl), 2);
    mv_playlist_free(&pl);
}

static void test_repeat_one(void)
{
    mv_playlist_t pl;
    mv_playlist_init(&pl, 1);
    mv_playlist_reset(&pl, 5, 2);
    mv_playlist_set_repeat(&pl, MEDIA_VIDEO_REPEAT_ONE);
    CHECK_EQ(mv_playlist_next(&pl, true), 2);
    CHECK_EQ(mv_playlist_next(&pl, true), 2);
    CHECK_EQ(mv_playlist_next(&pl, false), 3);
    CHECK_EQ(mv_playlist_next(&pl, true), 3);
    CHECK_EQ(mv_playlist_prev(&pl), 2);
    mv_playlist_free(&pl);
}

static void test_random_cycle(void)
{
    mv_playlist_t pl;
    int seen[8];
    int last;
    mv_playlist_init(&pl, 12345);
    mv_playlist_reset(&pl, 8, 3);
    mv_playlist_set_repeat(&pl, MEDIA_VIDEO_REPEAT_RANDOM);
    for (int cycle = 0; cycle < 4; cycle++) {
        memset(seen, 0, sizeof(seen));
        seen[pl.current] = 1;
        last = pl.current;
        for (int i = 0; i < 7; i++) {
            int n = mv_playlist_next(&pl, true);
            CHECK(n >= 0 && n < 8);
            CHECK(n != last);
            CHECK_EQ(seen[n], 0);
            seen[n] = 1;
            last = n;
        }
        for (int i = 0; i < 8; i++) CHECK_EQ(seen[i], 1);
        int n = mv_playlist_next(&pl, true);
        CHECK(n != last);
        mv_playlist_select(&pl, n);
    }
    mv_playlist_free(&pl);
}

static void test_random_history_and_select(void)
{
    mv_playlist_t pl;
    mv_playlist_init(&pl, 99);
    mv_playlist_reset(&pl, 6, 0);
    mv_playlist_set_repeat(&pl, MEDIA_VIDEO_REPEAT_RANDOM);
    int a = mv_playlist_next(&pl, true);
    int b = mv_playlist_next(&pl, true);
    int c = mv_playlist_next(&pl, true);
    CHECK_EQ(mv_playlist_prev(&pl), b);
    CHECK_EQ(mv_playlist_prev(&pl), a);
    CHECK_EQ(mv_playlist_prev(&pl), 0);
    CHECK(c != b);
    mv_playlist_select(&pl, 4);
    CHECK_EQ(pl.current, 4);
    for (int i = 0; i < 5; i++) CHECK(mv_playlist_next(&pl, true) != pl.current + 100);
    mv_playlist_select(&pl, 99);
    CHECK(pl.current >= 0 && pl.current < 6);
    mv_playlist_free(&pl);
}

static void test_reset_clamps(void)
{
    mv_playlist_t pl;
    mv_playlist_init(&pl, 5);
    mv_playlist_reset(&pl, 10, 9);
    CHECK_EQ(pl.current, 9);
    mv_playlist_reset(&pl, 3, 9);
    CHECK_EQ(pl.current, -1);
    CHECK_EQ(mv_playlist_next(&pl, false), 0);
    mv_playlist_free(&pl);
}

int main(void)
{
    test_empty_and_single();
    test_queue();
    test_repeat_one();
    test_random_cycle();
    test_random_history_and_select();
    test_reset_clamps();
    REPORT();
}
