#pragma once

#include <string>

#include "cpu.hpp"


namespace emulator
{
    class Disassembler
    {
    public:
        std::string translateARM(std::uint32_t p_instr)
        {
            return "";
        }

        std::string translateThumb(std::uint16_t p_instr)
        {
            return "";
        }

    private:
        // static constexpr auto m_armLUT = CPU::ARMTable_t<Disassembler>;
    };
}