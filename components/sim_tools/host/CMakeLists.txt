cmake_minimum_required(VERSION 3.16)

# ESP-IDF discovers immediate children of components/. This CMake project
# lives one level deeper so no host code participates in component discovery.
if(ESP_PLATFORM)
    return()
endif()

project(mt07_host_tools LANGUAGES C)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

get_filename_component(tools_dir "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
get_filename_component(components_dir "${tools_dir}/.." ABSOLUTE)
set(firmware_dir "${components_dir}/../firmware_mt07_telmod/main")

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
    add_compile_options(-Wall -Wextra -Werror)
endif()

add_library(mt07_host_ekf STATIC
    "${firmware_dir}/lean_ekf.c"
    "${firmware_dir}/lean_mount_calibration.c")
target_include_directories(mt07_host_ekf PUBLIC
    "${firmware_dir}" "${CMAKE_CURRENT_SOURCE_DIR}"
    "${components_dir}/bmi270_imu/include")
if(NOT MSVC)
    target_link_libraries(mt07_host_ekf PUBLIC m)
endif()

add_executable(simulate_engine "${tools_dir}/simulate_lean_ekf/simulate_lean_ekf.c")
target_link_libraries(simulate_engine PRIVATE mt07_host_ekf)
add_executable(replay_engine "${tools_dir}/replay_lean_ekf/replay_lean_ekf.c")
target_link_libraries(replay_engine PRIVATE mt07_host_ekf)

if(WIN32)
    add_executable(live_ekf WIN32 "${tools_dir}/live_ekf/live_ekf.c"
        "${tools_dir}/live_ekf/live_ekf_sim.c")
    target_compile_definitions(live_ekf PRIVATE UNICODE _UNICODE)
    target_link_libraries(live_ekf PRIVATE mt07_host_ekf comctl32 gdi32 winmm)
    if(MINGW)
        target_link_options(live_ekf PRIVATE -municode)
    endif()

    add_library(mt07_ble_payload SHARED "${tools_dir}/ble_simulator/payload_adapter.c"
        "${components_dir}/ble_telemetry/telemetry_payload.c")
    set_target_properties(mt07_ble_payload PROPERTIES PREFIX "")
    target_include_directories(mt07_ble_payload PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${components_dir}/bmi270_imu/include" "${components_dir}/gps_ubx/include"
        "${components_dir}/ble_telemetry")

    if(MINGW)
        foreach(target IN ITEMS simulate_engine replay_engine live_ekf mt07_ble_payload)
            target_link_options(${target} PRIVATE -static -static-libgcc)
        endforeach()
    endif()
endif()
