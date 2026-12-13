cmake_minimum_required(VERSION 3.10...4.0)
project(2d-pathtracer LANGUAGES CXX)

file(GLOB INCLUDE_FILES *.hpp)
file(GLOB SOURCE_FILES *.cpp)

include_directories("${CMAKE_CURRENT_SOURCE_DIR}")

IF(MSVC)
   ADD_DEFINITIONS(/arch:AVX)
ENDIF(MSVC)

add_executable(${PROJECT_NAME} ${SOURCE_FILES} ${INCLUDE_FILES})
target_include_directories(${PROJECT_NAME} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
set_property(TARGET ${PROJECT_NAME} PROPERTY CXX_STANDARD 17)
add_compile_definitions(NOMINMAX)

target_link_libraries(${PROJECT_NAME} "polymer-core")
target_link_libraries(${PROJECT_NAME} "polymer-app-base")
target_link_libraries(${PROJECT_NAME} "polymer-gfx-gl")
target_link_libraries(${PROJECT_NAME} "polymer-engine")

set_target_properties(${PROJECT_NAME} PROPERTIES FOLDER "apps")

add_executable(2dpt-frozen-preview-check EXCLUDE_FROM_ALL tests/frozen-preview-check.cpp)
target_compile_features(2dpt-frozen-preview-check PRIVATE cxx_std_17)
target_link_libraries(2dpt-frozen-preview-check PRIVATE polymer-app-base)
set_target_properties(2dpt-frozen-preview-check PROPERTIES FOLDER "tests")
