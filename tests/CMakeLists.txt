# Desktop unit tests for the hardware-independent logic of the custom components.
#
#   cmake -S tests -B <build dir>
#   cmake --build <build dir>
#   ctest --test-dir <build dir> --output-on-failure
#
# Only code that includes no ESPHome header can be tested here; see scripts/run_unit_tests.py.
cmake_minimum_required(VERSION 3.20)
project(esphome_devices_tests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)

include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()
include(GoogleTest)

set(COMPONENTS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../components)

file(GLOB POOL_CONTROL_TESTS CONFIGURE_DEPENDS components/pool_control/*.cpp)
add_executable(pool_control_tests
  ${COMPONENTS_DIR}/pool_control/pool_core.cpp
  ${POOL_CONTROL_TESTS}
)
target_include_directories(pool_control_tests PRIVATE ${COMPONENTS_DIR}/pool_control)
target_compile_options(pool_control_tests PRIVATE -Wall -Wextra -Werror)
target_link_libraries(pool_control_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(pool_control_tests DISCOVERY_MODE PRE_TEST)

# high_temp_water_heater
file(GLOB HIGH_TEMP_WATER_HEATER_TESTS CONFIGURE_DEPENDS components/high_temp_water_heater/*.cpp)
add_executable(high_temp_water_heater_tests
  ${COMPONENTS_DIR}/high_temp_water_heater/high_temp_core.cpp
  ${HIGH_TEMP_WATER_HEATER_TESTS}
)
target_include_directories(high_temp_water_heater_tests PRIVATE ${COMPONENTS_DIR}/high_temp_water_heater)
target_compile_options(high_temp_water_heater_tests PRIVATE -Wall -Wextra -Werror)
target_link_libraries(high_temp_water_heater_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(high_temp_water_heater_tests DISCOVERY_MODE PRE_TEST)
