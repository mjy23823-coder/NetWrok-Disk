cmake_minimum_required(VERSION 3.20)
project(MiniDrive LANGUAGES CXX)

foreach(app IN ITEMS server client practice)
    add_executable(${app} src/${app}.cpp)
    target_compile_features(${app} PRIVATE cxx_std_20)
    target_compile_definitions(${app} PRIVATE NOMINMAX)
    target_compile_options(${app} PRIVATE /W4 /utf-8)
    target_link_libraries(${app} PRIVATE ws2_32)
endforeach()

add_executable(file_practice src/file_practice.cpp)
target_compile_features(file_practice PRIVATE cxx_std_20)
target_compile_options(file_practice PRIVATE /W4 /utf-8)
