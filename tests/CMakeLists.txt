# Desktop unit tests for the hardware-independent logic of the custom components.
#
#   cmake -S tests -B <build dir>
#   cmake --build <build dir>
#   ctest --test-dir <build dir> --output-on-failure
#
# Add -DTEST_COMPONENTS="pool_control;bed_sensor" to the first command to build and
# run only those components' tests.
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

set(TEST_COMPONENTS "" CACHE STRING "Components to build the tests of; empty for all")

# Builds <component>_tests from the named sources in components/<component> and every
# .cpp in tests/components/<component>.
function(add_component_tests component)
  if(TEST_COMPONENTS AND NOT component IN_LIST TEST_COMPONENTS)
    return()
  endif()
  set(sources ${ARGN})
  list(TRANSFORM sources PREPEND ${COMPONENTS_DIR}/${component}/)
  file(GLOB tests CONFIGURE_DEPENDS components/${component}/*.cpp)
  add_executable(${component}_tests ${sources} ${tests})
  target_include_directories(${component}_tests PRIVATE ${COMPONENTS_DIR}/${component})
  target_compile_options(${component}_tests PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(${component}_tests PRIVATE GTest::gtest_main)
  gtest_discover_tests(${component}_tests DISCOVERY_MODE PRE_TEST)
endfunction()

add_component_tests(pool_control pool_core.cpp sensor/chlorine_core.cpp)
add_component_tests(bed_sensor bed_core.cpp)
# The decision logic in zone_core.cpp
add_component_tests(econet_zone_control zone_core.cpp)
add_component_tests(power_cycle_pool_light power_cycle_core.cpp)
add_component_tests(high_temp_water_heater high_temp_core.cpp)
