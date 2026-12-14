set(HCN_UI_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
set(HCN_UI_PROJECT "ytd" CACHE STRING "UI resource project")
if(HCN_UI_PROJECT STREQUAL "ytd")
    add_compile_definitions(HCN_UI_PROJECT_YTD=1 HCN_BOOT_SKIP_BOOT_ANIM=1)
endif()
set(HCN_UI_TEMPLATE_DIR "${HCN_UI_DIR}/ui_template")
set(HCN_APP_SETTINGS_INC "${PROJECT_SOURCE_DIR}/../../../packages/graphics/libsettings_atc/include" CACHE PATH "Audio settings headers")
set(HCN_APP_UI_TEMPLATE_ASSETS "/usr/share/hcn_application/assets" CACHE PATH "Installed runtime assets")
if(NOT EXISTS "${HCN_APP_SETTINGS_INC}/AtcAudioSettings.h")
    message(FATAL_ERROR "AtcAudioSettings.h missing: ${HCN_APP_SETTINGS_INC}")
endif()
file(STRINGS "${HCN_APPLICATION_LV_CONF}" _hcn_freetype REGEX "^ *# *define +LV_USE_FREETYPE +1([ /]|$)")
if(NOT _hcn_freetype)
    message(FATAL_ERROR "Layout TTF requires LV_USE_FREETYPE=1 in the LVGL package; rebuild lvgl first")
endif()
find_path(HCN_FREETYPE_INCLUDE ft2build.h PATH_SUFFIXES freetype2)
find_library(HCN_FREETYPE_LIBRARY NAMES freetype)
if(NOT HCN_FREETYPE_INCLUDE OR NOT HCN_FREETYPE_LIBRARY)
    message(FATAL_ERROR "Buildroot freetype must be installed to staging")
endif()
set(HCN_UI_INCLUDES
    "${PROJECT_SOURCE_DIR}/lvgl" "${HCN_UI_DIR}" "${HCN_UI_DIR}/frameworks"
    "${HCN_UI_DIR}/frameworks/widget" "${HCN_APPLICATION_LVGL_INC}"
    "${HCN_APPLICATION_LVGL_INC}/.." "${HCN_APPLICATION_VS_INC}"
    "${PROJECT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src" "${HCN_APP_SETTINGS_INC}"
    "${HCN_UI_DIR}/frameworks/layout" "${HCN_UI_TEMPLATE_DIR}/layout"
    "${HCN_UI_TEMPLATE_DIR}/generated/strings" "${HCN_UI_TEMPLATE_DIR}/generated/font"
    "${HCN_UI_TEMPLATE_DIR}" "${HCN_UI_TEMPLATE_DIR}/ui"
    "${HCN_UI_TEMPLATE_DIR}/ui/common" "${HCN_UI_TEMPLATE_DIR}/ui/custom"
    "${HCN_UI_TEMPLATE_DIR}/ui/font" "${HCN_UI_TEMPLATE_DIR}/ui/logic"
    "${HCN_UI_TEMPLATE_DIR}/ui/proxy" "${HCN_UI_TEMPLATE_DIR}/ui/view"
    "${HCN_UI_TEMPLATE_DIR}/port" "${HCN_UI_TEMPLATE_DIR}/platform/include"
    "${HCN_UI_TEMPLATE_DIR}/platform/device")
foreach(_view home setting phone ota radio dvr)
    list(APPEND HCN_UI_INCLUDES "${HCN_UI_TEMPLATE_DIR}/ui/view/${_view}_view")
endforeach()
if(HCN_APP_BT)
    list(APPEND HCN_UI_INCLUDES "${PROJECT_SOURCE_DIR}/adapters/bt/include")
endif()
if(HCN_APP_CARPLAY)
    list(APPEND HCN_UI_INCLUDES "${PROJECT_SOURCE_DIR}/adapters/carplay/include")
endif()
if(HCN_APP_MUSIC)
    list(APPEND HCN_UI_INCLUDES "${PROJECT_SOURCE_DIR}/adapters/media/include")
endif()
function(hcn_device_ui_configure target)
    target_include_directories(${target} PUBLIC ${HCN_UI_INCLUDES})
    target_compile_definitions(${target} PUBLIC
        LV_CONF_INCLUDE_SIMPLE LV_FONT_SOURCE_HAN_SANS_SC_16_CJK=1
        HCN_APP_UI_TEMPLATE_ASSETS="${HCN_APP_UI_TEMPLATE_ASSETS}"
        LVGL_DIR="A:${HCN_APP_UI_TEMPLATE_ASSETS}/")
    target_compile_options(${target} PRIVATE -include string.h
        "-include${HCN_UI_DIR}/frameworks/lvgl_compat.h")
    if(HCN_APP_MUSIC)
        target_compile_definitions(${target} PUBLIC HCN_APP_HAVE_MUSIC)
    endif()
    if(HCN_APP_BT)
        target_compile_definitions(${target} PUBLIC HCN_APP_HAVE_BT)
    endif()
    if(HCN_APP_CARPLAY)
        target_compile_definitions(${target} PUBLIC LVGL_BUILD_CARPLAY)
    endif()
    if(HCN_APP_MODE STREQUAL "full")
        target_compile_definitions(${target} PUBLIC HCN_APP_FULL)
    endif()
    target_link_libraries(${target} PUBLIC lvgl m pthread)
endfunction()
file(GLOB_RECURSE HCN_APP_SOURCES "${HCN_UI_DIR}/*.c")
list(FILTER HCN_APP_SOURCES EXCLUDE REGEX "/ui_template/")
list(FILTER HCN_APP_SOURCES EXCLUDE REGEX "/frameworks/(bt_focus_adapter|music_focus|music_logic|music_post)[.]c$")
list(FILTER HCN_APP_SOURCES EXCLUDE REGEX "/screens/(music_art|music_pinyin|music_pinyin_table|music_search|ui_Music|ui_Music_cf)[.]c$")
list(FILTER HCN_APP_SOURCES EXCLUDE REGEX "/videofocusmanager[.]c$")
if(NOT HCN_APP_BT)
    list(FILTER HCN_APP_SOURCES EXCLUDE REGEX "/(ui_Bluetooth|bt_focus_adapter)[.]c$")
endif()
if(HCN_APP_MODE STREQUAL "full")
    list(APPEND HCN_APP_SOURCES
        "${PROJECT_SOURCE_DIR}/src/MVVM/core/emitter.c"
        "${PROJECT_SOURCE_DIR}/src/MVVM/model/dashboard_model.c"
        "${PROJECT_SOURCE_DIR}/src/MVVM/viewModel/dashboard_vm.c")
else()
    list(FILTER HCN_APP_SOURCES EXCLUDE REGEX "/(dashboard_view|dashboard_bridge)[.]c$")
endif()
add_library(lvgl_app STATIC ${HCN_APP_SOURCES})
hcn_device_ui_configure(lvgl_app)
target_include_directories(lvgl_app PUBLIC "${HCN_UI_DIR}/screens")
target_compile_definitions(lvgl_app PRIVATE HCN_APP_UI_VARIANT_MODE=${HCN_APP_UI_VARIANT_MODE})
target_link_libraries(lvgl_app PUBLIC settings_atc "${HCN_FREETYPE_LIBRARY}")
file(GLOB_RECURSE HCN_TEMPLATE_SOURCES "${HCN_UI_TEMPLATE_DIR}/*.c")
list(FILTER HCN_TEMPLATE_SOURCES EXCLUDE REGEX "/port/hcn_application_entry[.]c$")
list(FILTER HCN_TEMPLATE_SOURCES EXCLUDE REGEX "/ui/aic_lang[.]c$|/port/aic_ui_assets[.]c$")
list(FILTER HCN_TEMPLATE_SOURCES EXCLUDE REGEX "/ui/dvr_page[.]c$|/ui/view/dvr_view/dvr_view[.]c$")
list(FILTER HCN_TEMPLATE_SOURCES EXCLUDE REGEX "/layout/ui_layout_statusbar[.]c$")
file(GLOB HCN_MVVM_SOURCES CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/mvvm/model/*.c"
    "${PROJECT_SOURCE_DIR}/mvvm/viewmodel/*.c")
add_library(lvgl_ui_template STATIC ${HCN_TEMPLATE_SOURCES}
    "${HCN_UI_TEMPLATE_DIR}/layout/ui_layout_statusbar.c" ${HCN_MVVM_SOURCES})
hcn_device_ui_configure(lvgl_ui_template)
target_compile_definitions(lvgl_app PRIVATE HCN_APP_HAVE_TEMPLATE_UI)
install(TARGETS lvgl_app lvgl_ui_template ARCHIVE DESTINATION lib)
