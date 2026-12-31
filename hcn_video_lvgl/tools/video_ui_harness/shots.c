#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "fake_video_app.h"
#include "lvgl.h"
#include "lvgl/src/misc/lv_text_private.h"
#include "ui_Video.h"
#include "ui_Video_style.h"

#define W 1024
#define H 600

static uint32_t fb[W * H];
static uint8_t buf[W * H * 4];
static int g_checks;
static int g_back_calls;
static int ptr_x, ptr_y, ptr_down;

#define CHECK(c) do { g_checks++; if (!(c)) { printf("CHECK FAILED %s:%d  %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    int32_t w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; y++) memcpy(&fb[y * W + a->x1], px + (y - a->y1) * w * 4, (size_t)w * 4);
    lv_display_flush_ready(d);
}

static void ptr_read(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    d->point.x = ptr_x;
    d->point.y = ptr_y;
    d->state = ptr_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void run(int ms)
{
    for (int t = 0; t < ms; t += 20) {
        lv_tick_inc(20);
        lv_timer_handler();
    }
}

static void tap(int x, int y)
{
    ptr_x = x;
    ptr_y = y;
    ptr_down = 1;
    run(60);
    ptr_down = 0;
    run(60);
}

static void save(const char *name)
{
    char p[128];
    FILE *f;
    snprintf(p, sizeof p, "shots/%s.ppm", name);
    f = fopen(p, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint32_t v = fb[i];
        int a = (v >> 24) & 255;
        int x = i % W, y = i / W;
        int chk = (((x / 16) + (y / 16)) & 1) ? 0xFF00FF : 0x550055;
        int r = ((v >> 16) & 255) * a / 255 + ((chk >> 16) & 255) * (255 - a) / 255;
        int g = ((v >> 8) & 255) * a / 255 + ((chk >> 8) & 255) * (255 - a) / 255;
        int b = (v & 255) * a / 255 + (chk & 255) * (255 - a) / 255;
        unsigned char c[3] = {(unsigned char)r, (unsigned char)g, (unsigned char)b};
        fwrite(c, 1, 3, f);
    }
    fclose(f);
    printf("shot %s\n", name);
}

static lv_obj_t *find_label(lv_obj_t *root, const char *text, bool prefix)
{
    if (lv_obj_check_type(root, &lv_label_class) && !lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN)) {
        const char *t = lv_label_get_text(root);
        if (t && (prefix ? strncmp(t, text, strlen(text)) == 0 : strcmp(t, text) == 0)) return root;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++) {
        lv_obj_t *c = lv_obj_get_child(root, i);
        lv_obj_t *r;
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        r = find_label(c, text, prefix);
        if (r) return r;
    }
    return NULL;
}

static void tap_label(lv_obj_t *scr, const char *text, bool prefix)
{
    lv_obj_t *l = find_label(scr, text, prefix);
    lv_area_t a;
    CHECK(l != NULL);
    lv_obj_get_coords(l, &a);
    tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
}

static uint32_t px(int x, int y) { return fb[y * W + x]; }

static int visible_rows(lv_obj_t *list)
{
    int n = 0;
    for (uint32_t i = 0; i < lv_obj_get_child_count(list); i++) n++;
    return n;
}

static void back_cb(void) { g_back_calls++; }

static void test_glyphs(void)
{
    int n = 0;
    const char *const *s = ui_Video_strings(&n);
    for (int i = 0; i < n; i++) CHECK(ui_Video_missing_glyphs(s[i]) == 0);
    CHECK(ui_Video_missing_glyphs("电影 第一季 Season 2") == 0);
}

int main(void)
{
    lv_obj_t *scr = NULL;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (system("mkdir -p shots")) return 1;
    lv_init();
    lv_display_t *d = lv_display_create(W, H);
    lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(d, flush_cb);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_ARGB8888);
    lv_theme_t *th = lv_theme_default_init(d, lv_palette_main(LV_PALETTE_BLUE), lv_palette_main(LV_PALETTE_RED), false, LV_FONT_DEFAULT);
    lv_display_set_theme(d, th);
    {
        lv_indev_t *ptr = lv_indev_create();
        lv_indev_set_type(ptr, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(ptr, ptr_read);
        lv_indev_set_display(ptr, d);
    }

    fake_video_reset();
    ui_Video_set_back_callback(back_cb);
    ui_Video_set_scan_root("/media/ext_sdcard2");
    ui_Video_screen_init(&scr);
    lv_screen_load(scr);
    test_glyphs();
    fake_video_snap()->scanning = true;
    ui_Video_on_enter();
    run(300);
    CHECK(fake_video()->selected);
    CHECK(strcmp(fake_video()->scan_root, "/media/ext_sdcard2") == 0);
    CHECK(fake_video()->window[2] == 1024 && fake_video()->window[3] == 600);
    CHECK(fake_video()->sink_calls == 1);
    CHECK(fake_video()->rescans == 0);
    CHECK(find_label(scr, "正在扫描视频…", false) != NULL);
    save("01_scanning");

    fake_video_snap()->scanning = false;
    run(200);
    CHECK(find_label(scr, "未检测到视频文件", false) != NULL);
    save("02_empty");

    fake_video_set_items(14, 5);
    run(300);
    CHECK(find_label(scr, "未检测到视频文件", false) == NULL);
    CHECK(find_label(scr, "文件夹1", false) != NULL);
    CHECK(find_label(scr, "电影 1 第一季", false) != NULL);
    CHECK(find_label(scr, "14", false) != NULL);
    save("03_list");

    tap_label(scr, "电影 2 第一季", false);
    CHECK(fake_video()->play_index_calls == 1);
    CHECK(fake_video()->last_play_index == 1);
    run(200);
    CHECK(find_label(scr, "电影 2 第一季", false) != NULL);
    CHECK(find_label(scr, "SW", false) != NULL);
    CHECK(find_label(scr, "1:02:05", false) != NULL);
    CHECK(find_label(scr, LV_SYMBOL_PAUSE, false) != NULL);
    save("04_player_hole");
    printf("alpha=%u rgb=%06x\n", px(512, 250) >> 24, px(512, 250) & 0xffffff);
    CHECK((px(512, 250) >> 24) == 0);

    fake_video_push_frame(640, 360);
    run(120);
    CHECK((px(512, 300) >> 24) == 255);
    CHECK((px(512, 300) & 0xFFFFFF) != 0);
    CHECK((px(40, 150) >> 24) == 0);
    save("05_player_frame");

    fake_video_snap()->backend = 1;
    run(150);
    CHECK((px(512, 300) >> 24) == 0);
    fake_video_snap()->backend = 2;
    fake_video_push_frame(640, 360);
    run(120);
    CHECK((px(512, 300) >> 24) == 255);
    {
        char keep[MEDIA_VIDEO_PATH_MAX];
        snprintf(keep, sizeof(keep), "%s", fake_video_snap()->path);
        snprintf(fake_video_snap()->path, sizeof(fake_video_snap()->path), "%s", "/media/ext_sdcard2/next.mp4");
        run(150);
        CHECK((px(512, 300) >> 24) == 0);
        snprintf(fake_video_snap()->path, sizeof(fake_video_snap()->path), "%s", keep);
        run(150);
    }
    fake_video_push_frame(640, 360);
    run(120);
    CHECK((px(512, 300) >> 24) == 255);

    fake_video_snap()->reason = 11;
    fake_video_snap()->reason_seq++;
    run(250);
    CHECK(find_label(scr, "音频不支持，仅播放画面", false) != NULL);
    save("05b_toast_no_sound");
    run(3300);
    CHECK(find_label(scr, "音频不支持，仅播放画面", false) == NULL);
    fake_video_snap()->reason = 15;
    fake_video_snap()->reason_seq++;
    run(250);
    CHECK(find_label(scr, "该视频不支持拖动", false) != NULL);
    run(3300);
    fake_video_snap()->reason_seq++;
    run(250);
    CHECK(find_label(scr, "该视频不支持拖动", false) != NULL);
    run(3300);
    fake_video_snap()->reason = 18;
    fake_video_snap()->reason_seq++;
    run(250);
    CHECK(find_label(scr, "解码出错", false) == NULL);
    fake_video_snap()->reason = 0;
    if (find_label(scr, LV_SYMBOL_PAUSE, false) == NULL) {
        tap(512, 250);
        run(100);
    }

    tap_label(scr, LV_SYMBOL_PAUSE, false);
    CHECK(fake_video()->play_pause_calls == 1);
    run(200);
    CHECK(find_label(scr, LV_SYMBOL_PLAY, false) != NULL);
    tap_label(scr, LV_SYMBOL_NEXT, false);
    tap_label(scr, LV_SYMBOL_PREV, false);
    CHECK(fake_video()->next_calls == 1 && fake_video()->prev_calls == 1);
    tap_label(scr, "顺序", false);
    CHECK(fake_video()->repeat_calls == 1);
    run(200);
    CHECK(find_label(scr, "单曲", false) != NULL);
    tap_label(scr, "单曲", false);
    run(200);
    CHECK(find_label(scr, "随机", false) != NULL);
    save("06_player_paused_random");

    {
        lv_area_t a;
        lv_obj_t *sl = NULL;
        fake_video_snap()->state = MEDIA_VIDEO_STATE_PLAYING;
        run(200);
        for (uint32_t i = 0; i < lv_obj_get_child_count(scr) && !sl; i++) {
            lv_obj_t *pl = lv_obj_get_child(scr, i);
            for (uint32_t k = 0; k < lv_obj_get_child_count(pl) && !sl; k++) {
                lv_obj_t *bar = lv_obj_get_child(pl, k);
                for (uint32_t m = 0; m < lv_obj_get_child_count(bar); m++)
                    if (lv_obj_check_type(lv_obj_get_child(bar, m), &lv_slider_class)) sl = lv_obj_get_child(bar, m);
            }
        }
        CHECK(sl != NULL);
        lv_obj_get_coords(sl, &a);
        ptr_x = (a.x1 + a.x2) / 2;
        ptr_y = (a.y1 + a.y2) / 2;
        ptr_down = 1;
        run(100);
        ptr_down = 0;
        run(100);
        CHECK(fake_video()->seek_calls == 1);
        CHECK(fake_video()->last_seek > 1500000 && fake_video()->last_seek < 2200000);
    }

    fake_video_snap()->state = MEDIA_VIDEO_STATE_PLAYING;
    run(4500);
    CHECK(find_label(scr, LV_SYMBOL_PAUSE, false) == NULL);
    tap(512, 250);
    run(100);
    CHECK(find_label(scr, LV_SYMBOL_PAUSE, false) != NULL);

    fake_video_snap()->can_watch = false;
    run(250);
    CHECK(find_label(scr, "行车中，禁止观看视频", false) != NULL);
    CHECK(find_label(scr, "停车后可继续观看", false) != NULL);
    save("07_parking");
    fake_video_snap()->can_watch = true;
    run(250);
    CHECK(find_label(scr, "行车中，禁止观看视频", false) == NULL);

    fake_video_snap()->skipped = 1;
    run(250);
    CHECK(find_label(scr, "已跳过不支持的视频", false) != NULL);
    save("08_toast_skipped");
    run(3300);
    CHECK(find_label(scr, "已跳过不支持的视频", false) == NULL);

    fake_video_snap()->state = MEDIA_VIDEO_STATE_ERROR;
    fake_video_snap()->reason = 3;
    run(250);
    CHECK(find_label(scr, "分辨率过高，无法播放", false) != NULL);
    run(3300);

    fake_video_snap()->state = MEDIA_VIDEO_STATE_STOPPED;
    fake_video_snap()->path[0] = '\0';
    run(300);
    CHECK(find_label(scr, "电影 1 第一季", false) != NULL);
    CHECK((px(512, 300) >> 24) == 255);
    save("09_back_to_list_after_removal");

    tap_label(scr, "电影 3 第一季", false);
    run(200);
    tap_label(scr, LV_SYMBOL_LEFT, false);
    CHECK(fake_video()->stop_calls >= 1);
    run(200);
    CHECK(find_label(scr, "视频", false) != NULL);
    CHECK(g_back_calls == 0);
    tap_label(scr, LV_SYMBOL_LEFT, false);
    CHECK(g_back_calls == 1);

    fake_video_set_items(2000, 40);
    run(300);
    {
        lv_obj_t *list = NULL;
        int before;
        for (uint32_t i = 0; i < lv_obj_get_child_count(scr) && !list; i++) {
            lv_obj_t *c = lv_obj_get_child(scr, i);
            if (lv_obj_get_scroll_dir(c) == LV_DIR_VER && lv_obj_get_child_count(c) > 10) list = c;
        }
        CHECK(list != NULL);
        before = visible_rows(list);
        CHECK(before < 120);
        lv_obj_scroll_to_y(list, 100000, LV_ANIM_OFF);
        run(200);
        CHECK(visible_rows(list) > before);
    }

    ui_Video_on_leave();
    CHECK(!fake_video()->selected);
    ui_Video_screen_destroy();
    fake_video_snap()->count = 0;
    fake_video_snap()->scanning = false;
    scr = NULL;
    ui_Video_screen_init(&scr);
    lv_screen_load(scr);
    ui_Video_on_enter();
    run(100);
    CHECK(fake_video()->rescans == 1);
    ui_Video_screen_destroy();
    fake_video()->select_rc = -5;
    scr = NULL;
    ui_Video_screen_init(&scr);
    lv_screen_load(scr);
    ui_Video_on_enter();
    run(200);
    CHECK(find_label(scr, "视频服务未就绪", false) != NULL);
    ui_Video_screen_destroy();

    printf("%d checks, 0 failed\n", g_checks);
    return 0;
}
