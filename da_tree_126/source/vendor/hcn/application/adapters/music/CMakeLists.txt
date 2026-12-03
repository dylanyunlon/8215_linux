if(NOT EXISTS "${HCN_APPLICATION_MW_LIB}/lib_mw.a")
    message(FATAL_ERROR
        "lib_mw.a not found in ${HCN_APPLICATION_MW_LIB}; the music module lives in lib_mw "
        "(pass -DHCN_APPLICATION_MW_LIB=$(STAGING_DIR)/usr/lib, and build lib_mw with MW_MUSIC_ENABLE=1)")
endif()

if(DEFINED HCN_APPLICATION_MW_INC AND EXISTS "${HCN_APPLICATION_MW_INC}/mw/hcn_music_mw.h")
    set(_mw_music_inc "${HCN_APPLICATION_MW_INC}/mw")
else()
    set(_mw_src "${PROJECT_SOURCE_DIR}/../middleware")
    if(NOT EXISTS "${_mw_src}/module/music/hcn_music_mw.h")
        message(FATAL_ERROR "hcn_music_mw.h not found under ${HCN_APPLICATION_MW_INC}/mw or ${_mw_src}/module/music")
    endif()
    set(_mw_music_inc "${_mw_src}/module/music" "${_mw_src}/common/config")
endif()

add_library(lvgl_music STATIC src/music_backend.c)
target_include_directories(lvgl_music PUBLIC ${_mw_music_inc})
set(HCN_MUSIC_INC_DIRS ${_mw_music_inc} PARENT_SCOPE)
target_link_libraries(lvgl_music PUBLIC "${HCN_APPLICATION_MW_LIB}/lib_mw.a" pthread dl)
