cmake_minimum_required(VERSION 3.10.0)
project(gltf_viewer VERSION 0.1.0 LANGUAGES C)

add_subdirectory(SDL EXCLUDE_FROM_ALL)
add_subdirectory(cglm EXCLUDE_FROM_ALL)

add_executable(${PROJECT_NAME} main.c)

target_link_libraries(${PROJECT_NAME} PRIVATE
    SDL3::SDL3
    cglm
    m
)
