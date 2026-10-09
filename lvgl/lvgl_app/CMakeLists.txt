# =====================================================================
#  lvgl_app — UI 静态库（迁移自 lvgl_home/lvgl_app）
#
#  保留：ui.c 装配 + videofocusmanager/audiofocusmanager 导航与焦点框架
#        + Home 屏 + components/fonts/images + audio_settings
#  HCN_APP_BT（顶层开关）：+ ui_Bluetooth 屏 + bt_focus_adapter 焦点桥
#        （适配层本体在 application/adapters/bt，见顶层 CMakeLists）
#  未迁：androidauto/rvc 适配层、atcMusic/atcPicture/atcVideo 媒体源、
#        atcpicture_decoder 子进程、WiFi 设置页（后续按需迁入）
#  full 模式追加：MVVM（emitter + dashboard_model + dashboard_vm，纯 C）
#                 + dashboard_view（lvgl View，订阅 vm emitter）
#
#  ⚠ buildroot local 站点包把 application/ 整树 rsync 到 out/build/ac83xx/
#    <pkg>/ 构建，SITE 之外的外部路径一律经 CACHE 变量注入：
#    hcn-application.mk 传 -DHCN_APP_APPSRC / -DHCN_APP_SETTINGS_INC 等
#    （绝对路径指回源码树）；默认值仅适配源码树内直接 cmake 的场景。
#    注意：HCN_APP_APPSRC 默认相对路径按新层级（lvgl/lvgl_app → ../../src
#    = application/src，src 在 SITE 内，拷贝树中同样成立）。
# =====================================================================

# hcn application 源码根（提供 "MVVM/..." 头前缀与 MVVM 源码）
set(HCN_APP_APPSRC "${CMAKE_CURRENT_SOURCE_DIR}/../../src" CACHE PATH
    "hcn application src dir (MVVM), injected by hcn-application.mk for buildroot builds")
# libsettings_atc：audio_settings.c 依赖 AtcAudioSettings.h（ioctl 契约）
set(HCN_APP_SETTINGS_INC "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../packages/graphics/libsettings_atc/include" CACHE PATH
    "libsettings_atc include dir, injected by hcn-application.mk for buildroot builds")

SET(SOURCES
    ui.c

    screens/ui_Home.c

    frameworks/app_common.c
    frameworks/audiofocusmanager.c
    frameworks/audio_settings.c
    frameworks/videofocusmanager.c

    components/ui_comp.c
    components/ui_comp_hook.c
    components/ui_comp_appitem.c

    ui_helpers.c

    fonts/ui_font_chinese_16.c

    images/ui_img_carplaysettings_png.c
    images/ui_img_carplayapp_png.c
    images/ui_img_androidautosettings_png.c
    images/ui_img_androidautoapp_png.c
    images/ui_img_video_png.c
    images/ui_img_rvc_car_png.c
    images/ui_img_music_png.c
    images/ui_img_picture_png.c
    images/ui_img_setting_png.c
    images/ui_img_btcall_png.c
    )

# 蓝牙屏 + 焦点桥（HCN_APP_BT 顶层开关，cache 变量在父作用域声明）：
# 适配层本体在 application/adapters/bt，bt include 路径由顶层 CMakeLists
# 统一注入 lvgl_app（ui_Bluetooth.c / bt_focus_adapter.c / ui_Home.c 均引用）
if(HCN_APP_BT)
    list(APPEND SOURCES
        screens/ui_Bluetooth.c
        frameworks/bt_focus_adapter.c)
endif()

add_library(lvgl_app STATIC ${SOURCES})

target_include_directories(lvgl_app PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${HCN_APP_SETTINGS_INC}
    )

if(HCN_APP_MODE STREQUAL "full")
    # MVVM（UI 无关层，与 AWTK View 共用）+ lvgl View
    target_sources(lvgl_app PRIVATE
        ${HCN_APP_APPSRC}/MVVM/core/emitter.c
        ${HCN_APP_APPSRC}/MVVM/model/dashboard_model.c
        ${HCN_APP_APPSRC}/MVVM/viewModel/dashboard_vm.c
        screens/dashboard_view.c
        )
    # "MVVM/..." 头前缀（vehicle_services.c 同一契约）
    target_include_directories(lvgl_app PUBLIC ${HCN_APP_APPSRC})
endif()

set(CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE} -Os")
set(CMAKE_C_FLAGS_MINSIZEREL "${CMAKE_C_FLAGS_MINSIZEREL} -Os")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -ffunction-sections -fdata-sections")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections")

target_link_libraries(lvgl_app
    lvgl
    settings_atc
    pthread
    )

install(TARGETS lvgl_app ARCHIVE DESTINATION lib)
