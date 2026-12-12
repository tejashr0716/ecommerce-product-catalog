cmake_minimum_required(VERSION 3.16)
project(CategoryGraph LANGUAGES CXX)

find_package(Threads REQUIRED)
add_executable(category-graph main.cpp)
target_compile_features(category-graph PRIVATE cxx_std_20)
set_target_properties(category-graph PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(category-graph PRIVATE Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(category-graph PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    foreach(case cycle disconnected duplicate invalid equality)
        add_test(NAME graph.${case}
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_graph.py"
                    "$<TARGET_FILE:category-graph>" "${case}")
    endforeach()
endif()
