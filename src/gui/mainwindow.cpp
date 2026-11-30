#include "mainwindow.hpp"

#include <print>

#include <SDL3/SDL.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_impl_sdl3.h"
#include "libs/imgui/imgui_impl_sdlgpu3.h"


namespace
{
    constexpr int s_windowWidth = 1280;
    constexpr int s_windowHeight = 800;

    ImVec4 clear_color = ImVec4(0.45f, 0.55f, 0.60f, 1.00f);
}

namespace gui
{
    void MainWindow::initializeWindow(const std::string& p_windowName)
    {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
        {
            throw std::runtime_error(std::format("SDL_Init(): {}", SDL_GetError()));
        }

        float contentScale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
        m_sdlWindow = SDL_CreateWindow(
            p_windowName.c_str(),
            static_cast<int>(s_windowWidth * contentScale),
            static_cast<int>(s_windowHeight * contentScale),
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY
        );

        if (m_sdlWindow == nullptr)
        {
            throw std::runtime_error(std::format("SDL_CreateWindow(): {}", SDL_GetError()));
        }

        SDL_SetWindowPosition(m_sdlWindow, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        SDL_ShowWindow(m_sdlWindow);
    }

    void MainWindow::initializeBackend()
    {
        m_gpuDevice = SDL_CreateGPUDevice(
            SDL_GPU_SHADERFORMAT_SPIRV |
            SDL_GPU_SHADERFORMAT_DXIL |
            SDL_GPU_SHADERFORMAT_MSL |
            SDL_GPU_SHADERFORMAT_METALLIB,
            true, // TODO: make conditional if we are compiling for debug/release
            nullptr
        );

        if (m_gpuDevice == nullptr)
        {
            throw std::runtime_error(std::format("SDL_CreateGPUDevice(): {}", SDL_GetError()));
        }

        if (!SDL_ClaimWindowForGPUDevice(m_gpuDevice, m_sdlWindow))
        {
            throw std::runtime_error(std::format("SDL_ClaimWindowForGPUDevice(): {}", SDL_GetError()));
        }
        SDL_SetGPUSwapchainParameters(m_gpuDevice, m_sdlWindow, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, SDL_GPU_PRESENTMODE_VSYNC);

        ImGui_ImplSDL3_InitForSDLGPU(m_sdlWindow);
        ImGui_ImplSDLGPU3_InitInfo initInfo = {};
        initInfo.Device = m_gpuDevice;
        initInfo.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(m_gpuDevice, m_sdlWindow);
        initInfo.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
        initInfo.SwapchainComposition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
        initInfo.PresentMode = SDL_GPU_PRESENTMODE_VSYNC;
        ImGui_ImplSDLGPU3_Init(&initInfo);
    }

    void MainWindow::launchInstance(const std::string& p_windowName)
    {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();

        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

        initializeWindow(p_windowName);
        initializeBackend();

        assert(m_sdlWindow);
        assert(m_gpuDevice);

        bool running = true;
        while (running)
        {
            SDL_Event event;
            while (SDL_PollEvent(&event))
            {
                ImGui_ImplSDL3_ProcessEvent(&event);
                if (event.type == SDL_EVENT_QUIT)
                {
                    running = false;
                }
                else if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(m_sdlWindow))
                {
                    running = false;
                }
            }

            ImGui_ImplSDLGPU3_NewFrame();
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            {
                ImGui::ShowDemoWindow(&running);
            }

            ImGui::Render();
            {
                ImDrawData* drawData = ImGui::GetDrawData();
                bool isMinimized = drawData->DisplaySize.x <= 0.0f || drawData->DisplaySize.y <= 0.0f;

                SDL_GPUCommandBuffer* commandBuffer = SDL_AcquireGPUCommandBuffer(m_gpuDevice);

                SDL_GPUTexture* texture;
                SDL_WaitAndAcquireGPUSwapchainTexture(commandBuffer, m_sdlWindow, &texture, nullptr, nullptr);

                if (texture != nullptr && !isMinimized)
                {
                    ImGui_ImplSDLGPU3_PrepareDrawData(drawData, commandBuffer);

                    SDL_GPUColorTargetInfo target_info = {};
                    target_info.texture = texture;
                    target_info.clear_color = SDL_FColor { clear_color.x, clear_color.y, clear_color.z, clear_color.w };
                    target_info.load_op = SDL_GPU_LOADOP_CLEAR;
                    target_info.store_op = SDL_GPU_STOREOP_STORE;
                    target_info.mip_level = 0;
                    target_info.layer_or_depth_plane = 0;
                    target_info.cycle = false;

                    SDL_GPURenderPass* renderPass = SDL_BeginGPURenderPass(commandBuffer, &target_info, 1, nullptr);
                    ImGui_ImplSDLGPU3_RenderDrawData(drawData, commandBuffer, renderPass);
                    SDL_EndGPURenderPass(renderPass);
                }

                SDL_SubmitGPUCommandBuffer(commandBuffer);
            }
        }

        SDL_WaitForGPUIdle(m_gpuDevice);
        ImGui_ImplSDL3_Shutdown();
        ImGui_ImplSDLGPU3_Shutdown();
        ImGui::DestroyContext();

        SDL_ReleaseWindowFromGPUDevice(m_gpuDevice, m_sdlWindow);
        SDL_DestroyGPUDevice(m_gpuDevice);
        SDL_DestroyWindow(m_sdlWindow);
        SDL_Quit();
    }
}