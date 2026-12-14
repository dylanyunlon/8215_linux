
/**
 * @file main
 *
 * HCN LVGL application entry.
 *   - display: LVGL + GLFW/EGL texture
 *   - full mode: vs_init -> dashboard_bridge -> hcn_ui_boot -> main loop
 *   - demo mode: LVGL UI only
 */

/*********************
 *      INCLUDES
 *********************/
#define _DEFAULT_SOURCE /* needed for usleep() */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <syslog.h>
#include "lvgl/lvgl.h"
#include "ui.h"
#include <events/vs_events.h>
#include "lvgl_app/frameworks/audio_settings.h"
#include "lvgl_app/frameworks/bootproflog.h"
#include <lvgl/src/drivers/evdev/lv_evdev.h>
#include "lvgl_app/frameworks/hcn_theme_capture.h"
#if LV_USE_DRAW_OPENGLES && LV_USE_OPENGLES
#include <lvgl/src/drivers/glfw/lv_opengles_texture.h>
#include <GLES2/gl2.h>
#endif

#ifdef HCN_APP_FULL
/* full 模式：vehicle_services C 门面 + MVVM ViewModel（UI↔中间件数据交互层） */
#include "vehicle_services.h"
#include "MVVM/viewModel/dashboard_vm.h"
#include "lvgl_app/frameworks/dashboard_bridge.h"
#endif

/* 蓝牙适配层（HCN_APP_HAVE_BT 由顶层 CMake HCN_APP_BT 开关注入）：
 * SDK 来源事件唤醒 UI 线程后消费队列和同步焦点。 */
#include <media/vs_media.h>
#ifdef HCN_APP_HAVE_BT
#include <bluetooth/vs_bt.h>
#include "port/bt_focus_adapter.h"
#endif

/* CarPlay 复合适配层（LVGL_BUILD_CARPLAY 由顶层 CMake HCN_APP_CARPLAY 注入） */
#ifdef LVGL_BUILD_CARPLAY
#include "carplayapp_if.h"
#endif

#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>

/**********************
 *  STATIC PROTOTYPES
 **********************/
static void hcn_app_log_print(lv_log_level_t level, const char *buf);

/**********************
 *  VARIABLES
 **********************/
static lv_display_t *s_display = NULL;
static lv_display_rotation_t s_rotation = LV_DISPLAY_ROTATION_90;
extern lv_img_dsc_t mouse_cursor_icon;

static void hcn_app_log_print(lv_log_level_t level, const char *buf)
{
    (void)level;

    if (buf != NULL) {
        syslog(LOG_INFO, "%s", buf);
    }
}

#if LV_USE_DRAW_OPENGLES && LV_USE_OPENGLES
static lv_draw_buf_t *hcn_app_capture_gl_frame(lv_display_t *display)
{
    GLuint texture = lv_opengles_texture_get_texture_id(display);
    GLuint framebuffer = 0;
    GLint previous_framebuffer;
    GLint previous_pack_alignment;
    int32_t width = lv_display_get_horizontal_resolution(display);
    int32_t height = lv_display_get_vertical_resolution(display);
    lv_draw_buf_t *buffer;
    GLenum error;

    if (texture == 0 || width <= 0 || height <= 0)
        return NULL;
    buffer = lv_draw_buf_create(width, height, LV_COLOR_FORMAT_ARGB8888, (uint32_t)width * 4u);
    if (buffer == NULL)
        return NULL;

    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous_framebuffer);
    glGetIntegerv(GL_PACK_ALIGNMENT, &previous_pack_alignment);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, buffer->data);
        error = glGetError();
    } else {
        error = GL_INVALID_FRAMEBUFFER_OPERATION;
    }
    glPixelStorei(GL_PACK_ALIGNMENT, previous_pack_alignment);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)previous_framebuffer);
    glDeleteFramebuffers(1, &framebuffer);
    if (error != GL_NO_ERROR) {
        fprintf(stderr, "[theme] GL frame capture failed: 0x%x\n", (unsigned int)error);
        lv_draw_buf_destroy(buffer);
        return NULL;
    }

    for (int32_t row = 0; row < (height + 1) / 2; ++row) {
        uint8_t *top = buffer->data + row * buffer->header.stride;
        uint8_t *bottom = buffer->data + (height - 1 - row) * buffer->header.stride;
        for (int32_t column = 0; column < width; ++column) {
            uint8_t red = top[0];
            uint8_t green = top[1];
            uint8_t blue = top[2];
            top[0] = bottom[2];
            top[1] = bottom[1];
            top[2] = bottom[0];
            top[3] = 0xff;
            bottom[0] = blue;
            bottom[1] = green;
            bottom[2] = red;
            bottom[3] = 0xff;
            top += 4;
            bottom += 4;
        }
    }
    return buffer;
}
#endif

static void hcn_app_set_mouse_cursor(lv_indev_t *indev)
{
    if (indev == NULL) {
        return;
    }

    lv_obj_t *cursor_obj = lv_image_create(lv_layer_top());
    lv_image_set_src(cursor_obj, &mouse_cursor_icon);
    lv_indev_set_cursor(indev, cursor_obj);
}

static void hcn_app_evdev_discovered(lv_indev_t *indev, lv_evdev_type_t type, void *user_data)
{
    LV_UNUSED(user_data);

    if (indev == NULL) {
        return;
    }

    if (s_display != NULL) {
        lv_indev_set_display(indev, s_display);
        lv_evdev_set_rotation(indev, s_rotation);
    }

    if (type == LV_EVDEV_TYPE_REL) {
        syslog(LOG_INFO, "[hcn-app] mouse device discovered");
        hcn_app_set_mouse_cursor(indev);
    } else if (type == LV_EVDEV_TYPE_ABS) {
        syslog(LOG_INFO, "[hcn-app] touch device discovered");
    }
}

static void getScreenSize(int *x, int *y)
{

    int fb = open("/dev/fb0", O_RDONLY);
    if (fb < 0) {
        syslog(LOG_INFO, "[hcn-app] fb = open(/dev/fb0, O_RDONLY) failed");
        return;
    }
    struct fb_var_screeninfo vinfo;
    if (ioctl(fb, FBIOGET_VSCREENINFO, &vinfo) < 0) {
        syslog(LOG_INFO, "[hcn-app] ioctl(fb, FBIOGET_VSCREENINFO, &vinfo) failed");
        close(fb);
        return;
    }

    syslog(LOG_INFO, "[hcn-app] getScreenSize Resolution width = %u  height = %u ", vinfo.xres,
           vinfo.yres);
    syslog(LOG_INFO, "[hcn-app] getScreenSize Virtual Resolution width = %u  height = %u ",
           vinfo.xres_virtual, vinfo.yres_virtual);
    *x = vinfo.xres;
    *y = vinfo.yres;

    close(fb);
}

/** 恢复旧 DSP 配置，避免底层调用延迟阻塞 LVGL 和事件派发。 */
static void *restore_legacy_audio_settings(void *context)
{
    (void)context;
    audio_settings_init();
    writeBootProf("audio_settings_init done");
    return NULL;
}

int main(int argc, char **argv)
{
    (void)argc; /*Unused*/
    (void)argv; /*Unused*/

    /*Initialize LVGL*/
    writeBootProf("hcn_application main enter");
    openlog("hcn_application", LOG_PID, LOG_USER);
    writeBootProf("hcn_application before lv_init");
    lv_init();
    lv_log_register_print_cb(hcn_app_log_print);

#if 1
    writeBootProf("hcn_application before lv_glfw_window_create");
    /* create a window and initialize OpenGL */

    int width = 0;
    int height = 0;
    getScreenSize(&width, &height);

    const char *rotation = getenv("HCN_DISPLAY_ROTATION");
    if (rotation != NULL && rotation[0] != '\0') {
        if (strcmp(rotation, "90") == 0)
            s_rotation = LV_DISPLAY_ROTATION_90;
        else if (strcmp(rotation, "180") == 0)
            s_rotation = LV_DISPLAY_ROTATION_180;
        else if (strcmp(rotation, "270") == 0)
            s_rotation = LV_DISPLAY_ROTATION_270;
        else if (strcmp(rotation, "0") == 0)
            s_rotation = LV_DISPLAY_ROTATION_0;
        else {
            fprintf(stderr, "[display] invalid HCN_DISPLAY_ROTATION=%s, using 90\n", rotation);
        }
    }
    bool swap_size = s_rotation == LV_DISPLAY_ROTATION_90 || s_rotation == LV_DISPLAY_ROTATION_270;
    int logical_width = swap_size ? height : width;
    int logical_height = swap_size ? width : height;
    fprintf(stderr, "[display] physical=%dx%d logical=%dx%d rotation=%d\n", width, height,
            logical_width, logical_height, (int)s_rotation * 90);
    lv_glfw_window_t *window = lv_glfw_window_create(width, height, false);

    /* create a display that flushes to a texture */
    lv_display_t *texture = lv_opengles_texture_create(logical_width, logical_height);
    lv_display_set_default(texture);
#if LV_USE_DRAW_OPENGLES && LV_USE_OPENGLES
    hcn_theme_capture_set_backend(hcn_app_capture_gl_frame);
#endif
    s_display = texture;

    /* add the texture to the window */
    unsigned int texture_id = lv_opengles_texture_get_texture_id(texture);
    lv_glfw_texture_t *window_texture =
        lv_glfw_window_add_texture(window, texture_id, width, height);
    lv_glfw_texture_set_rotation(window_texture, s_rotation);

    writeBootProf("hcn_application before lv_glfw_texture_get_mouse_indev");
    /* get the mouse indev of the window texture */
    lv_indev_t *mouse = lv_glfw_texture_get_mouse_indev(window_texture);
    if (mouse != NULL) {
        lv_indev_set_display(mouse, s_display);
        hcn_app_set_mouse_cursor(mouse);
    }
#else
    lv_display_t *display = lv_linux_fbdev_create();
    lv_linux_fbdev_set_file(display, "/dev/fb0");
    s_display = display;
#endif

#ifdef HCN_APP_FULL
    /* 启动数据通路：vs_init 引导中间件并注册 vehicle_param 回调；
   * dashboard_bridge 订阅 vs_signal_e，由主循环把变更写回 dashboard_model。
   * 置于 hcn_ui_boot 之前，保证 UI 首帧即有初始快照（vs_init 幂等）。 */
    writeBootProf("hcn_application before vs_init");
    if (vs_init() != 0) {
        syslog(LOG_ERR, "[hcn-app] vehicle services init failed, continue in UI-only mode");
    } else if (dashboard_bridge_init() != 0) {
        syslog(LOG_ERR, "[hcn-app] dashboard bridge init failed");
    }
#endif

    writeBootProf("hcn_application before ui_boot");

    if (hcn_ui_boot() != 0) {
        syslog(LOG_ERR, "[hcn-app] UI boot failed");
    }
    lv_evdev_discovery_start(hcn_app_evdev_discovered, NULL);

    writeBootProf("hcn_application done");
    lv_refr_now(NULL);
    pthread_t audio_settings_thread;
    const int audio_settings_result =
        pthread_create(&audio_settings_thread, NULL, restore_legacy_audio_settings, NULL);
    if (audio_settings_result == 0) {
        pthread_detach(audio_settings_thread);
    } else {
        syslog(LOG_ERR, "[hcn-app] audio settings thread failed: %d", audio_settings_result);
        restore_legacy_audio_settings(NULL);
    }

    fprintf(stderr, "[main] enter ui loop\n");
    while (1) {
        (void)vs_events_dispatch();
        uint32_t delay_ms = lv_timer_handler();
        vs_events_wait(delay_ms);
    }

    hcn_ui_shutdown();
#ifdef HCN_APP_FULL
    dashboard_bridge_deinit();
    vs_deinit();
#endif
    closelog();

    return 0;
}
