# ============================================================================
#  libvehicle_services.a —— HCN 车机服务层
#
#  可独立 configure（Linux 上单独编 .a），也可被 hcn_application/CMakeLists.txt
#  add_subdirectory() 进来，作为 lib-ui 的依赖目标 vehicle_services。
#
#  独立编译：
#    cmake -S . -B build_vs -DVS_MW_INC=<sysroot>/usr/include && cmake --build build_vs
# ============================================================================

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.13)
  project(vehicle_services C)
endif()

option(VS_CORE_TESTS_ONLY "仅编译无需中间件和 UI 的信号契约测试" OFF)
if(VS_CORE_TESTS_ONLY)
  enable_testing()
  find_package(Threads REQUIRED)
  add_executable(vs_signal_contract_test events/vs_events.c signal/vs_signal.c tests/signal_contract_test.c)
  target_compile_features(vs_signal_contract_test PRIVATE c_std_11)
  target_link_libraries(vs_signal_contract_test PRIVATE Threads::Threads)
  if(NOT MSVC)
    target_compile_options(vs_signal_contract_test PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME vs_signal_contract COMMAND vs_signal_contract_test)
  add_executable(vs_settings_contract_test events/vs_events.c settings/vs_settings.c tests/settings_contract_test.c)
  target_compile_features(vs_settings_contract_test PRIVATE c_std_11)
  if(NOT MSVC)
    target_compile_options(vs_settings_contract_test PRIVATE -Wall -Wextra -Werror)
  endif()
  target_link_libraries(vs_settings_contract_test PRIVATE Threads::Threads)
  add_test(NAME vs_settings_contract COMMAND vs_settings_contract_test)
  add_executable(vs_facade_host_test events/vs_events.c vehicle_services.c signal/vs_signal.c time/vs_datetime.c
      vehicle_event/vs_vehicle_event.c vehicle_control/vs_vehicle_control.c
      settings/vs_settings.c tests/mock_mw/mock_mw.c tests/facade_host_test.c)
  target_include_directories(vs_facade_host_test PRIVATE tests/mock_mw)
  target_compile_features(vs_facade_host_test PRIVATE c_std_11)
  target_link_libraries(vs_facade_host_test PRIVATE Threads::Threads)
  if(NOT MSVC)
    target_compile_options(vs_facade_host_test PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME vs_real_facade COMMAND vs_facade_host_test)
  add_executable(vs_media_contract_test events/vs_events.c media/vs_media.c tests/media_contract_test.c)
  target_compile_features(vs_media_contract_test PRIVATE c_std_11)
  if(NOT MSVC)
    target_compile_options(vs_media_contract_test PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME vs_media_contract COMMAND vs_media_contract_test)
  add_executable(vs_connection_contract_test events/vs_events.c bluetooth/vs_bt.c navigation/vs_navigation.c
      projection/vs_projection.c tests/connection_contract_test.c)
  target_compile_features(vs_connection_contract_test PRIVATE c_std_11)
  if(NOT MSVC)
    target_compile_options(vs_connection_contract_test PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME vs_connection_contract COMMAND vs_connection_contract_test)
  target_link_libraries(vs_media_contract_test PRIVATE Threads::Threads)
  target_link_libraries(vs_connection_contract_test PRIVATE Threads::Threads)
  add_executable(vs_events_contract_test events/vs_events.c tests/events_contract_test.c)
  target_link_libraries(vs_events_contract_test PRIVATE Threads::Threads)
  add_test(NAME vs_events_contract COMMAND vs_events_contract_test)
  return()
endif()

# 中间件公共头目录：它下面要有一个 mw/ 子目录（<mw/vehicle_param.h> 等）。
# 这就是 hcn_mw.mk 把中间件头扁平装到的 staging/usr/include。
set(VS_MW_INC "" CACHE PATH "含 mw/ 子目录的中间件 staging 头目录")
if(NOT VS_MW_INC)
  message(FATAL_ERROR
    "vehicle_services 需要 -DVS_MW_INC=<含 mw/ 子目录的中间件 staging 头目录>\n"
    "  该目录就是 SDK 里的 <out/host>/arm-buildroot-linux-gnueabi/sysroot/usr/include")
endif()
file(TO_CMAKE_PATH "${VS_MW_INC}" VS_MW_INC)

add_library(vehicle_services STATIC
    vehicle_services.c
    events/vs_events.c
    signal/vs_signal.c
    vehicle_event/vs_vehicle_event.c
    vehicle_control/vs_vehicle_control.c
    settings/vs_settings.c
    time/vs_datetime.c
    media/vs_media.c
    bluetooth/vs_bt.c
    navigation/vs_navigation.c
    projection/vs_projection.c
    tests/vehicle_services_mock.c
    audio/audiofocusmanager.c
    audio/audiomanager.c
    audio/pcm_policy.c
    radio/vs_radio.c
    dvr/vs_dvr.c
    dvr/vs_dvr_events.c
)

target_include_directories(vehicle_services
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}   # 让 lib-ui 能 #include "vehicle_services.h"
    PRIVATE ${VS_MW_INC}
)

find_package(Threads REQUIRED)
target_link_libraries(vehicle_services PUBLIC Threads::Threads)
target_compile_features(vehicle_services PRIVATE c_std_11)

if(NOT MSVC)
  target_compile_options(vehicle_services PRIVATE -Wall -Wextra)
endif()
