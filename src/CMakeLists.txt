add_subdirectory(libs)
add_subdirectory(emulator)
add_subdirectory(gui)

add_executable(${PROJECT_NAME} main.cpp)

target_link_libraries(${PROJECT_NAME}
    gui
)