#pragma once


namespace emulator
{
    class Emulator;
}

namespace gui
{
    class Debugger
    {
    public:
        Debugger(emulator::Emulator& p_emulator) : m_emulator(p_emulator) {};

        void openWindow();

    private:
        emulator::Emulator& m_emulator;
    };
}