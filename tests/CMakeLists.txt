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

# bed_sensor
file(GLOB BED_SENSOR_TESTS CONFIGURE_DEPENDS components/bed_sensor/*.cpp)
add_executable(bed_sensor_tests
  ${COMPONENTS_DIR}/bed_sensor/bed_core.cpp
  ${BED_SENSOR_TESTS}
)
target_include_directories(bed_sensor_tests PRIVATE ${COMPONENTS_DIR}/bed_sensor)
target_compile_options(bed_sensor_tests PRIVATE -Wall -Wextra -Werror)
target_link_libraries(bed_sensor_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(bed_sensor_tests DISCOVERY_MODE PRE_TEST)

# econet_zone_control: the decision logic in zone_core.cpp
file(GLOB ECONET_ZONE_CONTROL_TESTS CONFIGURE_DEPENDS components/econet_zone_control/*.cpp)
add_executable(econet_zone_control_tests
  ${COMPONENTS_DIR}/econet_zone_control/zone_core.cpp
  ${ECONET_ZONE_CONTROL_TESTS}
)
target_include_directories(econet_zone_control_tests PRIVATE ${COMPONENTS_DIR}/econet_zone_control)
target_compile_options(econet_zone_control_tests PRIVATE -Wall -Wextra -Werror)
target_link_libraries(econet_zone_control_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(econet_zone_control_tests DISCOVERY_MODE PRE_TEST)

# power_cycle_pool_light
file(GLOB POWER_CYCLE_POOL_LIGHT_TESTS CONFIGURE_DEPENDS components/power_cycle_pool_light/*.cpp)
add_executable(power_cycle_pool_light_tests
  ${COMPONENTS_DIR}/power_cycle_pool_light/power_cycle_core.cpp
  ${POWER_CYCLE_POOL_LIGHT_TESTS}
)
target_include_directories(power_cycle_pool_light_tests PRIVATE ${COMPONENTS_DIR}/power_cycle_pool_light)
target_compile_options(power_cycle_pool_light_tests PRIVATE -Wall -Wextra -Werror)
target_link_libraries(power_cycle_pool_light_tests PRIVATE GTest::gtest_main)
gtest_discover_tests(power_cycle_pool_light_tests DISCOVERY_MODE PRE_TEST)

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
