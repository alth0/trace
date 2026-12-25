cmake_minimum_required(VERSION 3.16)
project(hil_model_test C)
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_executable(hil_model_test hil_model_test.c ../main/hil_model.c
    ../../../firmware_mt07_telmod/main/vehicle_can_decode.c)
target_include_directories(hil_model_test PRIVATE ../main
    ../../../firmware_mt07_telmod/main ../../../components/ble_telemetry/include)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(hil_model_test PRIVATE -Wall -Wextra -Werror)
endif()
enable_testing()
add_test(NAME hil_model_round_trip COMMAND hil_model_test)
