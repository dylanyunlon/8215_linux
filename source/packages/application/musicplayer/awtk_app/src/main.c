/**
 * @file main.c
 * @brief AWTK Music Player application entry point.
 *
 * Initialization sequence:
 *   1. tk_init()       — AWTK framework
 *   2. music_app_init() — backend (player, USB monitor, scanner)
 *   3. music_ui_create() — create UI widgets
 *   4. tk_run()         — enter main loop
 *
 * Reference: source/packages/cluster/awtk/awtk_start.sh
 *            source/packages/cluster/cluster_app/src/main.cpp
 *
 * Copyright (C) AutoChips Inc. All rights reserved.
 */

#include "awtk.h"
#include "music_app.h"
#include "music_ui.h"

#include <stdio.h>
#include <signal.h>

#define APP_NAME   "MusicPlayer"
#define APP_WIDTH  1024
#define APP_HEIGHT 600

static volatile bool s_running = true;

static void signal_handler(int sig) {
    (void)sig;
    printf("[main] Signal %d received, shutting down...\n", sig);
    s_running = false;
    tk_quit();
}

static ret_t application_init(void) {
    printf("[main] application_init\n");

    widget_t* win = window_create(NULL, 0, 0, APP_WIDTH, APP_HEIGHT);
    widget_set_style_str(win, "bg_color", "#1a1a2e");

    int ret = music_app_init(music_ui_on_app_event);
    if (ret != 0) {
        printf("[main] WARNING: music_app_init failed (ret=%d), UI only mode\n", ret);
    }

    music_ui_create(win);

    return RET_OK;
}

static ret_t application_exit(void) {
    printf("[main] application_exit\n");

    music_ui_destroy();
    music_app_deinit();

    return RET_OK;
}


#ifdef AWTK_LINUX_FB

#include "main_loop_linux.h"

ret_t assets_init(void) {
    assets_manager_t* am = assets_manager();
    assets_manager_set_theme(am, "default");
    assets_manager_preload(am, ASSET_TYPE_STYLE, "default");
    assets_manager_preload(am, ASSET_TYPE_FONT, "default");
    tk_init_assets();
    return RET_OK;
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    signal(SIGCHLD, SIG_IGN);

    printf("=== %s (AWTK Linux-FB) ===\n", APP_NAME);

    tk_init(APP_WIDTH, APP_HEIGHT, APP_MOBILE, APP_NAME, NULL);

    assets_init();

    application_init();

    tk_run();

    application_exit();

    printf("=== %s exited ===\n", APP_NAME);
    return 0;
}

#else

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;

    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    printf("=== %s (AWTK Desktop Sim) ===\n", APP_NAME);

    tk_init(APP_WIDTH, APP_HEIGHT, APP_MOBILE, APP_NAME, NULL);

    application_init();

    tk_run();

    application_exit();

    printf("=== %s exited ===\n", APP_NAME);
    return 0;
}

#endif
