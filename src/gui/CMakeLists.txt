add_library(gui STATIC
    gui.cpp
)

target_link_libraries(gui PRIVATE
    imgui
)