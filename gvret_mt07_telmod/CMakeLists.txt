cmake_minimum_required(VERSION 3.16)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../components")
# Dependency manifests are resolved before ESP-IDF applies MINIMAL_BUILD.
list(APPEND EXCLUDE_COMPONENTS bmi270_imu)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(mt07_gvret_bridge)
