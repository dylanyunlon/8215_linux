cmake_minimum_required(VERSION 3.8.2)
project(hcn_media_tests C)
find_package(Threads REQUIRED)
set(HCN_APP_MUSIC_USE_SDK OFF)
get_filename_component(HCN_APPLICATION_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(HCN_APPLICATION_VS_INC "${HCN_APPLICATION_DIR}/../vehicle_services/audio")
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/.." media)
include_directories("${HCN_APPLICATION_DIR}/../vehicle_services")
add_library(media_event_support STATIC
    "${HCN_APPLICATION_DIR}/../vehicle_services/events/vs_events.c"
    "${HCN_APPLICATION_DIR}/../vehicle_services/media/vs_media.c")
target_link_libraries(media_event_support PUBLIC Threads::Threads)

add_executable(media_music_test media_music_test.c
    "${HCN_APPLICATION_DIR}/../vehicle_services/audio/audiofocusmanager.c"
    "${HCN_APPLICATION_DIR}/../vehicle_services/audio/audiomanager.c"
    "${HCN_APPLICATION_DIR}/platform/pc/audio/hal_audio_mock.c"
    "${HCN_APPLICATION_DIR}/platform/pc/audio/pcm_policy_mock.c")
target_include_directories(media_music_test PRIVATE "${HCN_APPLICATION_VS_INC}"
    "${HCN_APPLICATION_DIR}/platform/pc/include")
target_link_libraries(media_music_test PRIVATE hcn_media)
if(MSVC)
    target_compile_options(media_music_test PRIVATE /UNDEBUG)
else()
    target_compile_options(media_music_test PRIVATE -UNDEBUG)
endif()
if(NOT MSVC)
    add_library(media_music_sdk_worker OBJECT ../music/platform/media_music_sdk.c)
    target_include_directories(media_music_sdk_worker PRIVATE ../include ../music ../sdk/music/include .)
    target_compile_options(media_music_sdk_worker PRIVATE "-include${CMAKE_CURRENT_SOURCE_DIR}/sdk_fixture.h")
    target_compile_definitions(media_music_sdk_worker PRIVATE fopen=media_test_fopen popen=media_test_popen pclose=media_test_pclose rename=media_test_rename)
    add_executable(media_music_sdk_test media_music_sdk_test.c sdk_fixture.c ../music/core/media_music_lyrics.c
        $<TARGET_OBJECTS:media_music_sdk_worker>)
    target_include_directories(media_music_sdk_test PRIVATE ../include ../music ../sdk/music/include .)
    target_link_libraries(media_music_sdk_test PRIVATE Threads::Threads)
    target_compile_options(media_music_sdk_test PRIVATE -UNDEBUG)
    add_executable(media_music_scan_test media_music_scan_test.c sdk_fixture.c
        ../music/core/media_music_lyrics.c $<TARGET_OBJECTS:media_music_sdk_worker>)
    target_include_directories(media_music_scan_test PRIVATE ../include ../music ../sdk/music/include .)
    target_link_libraries(media_music_scan_test PRIVATE Threads::Threads)
    target_compile_options(media_music_scan_test PRIVATE -UNDEBUG)
endif()
enable_testing()
add_test(NAME media_music_controls_focus COMMAND media_music_test)
if(TARGET media_music_sdk_test)
    add_test(NAME media_music_sdk_worker COMMAND media_music_sdk_test)
    add_test(NAME media_music_incremental_scan COMMAND media_music_scan_test
        "${CMAKE_CURRENT_BINARY_DIR}/scan-cache")
endif()

foreach(test_target media_music_test media_music_art_test media_music_sdk_test media_music_scan_test)
    if(TARGET ${test_target})
        target_link_libraries(${test_target} PRIVATE media_event_support)
    endif()
endforeach()
