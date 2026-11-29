#include <print>

#include "gui/gui.hpp"


int main([[maybe_unused]] int argc, char** argv)
{
    try
    {
        gui::Window application;
        application.launchInstance();
        return EXIT_SUCCESS;
    }
    catch (const std::exception& e)
    {
        std::println(stderr, "[gba] crashed with exception: ", e.what());
        return EXIT_FAILURE;
    }
    catch (...)
    {
        std::println(stderr, "[gba] crashed with unknown exception");
        return EXIT_FAILURE;
    }
}