# SPDX-License-Identifier: AGPL-3.0-or-later
cmake_minimum_required(VERSION 3.21)
project(EzSoundOwnAudioChecks LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Threads REQUIRED)
include(CTest)

set(product "${CMAKE_CURRENT_LIST_DIR}/../..")
add_executable(own-route-fake Route.cpp Journal.cpp tests.cpp)
target_include_directories(own-route-fake PRIVATE "${product}/src" "${product}/engine/dsp/include")
target_compile_definitions(own-route-fake PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(own-route-fake PRIVATE Threads::Threads)
add_test(NAME own-route-fake COMMAND own-route-fake)

add_executable(software-mixer "../ezmixer/SoftMixer.cpp" "../ezmixer/tests/test_ezmixer.cpp")
target_link_libraries(software-mixer PRIVATE Threads::Threads)
add_test(NAME software-mixer COMMAND software-mixer)

