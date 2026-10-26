# =====================================================================
#  hcn_application — HCN 应用根
#
#  目录结构：
#   lvgl/        UI 模块（main.c + lvgl_app：装配/屏/框架/资源）
#   adapters/    应用侧设备互联适配层（非 UI、非中间件）
#     bt/        蓝牙适配层（SDK/桩双后端）
#     carplay/   CarPlay 复合适配层（适配核 + 专用屏）
#   src/         MVVM 共用层（dashboard_model/emitter/...）
#
#  buildroot local site 包 SITE 覆盖整个 application/，确保 adapters/ 被
#  rsync 到构建目录。
#
#  开关（唯一真相源 = hcn_app_config.cmake）：
#   HCN_APP_MODE     demo|full（full = + vehicle_services + lib_mw + MVVM）
#   HCN_APP_BT       蓝牙适配层（adapters/bt + ui_Bluetooth + bt_focus_adapter）
#   HCN_APP_BT_USE_SDK  蓝牙后端用厂商 SDK（默认桩；需 blueclient/common 入图）
#   HCN_APP_CARPLAY  CarPlay 适配层（需 carlink 系库入图，mk 跟随配置加依赖）
#
#  构建入口：buildroot cmake 包 hcn-application
#    make DEVICE=ac83xx VARIANT=userdebug hcn_application-rebuild
# =====================================================================
cmake_minimum_required(VERSION 3.8.2)
project(hcn_application C CXX)

# 模块本地配置（HCN_APP_CFG_*）：唯一真相源；改后须 dirclean 重配
include(${CMAKE_CURRENT_SOURCE_DIR}/hcn_app_config.cmake)

# HCN_APP_MODE 是字符串，不能用 option()：option 只按 BOOL 解释，
# 会把 "full" 归一化成 OFF。这里强制从唯一真相源同步，避免 CMakeCache 残留。
set(HCN_APP_MODE "${HCN_APP_CFG_MODE}" CACHE STRING "demo|full" FORCE)
if(NOT HCN_APP_MODE MATCHES "^(demo|full)$")
    message(FATAL_ERROR "HCN_APP_MODE must be 'demo' or 'full', got '${HCN_APP_MODE}'")
endif()

option(HCN_APP_BT "Enable bluetooth adapter (adapters/bt + ui_Bluetooth + focus bridge)" "${HCN_APP_CFG_BT}")
option(HCN_APP_BT_USE_SDK "Bluetooth adapter vendor SDK backend (else pure C stub)" "${HCN_APP_CFG_BT_USE_SDK}")
option(HCN_APP_CARPLAY "Enable CarPlay composite adapter (needs carlink libs in image)" "${HCN_APP_CFG_CARPLAY}")

# Set C standard
set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

message(STATUS "HCN_APP_MODE=${HCN_APP_MODE}")
message(STATUS "HCN_APP_BT=${HCN_APP_BT} (use_sdk=${HCN_APP_BT_USE_SDK})")
message(STATUS "HCN_APP_CARPLAY=${HCN_APP_CARPLAY}")
message(STATUS "AC83XX_BOOT_DEVICE=${AC83XX_BOOT_DEVICE}")

set(HCN_APPLICATION_VS_INC "${PROJECT_SOURCE_DIR}/../vehicle_services" CACHE PATH
    "vehicle_services public header directory")
set(HCN_APPLICATION_VS_LIB "${PROJECT_SOURCE_DIR}/../vehicle_services/libvehicle_services.a" CACHE FILEPATH
    "vehicle_services static library")

# 中间件静态库目录：buildroot 传 -DHCN_APPLICATION_MW_LIB=$(STAGING_DIR)/usr/lib；
# 源码树内默认 hcn/middleware。链接时直接用绝对路径，不依赖 -L 搜索顺序。
set(HCN_APPLICATION_MW_LIB "${PROJECT_SOURCE_DIR}/../middleware" CACHE PATH
    "lib_mw.a / lib_mw_vendor_hal.a 所在目录")

add_subdirectory(lvgl/lvgl_app)

# ---- 蓝牙适配层（adapters/bt + ui_Bluetooth + bt_focus_adapter） ----
if(HCN_APP_BT)
    # 透传后端选择给 bt/CMakeLists 的 LVGL_BT_USE_SDK/LINK_SDK_LIBS（cache
    # 选项，FORCE 覆盖其默认 ON —— hcn 默认桩后端，UI 可无 SDK 独立开发）
    set(LVGL_BT_USE_SDK "${HCN_APP_BT_USE_SDK}" CACHE BOOL
        "lvgl_bt backend: vendor SDK" FORCE)
    set(LVGL_BT_LINK_SDK_LIBS "${HCN_APP_BT_USE_SDK}" CACHE BOOL
        "lvgl_bt link vendor SDK libraries" FORCE)
    add_subdirectory(adapters/bt)
    # ui_Home.c/ui.c 中 HCN_APP_HAVE_BT 守卫段的编译开关（PUBLIC：可执行
    # 目标及依赖方均可见）
    target_compile_definitions(lvgl_app PUBLIC HCN_APP_HAVE_BT)
endif()

# ---- CarPlay 适配层（复合适配层：适配核 + 专用屏，保持原模块边界） ----
if(HCN_APP_CARPLAY)
    add_subdirectory(adapters/carplay)
    # ui_Home.c/ui.c/bt_focus_adapter.c 中 LVGL_BUILD_CARPLAY 守卫段
    target_compile_definitions(lvgl_app PUBLIC LVGL_BUILD_CARPLAY)
endif()

set(CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE} -Os")
set(CMAKE_C_FLAGS_MINSIZEREL "${CMAKE_C_FLAGS_MINSIZEREL} -Os")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -ffunction-sections -fdata-sections")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-s")

target_include_directories(lvgl_app PUBLIC ${PROJECT_SOURCE_DIR}/lvgl/lvgl_app)
target_compile_definitions(lvgl_app PUBLIC
        LV_CONF_INCLUDE_SIMPLE
        LV_FONT_SOURCE_HAN_SANS_SC_16_CJK=1)

if(HCN_APP_MODE STREQUAL "full")
    target_compile_definitions(lvgl_app PUBLIC HCN_APP_FULL)
endif()

if(TARGET lvgl)
    target_compile_definitions(lvgl PUBLIC
            LV_CONF_INCLUDE_SIMPLE
            LV_FONT_SOURCE_HAN_SANS_SC_16_CJK=1)
    target_include_directories(lvgl PUBLIC ${PROJECT_SOURCE_DIR})
endif()

# application/src（MVVM "MVVM/..." 头前缀）：默认适配源码树内构建
# （src 在 SITE 内，buildroot 拷贝树中相对路径同样成立）；
# hcn-application.mk 仍注入绝对路径以双保险
set(HCN_APP_APPSRC "${PROJECT_SOURCE_DIR}/src" CACHE PATH
    "hcn application src dir (MVVM), injected by hcn-application.mk for buildroot builds")

target_include_directories(lvgl_app PUBLIC ${HCN_APP_APPSRC})

# 蓝牙适配层 include（ui_Bluetooth.c / bt_focus_adapter.c / ui_Home.c 守卫段）
if(HCN_APP_BT)
    target_include_directories(lvgl_app PUBLIC
        ${PROJECT_SOURCE_DIR}/adapters/bt/include)
endif()
# CarPlay 适配层 include（ui_Home.c / ui.c 守卫段的 carplayapp_*.h）
if(HCN_APP_CARPLAY)
    target_include_directories(lvgl_app PUBLIC
        ${PROJECT_SOURCE_DIR}/adapters/carplay/include)
endif()

add_executable(hcn_application
        ${PROJECT_SOURCE_DIR}/lvgl/main.c
        ${PROJECT_SOURCE_DIR}/lvgl/mouse_cursor_icon.c)

target_compile_definitions(hcn_application PRIVATE LV_CONF_INCLUDE_SIMPLE)
target_include_directories(hcn_application PRIVATE ${HCN_APP_APPSRC})
if(HCN_APP_BT)
    target_include_directories(hcn_application PRIVATE
        ${PROJECT_SOURCE_DIR}/adapters/bt/include)
endif()

if(HCN_APP_MODE STREQUAL "full")
    target_compile_definitions(hcn_application PRIVATE HCN_APP_FULL)
endif()

# jpeg/png/image：liblvgl.a 自带解码器依赖（lv_libjpeg_turbo/lv_libpng/lv_atcimage
# 的 imgdec_*），与 cluster/lvgl_demo 链接清单一致 —— 不只是媒体应用需要
target_link_libraries(hcn_application
    lvgl lvgl_app
    m pthread glfw GLESv2 EGL settings_atc
    jpeg png image)

if(HCN_APP_MODE STREQUAL "full")
    # vehicle_services -> lib_mw.a -> lib_mw_vendor_hal.a。
    # 顺序即链接顺序：静态库单遍扫描，C++ HAL 之后接 directrender 系库。
    if(NOT EXISTS "${HCN_APPLICATION_VS_INC}/vehicle_services.h")
        message(FATAL_ERROR "vehicle_services.h not found in ${HCN_APPLICATION_VS_INC}")
    endif()
    if(NOT EXISTS "${HCN_APPLICATION_VS_LIB}")
        message(FATAL_ERROR "libvehicle_services.a not found at ${HCN_APPLICATION_VS_LIB}")
    endif()
    foreach(_mw lib_mw.a lib_mw_vendor_hal.a)
        if(NOT EXISTS "${HCN_APPLICATION_MW_LIB}/${_mw}")
            message(FATAL_ERROR
                "${_mw} not found in ${HCN_APPLICATION_MW_LIB}（buildroot 需传 -DHCN_APPLICATION_MW_LIB=$(STAGING_DIR)/usr/lib）")
        endif()
    endforeach()
    add_library(vehicle_services STATIC IMPORTED GLOBAL)
    set_target_properties(vehicle_services PROPERTIES
        IMPORTED_LOCATION "${HCN_APPLICATION_VS_LIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${HCN_APPLICATION_VS_INC}")

    # 用绝对路径而不是 -l:lib_mw.a：不依赖 -L 搜索顺序，也避开 -lmw 命名坑。
    target_link_libraries(hcn_application
        vehicle_services
        "${HCN_APPLICATION_MW_LIB}/lib_mw.a"
        "${HCN_APPLICATION_MW_LIB}/lib_mw_vendor_hal.a"
        directrender surface_atc osal rt)
endif()

# 蓝牙：lvgl_bt 静态库 + policyaux（bt_focus_adapter 的 send_policy_event）。
# SDK 后端的 .so（bluetoothclient/bluetoothcommon/universal_utils/tinyxml2/
# sqlite3/dl）由 adapters/bt/CMakeLists 在 lvgl_bt 目标上 PUBLIC 自链。
if(HCN_APP_BT)
    target_link_libraries(hcn_application lvgl_bt policyaux)
endif()

# CarPlay：lvgl_carplay 静态库（carplayclient/accessoryinfo/surface_atc/
# carlinkutils/protobuf-lite/audiopolicy/policyaux 由其 CMakeLists 自链）
if(HCN_APP_CARPLAY)
    target_link_libraries(hcn_application lvgl_carplay)
endif()

# 输出固定到 <build>/bin：避免可执行文件名与构建目录中的同名目录冲突
# （ld 报 "cannot open output file hcn_application: Is a directory"）。
set_target_properties(hcn_application PROPERTIES
    LINKER_LANGUAGE CXX
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
install(TARGETS hcn_application DESTINATION bin)
install(PROGRAMS  ${PROJECT_SOURCE_DIR}/lvgl/S01hcn_application DESTINATION /etc/init.d/)
