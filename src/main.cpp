#include <print>

#include "gui/mainwindow.hpp"


int main()
{
    try
    {
        gui::MainWindow application;
        application.launchInstance("Gameboy Advance Emulator");
        return EXIT_SUCCESS;
    }
    catch (const std::exception& e)
    {
        std::println(stderr, "[gba] crashed with exception: {}", e.what());
        return EXIT_FAILURE;
    }
    catch (...)
    {
        std::println(stderr, "[gba] crashed with unknown exception");
        return EXIT_FAILURE;
    }
}