cmake_minimum_required(VERSION 3.15)

project(CapsMac LANGUAGES CXX)
enable_language(RC)

add_executable(CapsMac WIN32
    src/main.cpp
    src/app.rc
)

target_compile_features(CapsMac PRIVATE cxx_std_17)
target_compile_definitions(CapsMac PRIVATE UNICODE _UNICODE)
target_link_libraries(CapsMac PRIVATE user32 shell32 ole32 uuid)

if (MSVC)
    target_compile_options(CapsMac PRIVATE /W4 /permissive-)
    target_link_options(CapsMac PRIVATE
        /MANIFEST:EMBED
        "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/src/app.manifest"
    )
endif()
