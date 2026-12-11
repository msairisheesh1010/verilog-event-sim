cmake_minimum_required(VERSION 3.16)
project(vsim CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

find_package(Threads REQUIRED)

add_library(vsimcore
  src/lexer.cpp src/parser.cpp src/eval.cpp src/elab.cpp
  src/sim.cpp src/vcd.cpp src/levelize.cpp)
target_include_directories(vsimcore PUBLIC src)
target_link_libraries(vsimcore PUBLIC Threads::Threads)

add_executable(vsim src/main.cpp)
target_link_libraries(vsim vsimcore)

add_executable(vsim-bench src/bench_main.cpp)
target_link_libraries(vsim-bench vsimcore)

enable_testing()
add_test(NAME regression
         COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/run_tests.sh $<TARGET_FILE:vsim>
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
