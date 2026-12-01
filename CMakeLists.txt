cmake_minimum_required(VERSION 3.20)
project(FounderUpdater LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "FounderUpdater currently targets Windows.")
endif()

add_executable(FounderUpdater WIN32 updater.cpp)
target_compile_features(FounderUpdater PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(FounderUpdater PRIVATE /W4 /permissive-)
else()
    target_compile_options(FounderUpdater PRIVATE -Wall -Wextra -Wpedantic)
endif()

set_target_properties(FounderUpdater PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
foreach(config DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_property(TARGET FounderUpdater PROPERTY RUNTIME_OUTPUT_DIRECTORY_${config} "${CMAKE_BINARY_DIR}")
endforeach()

add_custom_command(TARGET FounderUpdater POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/updater.ini"
            "$<TARGET_FILE_DIR:FounderUpdater>/updater.ini")
