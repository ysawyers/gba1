#pragma once

#include <string_view>


struct SDL_Window;
struct SDL_GPUDevice;

namespace gui
{
    class MainWindow
    {
    public:
        MainWindow() : m_sdlWindow(nullptr), m_gpuDevice(nullptr) {};

        void launchInstance(const std::string& p_windowName);

    private:
        void initializeWindow(const std::string& p_windowName);

        void initializeBackend();

    private:
        SDL_Window* m_sdlWindow;

        SDL_GPUDevice* m_gpuDevice;
    };
}