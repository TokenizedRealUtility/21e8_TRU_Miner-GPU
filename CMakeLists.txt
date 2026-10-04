cmake_minimum_required(VERSION 3.16)
project(21e8_TRU_Miner VERSION 0.1.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TRU_MINER_NATIVE "Enable -march=native on Linux" ON)

find_package(OpenCL REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(CURL REQUIRED)
find_package(Threads REQUIRED)
find_package(nlohmann_json 3.2.0 REQUIRED)

add_executable(21e8_TRU_Miner
    src/main.cpp
)

target_include_directories(21e8_TRU_Miner PRIVATE src)
target_link_libraries(21e8_TRU_Miner PRIVATE
    OpenCL::OpenCL
    OpenSSL::Crypto
    CURL::libcurl
    Threads::Threads
    nlohmann_json::nlohmann_json
)

target_compile_definitions(21e8_TRU_Miner PRIVATE CL_TARGET_OPENCL_VERSION=120)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(21e8_TRU_Miner PRIVATE -O3 -Wall -Wextra -Wpedantic)
    if(TRU_MINER_NATIVE AND UNIX AND NOT APPLE)
        target_compile_options(21e8_TRU_Miner PRIVATE -march=native)
    endif()
endif()

set_target_properties(21e8_TRU_Miner PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
