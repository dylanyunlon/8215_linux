set(HCN_APP_MUSIC_SRC "${PROJECT_SOURCE_DIR}/../../../packages/application/musicplayer" CACHE PATH
    "musicplayer package source dir; injected by hcn-application.mk for buildroot builds")
set(_music_app_src "${HCN_APP_MUSIC_SRC}/awtk_app/src")
set(_hcn_music_src "${HCN_APP_MUSIC_SRC}/hcn_music")

if(NOT DEFINED HCN_APP_CFG_MUSIC_BACKEND)
    set(HCN_APP_CFG_MUSIC_BACKEND SO)
endif()
set(HCN_MUSIC_BACKEND "${HCN_APP_CFG_MUSIC_BACKEND}" CACHE STRING
    "libhcn_music linkage: SO (libhcn_music.so from the musicplayer package) or STATIC (compiled into hcn_application)")
set_property(CACHE HCN_MUSIC_BACKEND PROPERTY STRINGS SO STATIC)
if(NOT HCN_MUSIC_BACKEND STREQUAL "SO" AND NOT HCN_MUSIC_BACKEND STREQUAL "STATIC")
    message(FATAL_ERROR "HCN_MUSIC_BACKEND must be SO or STATIC, got '${HCN_MUSIC_BACKEND}'")
endif()
message(STATUS "HCN_MUSIC_BACKEND=${HCN_MUSIC_BACKEND}")

set(_music_required stb_image.h darray.h)
if(HCN_MUSIC_BACKEND STREQUAL "STATIC")
    list(APPEND _music_required music_app.c music_app.h favorite_manager.c usb_monitor.c)
endif()
foreach(_f ${_music_required})
    if(NOT EXISTS "${_music_app_src}/${_f}")
        message(FATAL_ERROR
            "musicplayer source not found: ${_music_app_src}/${_f}\n"
            "pass -DHCN_APP_MUSIC_SRC=<source>/packages/application/musicplayer in hcn-application.mk; "
            "after changing CONF_OPTS reconfigure or dirclean, -rebuild does not rerun configure.")
    endif()
endforeach()
foreach(_f include/hcn_music.h hcn_music_core.c Makefile)
    if(NOT EXISTS "${_hcn_music_src}/${_f}")
        message(FATAL_ERROR "hcn_music source not found: ${_hcn_music_src}/${_f}")
    endif()
endforeach()

if(HCN_MUSIC_BACKEND STREQUAL "STATIC")
    add_library(lvgl_music STATIC
        src/music_backend.c
        src/music_mainloop.c
        src/music_adapter.c
        ${_music_app_src}/music_app.c
        ${_music_app_src}/favorite_manager.c
        ${_music_app_src}/usb_monitor.c
        ${_hcn_music_src}/hcn_music_core.c)
    set(_music_inc
        ${CMAKE_CURRENT_SOURCE_DIR}/include/compat
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${_music_app_src}
        ${_music_app_src}/hcn_tag
        ${HCN_APP_MUSIC_SRC}
        ${_hcn_music_src}/include)
    target_compile_definitions(lvgl_music PRIVATE _GNU_SOURCE HCN_MUSIC_BACKEND_STATIC)
    install(TARGETS lvgl_music ARCHIVE DESTINATION lib)
else()
    add_library(lvgl_music STATIC src/music_backend.c)
    set(_music_inc
        ${_music_app_src}
        ${HCN_APP_MUSIC_SRC}
        ${_hcn_music_src}/include)
endif()

target_include_directories(lvgl_music PUBLIC ${_music_inc})
set(HCN_MUSIC_INC_DIRS ${_music_inc} PARENT_SCOPE)

if(HCN_MUSIC_BACKEND STREQUAL "SO")
    target_link_libraries(lvgl_music PUBLIC hcn_music musicplayer pthread)
else()
    target_link_libraries(lvgl_music PUBLIC musicplayer pthread)
endif()
