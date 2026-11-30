find_package(SDL3 CONFIG REQUIRED)

add_library(gui STATIC
    mainwindow.cpp
    debugger.cpp
)

target_link_libraries(gui PRIVATE
    imgui
    emulator
    SDL3::SDL3
)

target_include_directories(gui PRIVATE
    ${CMAKE_SOURCE_DIR}/src
)