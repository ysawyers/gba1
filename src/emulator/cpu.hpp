#pragma once

#include <array>
#include <cassert>
#include <cstdint>
#include <print>
#include <ranges>

#include "memory.hpp"


namespace emulator
{
    class Disassembler;

    class CPU
    {
        friend Disassembler;

    public:
        CPU(Memory& p_memory) : m_memory(p_memory), m_regSet(), m_pipeline() {}

        int tick() noexcept
        {
            // ...
            m_regSet[15] &= ~1;

            if (thumbEnabled())
            {
                assert(false && "TODO: handle thumb instructions");
            }
            else
            {
                auto instr = fetch<std::uint32_t>();

                std::uint32_t cond = instr >> 28;
                std::uint32_t flags = m_regSet.m_cpsr >> 28;

                if (m_condLUT[cond][flags])
                {
                    std::uint16_t hash = ((instr >> 16) & 0xFF0) | ((instr >> 4) & 0x00F);

                    auto instrHandler = m_armLUT[hash];
                    if (instrHandler == nullptr) [[unlikely]]
                    {
                        // undefined instruction, abort immediately
                        std::println("unhandled instruction: address({:08x}) opcode({:08x})", m_regSet[15] - 8, instr);
                        assert(false && "new instruction!");
                        return -1;
                    }

                    // go go go!
                    return (this->*instrHandler)(instr);
                }
                else
                {
                    m_regSet[15] += 4;
                }
            }

            return 1;
        }

        void reset() noexcept
        {
            m_regSet = {};
            flushPipeline<std::uint32_t>();
        }

    private:
        enum class ShiftType
        {
            LSL,
            LSR,
            ASR,
            ROR
        };

        std::uint32_t ror(std::uint32_t p_operand, std::uint32_t p_shiftAmount) const noexcept
        {
            return (p_operand >> (p_shiftAmount & 31)) | (p_operand << ((-p_shiftAmount) & 31));
        }

        template <ShiftType t_shiftType, bool t_regImmShift>
        bool barrelShifter(std::uint32_t& p_operand, std::uint32_t p_shiftAmount) const noexcept
        {
            switch (t_shiftType)
            {
                case ShiftType::LSL: // logical shift left
                {
                    assert(false && "TODO: LSL");
                    break;
                }
                case ShiftType::LSR: // logical shift right
                {
                    assert(false && "TODO: LSR");
                    break;
                }
                case ShiftType::ASR: // arithmetic shift right
                {
                    assert(false && "TODO: ASR");
                    break;
                }
                case ShiftType::ROR: // rotate right
                {
                    if constexpr (t_regImmShift)
                    {
                        if (p_shiftAmount == 0)
                        {
                            // rotate right extended (RRX)
                            bool carryOut = p_operand & 1;
                            p_operand = (static_cast<std::uint32_t>(flagC()) << 31) | (p_operand >> 1);
                            return carryOut;
                        }
                    }
                    else
                    {
                        p_operand = ror(p_operand, p_shiftAmount);
                        return p_operand >> 31;
                    }
                }
            }
        }

        template <typename t_width>
        t_width fetch() noexcept
        {
            /*
                the PC is always +8/+4 due to pipelining so PC increment should not happen
                yet; it will occur after this instruction is executed
            */
            t_width instr = m_pipeline[0];
            m_pipeline[0] = m_pipeline[1];
            m_pipeline[1] = m_memory.read<t_width, true>(m_regSet[15]);
            return instr;
        }

        template <typename t_width>
        void flushPipeline() noexcept
        {
            /*
                the pipeline is cleared and replaced with 2 fetched instructions to keep
                the PC at +8/+4
            */
            m_pipeline[0] = fetch<t_width>();
            m_regSet[15] += sizeof(t_width);
            m_pipeline[1] = fetch<t_width>();
            m_regSet[15] += sizeof(t_width);
        }

        bool thumbEnabled() const noexcept
        {
            return (m_regSet.m_cpsr >> 5) & 1;
        }

        bool flagC() const noexcept
        {
            return (m_regSet.m_cpsr >> 29) & 1;
        }

        // https://mgba-emu.github.io/gbatek/#branch-and-branch-with-link-b-bl-blx_imm
        template <bool t_bl>
        int branch(std::uint32_t p_instr) noexcept
        {
            assert(((p_instr >> 25) & 7) == 0b101 && "decoder bug");

            if constexpr (t_bl)
            {
                m_regSet[14] = m_regSet[15] - 4;
            }
            m_regSet[15] += (p_instr & 0xFFFFFF) * 4;

            // PC update, flush pipeline
            flushPipeline<std::uint32_t>();
            return 1;
        }

        // https://mgba-emu.github.io/gbatek/#opcode-format-5
        template <bool t_pre, bool t_up, bool t_psr, bool t_wb, bool t_load>
        int blockDataTransfer(std::uint32_t p_instr) noexcept
        {
            assert(((p_instr >> 25) & 7) == 0b100 && "decoder bug");

            int rn = (p_instr >> 16) & 0xF;
            auto transferList = static_cast<std::uint16_t>(p_instr);

            assert(rn != 15 && "r15 should not be used as the base register in any LDM or STM instruction");

            /*
                when r15 is present in the transfer list the value is PC+12 so PC increment
                has already occured before the execute stage is complete
            */
            m_regSet[15] += 4;

            int numTransfers = std::popcount(transferList);
            if (numTransfers == 0)
            {
                assert(false && "empty transfer list edge case");
            }

            std::uint32_t writebackAddr;
            std::uint32_t baseAddr;

            if constexpr (t_up)
            {
                writebackAddr = m_regSet[rn] + numTransfers * 4;
                baseAddr = m_regSet[rn];
            }
            else
            {
                writebackAddr = m_regSet[rn] - numTransfers * 4;
                /*
                    the highest register in the transfer list is ALWAYS written last so when
                    decrementing transfers start from the modified value of the base register
                    and increment up
                */
                baseAddr = writebackAddr;
            }

            int reg = std::countr_zero(transferList);
            bool pcTransfer = transferList >> 15;

            if constexpr (t_load)
            {
                // LDM (load from memory)

                if constexpr (t_wb)
                {
                    /*
                        LDM will always overwrite the updated base register if it's in the transfer
                        list so the base register is updated before the load is initiated
                    */
                    m_regSet[rn] = writebackAddr;
                }

                do
                {
                    if constexpr (t_pre)
                    {
                        baseAddr += 4;
                        m_regSet[reg] = m_memory.read<std::uint32_t>(baseAddr & ~3);
                    }
                    else
                    {
                        m_regSet[reg] = m_memory.read<std::uint32_t>(baseAddr & ~3);
                        baseAddr += 4;
                    }
                    transferList &= transferList - 1;
                    reg = std::countr_zero(transferList);
                }
                while (reg != std::numeric_limits<decltype(transferList)>::digits);

                if constexpr (t_psr)
                {
                    if (pcTransfer)
                    {
                        assert(((m_regSet.spsr() >> 4) & 1) == 1 && "LDM invalid mode change");

                        // T bit must be preserved -- BX can only change CPU state
                        m_regSet.m_cpsr = m_regSet.spsr() & ~0x00000020;
                    }
                }
            }
            else
            {
                // STM (store to memory)

                if constexpr (t_psr)
                {
                    if (pcTransfer)
                    {
                        assert(!t_wb && "base writeback should not be used with STM and r15 in the transferList (S=1)");

                        assert(false && "TODO: STM user bank transfer");
                    }
                }

                if constexpr (t_wb)
                {
                    /*
                        if the first register transferred is the same as the base register the unmodified
                        value will be written to memory -- all subsequent writes will write the modified
                        value
                    */
                    if (reg == rn)
                    {
                        if constexpr (t_pre)
                        {
                            baseAddr += 4;
                            m_memory.write<std::uint32_t>(baseAddr & ~3, m_regSet[rn]);
                        }
                        else
                        {
                            m_memory.write<std::uint32_t>(baseAddr & ~3, m_regSet[rn]);
                            baseAddr += 4;
                        }
                        transferList &= transferList - 1;
                        reg = std::countr_zero(transferList);
                    }
                    m_regSet[rn] = writebackAddr;
                }

                while (reg != std::numeric_limits<decltype(transferList)>::digits)
                {
                    if constexpr (t_pre)
                    {
                        baseAddr += 4;
                        m_memory.write<std::uint32_t>(baseAddr & ~3, m_regSet[reg]);
                    }
                    else
                    {
                        m_memory.write<std::uint32_t>(baseAddr & ~3, m_regSet[reg]);
                        baseAddr += 4;
                    }
                    transferList &= transferList - 1;
                    reg = std::countr_zero(transferList);
                }
            }

            if (pcTransfer)
            {
                if constexpr (t_load)
                {
                    // PC update, flush pipeline
                    flushPipeline<std::uint32_t>();
                }
                else if constexpr (t_psr)
                {
                    assert(false && "TODO: reset from user bank transfer mode");
                }
            }
            else
            {
                m_regSet[15] += 4;
            }
            return 1;
        }

        // https://mgba-emu.github.io/gbatek/#opcode-format
        template <bool t_imm, int t_opcode, bool t_S, ShiftType t_shiftType, bool t_regShift>
        int dataProcessing(std::uint32_t p_instr) noexcept
        {
            assert(((p_instr >> 26) & 3) == 0 && "decoder bug");

            int rn = (p_instr >> 16) & 0xF;
            int rd = (p_instr >> 12) & 0xF;

            std::uint32_t op2;
            bool carryOut;

            if constexpr (t_imm)
            {
                op2 = p_instr & 0xFF;
                carryOut = barrelShifter<ShiftType::ROR, false>(op2, ((p_instr >> 8) & 0xF) * 2);
            }
            else
            {
                assert(false && "handle non immediate ALU");
            }

            // TODO: flags are not set if rd == 15
            // TODO: If a register is used to specify the shift amount the PC will be 12 bytes ahead.

            switch (t_opcode)
            {
                case 0x0:
                {
                    assert(false && "TODO: AND");
                    break;
                }
                case 0x1:
                {
                    assert(false && "TODO: EOR");
                    break;
                }
                case 0x2:
                {
                    assert(false && "TODO: SUB");
                    break;
                }
                case 0x3:
                {
                    assert(false && "TODO: RSB");
                    break;
                }
                case 0x4:
                {
                    assert(false && "TODO: ADD");
                    break;
                }
                case 0x5:
                {
                    assert(false && "TODO: ADC");
                    break;
                }
                case 0x6:
                {
                    assert(false && "TODO: SBC");
                    break;
                }
                case 0x7:
                {
                    assert(false && "TODO: RSC");
                    break;
                }
                case 0x8:
                {
                    static_assert(t_opcode != 0x8 || (t_S && "decoder bug"));
                    assert(rd == 0 && "decoder bug");

                    assert(false && "TODO: TST");
                    break;
                }
                case 0x9:
                {
                    static_assert(t_opcode != 0x9 || (t_S && "decoder bug"));
                    assert(rd == 0 && "decoder bug");

                    assert(false && "TODO: TEQ");
                    break;
                }
                case 0xA:
                {
                    static_assert(t_opcode != 0xA || (t_S && "decoder bug"));
                    assert(rd == 0 && "decoder bug");

                    assert(false && "TODO: CMP");
                    break;
                }
                case 0xB:
                {
                    static_assert(t_opcode != 0xB || (t_S && "decoder bug"));
                    assert(rd == 0 && "decoder bug");

                    assert(false && "TODO: CMN");
                    break;
                }
                case 0xC:
                {
                    assert(false && "TODO: ORR");
                    break;
                }
                case 0xD: // MOV (move) ; Rd = Op2
                {
                    assert(rn == 0 && "decoder bug");

                    m_regSet[rd] = op2;
                    break;
                }
                case 0xE:
                {
                    assert(false && "TODO: BIC");
                    break;
                }
                case 0xF:
                {
                    assert(rn == 0 && "decoder bug");

                    assert(false && "TODO: MVN");
                    break;
                }
            }

            if (rd == 15)
            {
                if constexpr (t_S)
                {
                    assert((m_regSet.m_cpsr & 0x1F) != 0x10 && "data processing PSR transfer should NOT be used in User mode");

                    assert(false && "TODO");
                }
                // PC update, flush pipeline
                flushPipeline<std::uint32_t>();
            }
            else
            {
                m_regSet[15] += 4;
            }
            return 1;
        }

        // https://mgba-emu.github.io/gbatek/#opcode-format-2
        template <bool t_imm, bool t_spsr, bool t_opcode>
        int psrTransfer(std::uint32_t p_instr) noexcept
        {
            assert(((p_instr >> 26) & 3) == 0 && "decoder bug");
            assert(((p_instr >> 23) & 3) == 0b10 && "decoder bug");
            assert(((p_instr >> 20) & 1) == 0 && "decoder bug");

            if constexpr (t_opcode)
            {
                // Move to Status Register (MSR)

                assert(((p_instr >> 12) & 0xF) == 0b1111);

                bool writeFlags = (p_instr >> 19) & 1;
                bool writeControl = (p_instr >> 16) & 1;
                std::uint32_t operand;

                if constexpr (t_imm)
                {
                    operand = ror(p_instr & 0xFF, ((p_instr >> 8) & 0xF) * 2);
                }
                else
                {
                    assert(((p_instr >> 4) & 0xFF) == 0 && "decoder bug");
                    assert((p_instr & 0xF) != 15 && "r15 must NOT be specified as a source register");

                    operand = m_regSet[p_instr & 0xF];
                }

                std::uint32_t& psr = t_spsr ? m_regSet.spsr() : m_regSet.m_cpsr;

                if (writeFlags)
                {
                    psr &= ~0xF0000000;
                    psr |= operand & 0xF0000000;
                }

                if (writeControl && (m_regSet.m_cpsr & 0x1F) != 0x10)
                {
                    // control bits can only be written to in non User mode
                    assert(((psr >> 4) & 1) == 1 && "invalid PSR mode bits");

                    if constexpr (t_spsr)
                    {
                        psr &= ~0x000000FF;
                        psr |= operand & 0x000000FF;
                    }
                    else
                    {
                        // T bit in CPSR must be preserved -- BX can only change CPU state
                        psr &= ~0x000000DF;
                        psr |= operand & 0x000000DF;
                    }
                }
            }
            else
            {
                // ... (MRS)

                static_assert(t_imm == 0 && "decoder bug");
                assert((p_instr & 0xFFF) == 0 && "decoder bug");
                assert(((p_instr >> 16) & 0xF) == 0b1111 && "decoder bug");

                assert(false && "TODO: MRS");
            }

            m_regSet[15] += 4;
            return 1;
        }

        template <bool t_pre, bool t_up, bool t_imm, bool t_wb, bool t_load, int t_opcode>
        int memoryDataTransfer(std::uint32_t p_instr) noexcept
        {
            static_assert(t_opcode != 0 && "decoder bug");
            static_assert(t_pre == 1 || (t_wb == 0 && "decoder bug"));
            assert(((p_instr >> 25) & 7) == 0 && "decoder bug");
            assert(((p_instr >> 7) & 1) == 1 && "decoder bug");
            assert(((p_instr >> 4) & 1) == 1 && "decoder bug");

            int rd = (p_instr >> 12) & 0xF;
            int rn = (p_instr >> 16) & 0xF;

            assert(rn != 15 || (t_wb == 0 && "writeback must NOT be specified if r15 is specified as the base register"));

            // if rn==15 the result should be PC+8
            std::uint32_t baseAddr = m_regSet[rn];
            std::uint32_t offset;

            if constexpr (t_imm)
            {
                offset = ((p_instr >> 4) & 0xF0) | (p_instr & 0xF);
            }
            else
            {
                assert(((p_instr >> 8) & 0xF) == 0 && "decoder bug");
                assert((p_instr & 0xF) != 15 && "r15 must NOT be specified as the register offset");

                offset = m_regSet[p_instr & 0xF];
            }

            bool pcTransfer = false;

            // incremented early so if rd==15 the result will be PC+12
            m_regSet[15] += 4;

            (void)baseAddr;

            if constexpr (t_load)
            {
                switch (t_opcode)
                {
                    case 1:
                    {
                        assert(false && "LDRH");
                        break;
                    }
                    case 2:
                    {
                        assert(false && "LDRSB");
                        break;
                    }
                    case 3:
                    {
                        assert(false && "LDRSH");
                        break;
                    }
                }
                pcTransfer = rd == 15;
            }
            else
            {
                switch (t_opcode)
                {
                    case 1:
                    {
                        assert(false && "STRH");
                        break;
                    }
                    case 2:
                    {
                        assert(false && "LDRD");
                        pcTransfer = rd == 15;
                        break;
                    }
                    case 3:
                    {
                        assert(false && "STRD");
                        break;
                    }
                }
            }

            if (pcTransfer)
            {
                // PC update, flush pipeline
                flushPipeline<std::uint32_t>();
            }
            return 1;
        }

        // https://mgba-emu.github.io/gbatek/#opcode-format-3
        template <
            bool t_regShiftedImm,
            bool t_pre,
            bool t_up,
            bool t_byteTransfer,
            bool t_wb,
            bool t_load,
            ShiftType t_shiftType
        >
        int singleDataTransfer(std::uint32_t p_instr) noexcept
        {
            static_assert(t_pre == 1 || (t_wb == 0 && "decoder bug"));
            assert(((p_instr >> 26) & 3) == 0b01 && "decoder bug");

            int rn = (p_instr >> 16) & 0xF;
            int rd = (p_instr >> 12) & 0xF;

            assert(rn != 15 || (t_wb == 0 && "writeback must NOT be specified if r15 is specified as the base register"));

            // if rn==15 the result should be PC+8
            std::uint32_t baseAddr = m_regSet[rn];
            std::uint32_t offset;

            if constexpr (t_regShiftedImm)
            {
                assert(((p_instr >> 4) & 1) == 0 && "decoder bug");
                // TODO: use barrel shifter here
                // TODO: rm (shifted register) should NOT be r15
                // TODO:  a post-indexed LDR or STR where Rm is the same register as Rn should not be used.
                assert(false && "register shifted immediate single data transfer");
            }
            else
            {
                offset = p_instr & 0xFFF;
            }

            std::uint32_t transferAddr = baseAddr;
            bool pcTransfer = false;

            if constexpr (t_pre)
            {
                transferAddr = t_up ? transferAddr + offset : transferAddr - offset;
            }

            // incremented early so if rd==15 the result will be PC+12
            m_regSet[15] += 4;

            if constexpr (t_load)
            {
                if constexpr (t_byteTransfer)
                {
                    assert(false && "LDR byte transfer");
                }
                else
                {
                    // https://mgba-emu.github.io/gbatek/#mis-aligned-ldrswp-rotated-read
                    m_regSet[rd] = ror(m_memory.read<std::uint32_t>(transferAddr & ~3), (transferAddr & 3) * 8);
                }
                pcTransfer = rd == 15;
            }
            else
            {
                if constexpr (t_byteTransfer)
                {
                    assert(false && "STR byte transfer");
                }
                else
                {
                    assert(false && "STR");
                }
            }

            // when post-indexing is enabled writeback ALWAYS occurs
            if constexpr (t_wb || !t_pre)
            {
                if constexpr (t_pre)
                {
                    // writeback address has already been computed
                    m_regSet[rn] = transferAddr;
                }
                else
                {
                    m_regSet[rn] = t_up ? baseAddr + offset : baseAddr - offset;
                }
            }

            if (pcTransfer)
            {
                // PC update, flush pipeline
                flushPipeline<std::uint32_t>();
            }
            return 1;
        }

    private:
        class RegisterSet
        {
        public:
            RegisterSet() : m_cpsr(0x0000001F), m_banks(), m_bank(USR)
            {
                // r0-r12 and LR is indeterminate

                // initialize SP
                m_banks[USR].m_regs[13] = 0x03007F00;
                m_banks[IRQ].m_regs[13] = 0x03007FA0;
                m_banks[SVC].m_regs[13] = 0x03007FE0;

                // initialize PC
                m_banks[USR].m_regs[15] = 0x08000000;
            }

            std::uint32_t& spsr() noexcept
            {
                if ((m_cpsr & 0x1F) == 0x1F || (m_cpsr & 0x1F) == 0x10)
                {
                    // in User and System mode no SPSR exists
                    return m_cpsr;
                }
                return m_banks[m_bank].m_spsr;
            }

            std::uint32_t& operator[](int p_reg) noexcept
            {
                return m_banks[m_bank].m_regs[p_reg];
            }

        public:
            // https://mgba-emu.github.io/gbatek/#current-program-status-register-cpsr
            std::uint32_t m_cpsr;

        private:
            // https://gbadev.net/gbadoc/cpu.html#processor-modes
            enum Bank
            {
                USR, // SYS
                FIQ,
                SVC,
                ABT,
                IRQ,
                UND
            };

            struct RegisterFile
            {
                std::array<std::uint32_t, 16> m_regs{};
                std::uint32_t m_spsr{};
            };

            // https://mgba-emu.github.io/gbatek/#overview-11
            std::array<RegisterFile, 6> m_banks;

            // index associated with the current mode in cpsr used to access the proper bank
            Bank m_bank;
        };

        Memory& m_memory;

        RegisterSet m_regSet;

        std::array<std::uint32_t, 2> m_pipeline;

        ///////////////////////////////////////
        // === precompiled lookup tables === //
        //////////////////////////////////////

        // TODO: investigate weird warning propogation on constexpr for range-based variable
        #pragma GCC diagnostic push
        #pragma GCC diagnostic ignored "-Wshadow"

        template <typename T>
        using ARMTable_t = decltype([]() consteval
        {
            std::array<int(T::*)(std::uint32_t), 4096> lut{};

            /*
                original instruction: 32 bits
                31 30 29 28 27 26 25 24 23 22 21 20 19 18 17 16 15 14 13 12 11 10 9 8 7 6 5 4 3 2 1 0

                hash: 12 bits
                27 26 25 24 23 22 21 20 7 6 5 4
            */
            template for (constexpr std::uint16_t hash : std::ranges::views::iota(0, 4096))
            {
                // TODO: constexpr switch in C++29 ;-;

                if constexpr ((hash >> 9) == 0b000)
                {
                    if constexpr ((hash & 0x1D) == 0b11101)
                    {
                        if constexpr ((((hash >> 8) & 1) == 1) || (((hash >> 5) & 1) == 0))
                        {
                            lut[hash] = &T::template memoryDataTransfer<
                                (hash >> 8) & 1,
                                (hash >> 7) & 1,
                                (hash >> 6) & 1,
                                (hash >> 5) & 1,
                                (hash >> 4) & 1,
                                (hash >> 1) & 3
                            >;
                        }
                    }
                    else if constexpr ((hash & 0xF) == 0b1011)
                    {
                        if constexpr ((((hash >> 8) & 1) == 1) || (((hash >> 5) & 1) == 0))
                        {
                            lut[hash] = &T::template memoryDataTransfer<
                                (hash >> 8) & 1,
                                (hash >> 7) & 1,
                                (hash >> 6) & 1,
                                (hash >> 5) & 1,
                                (hash >> 4) & 1,
                                (hash >> 1) & 3
                            >;
                        }
                    }
                    else if constexpr (((hash >> 7) & 3) == 0b10)
                    {
                        if constexpr (((hash >> 4) & 3) == 0b00)
                        {
                            if constexpr ((hash & 0xF) == 0b0000)
                            {
                                lut[hash] = &T::template psrTransfer<
                                    (hash >> 9) & 1,
                                    (hash >> 6) & 1,
                                    (hash >> 5) & 1
                                >;
                            }
                            else if constexpr ((hash & 0xF) == 0b1001)
                            {
                                // TODO: SWP
                            }
                        }
                        else if constexpr (((hash >> 4) & 3) == 0b10 && (hash & 0xF) == 0b0000)
                        {
                            lut[hash] = &T::template psrTransfer<
                                (hash >> 9) & 1,
                                (hash >> 6) & 1,
                                (hash >> 5) & 1
                            >;
                        }
                    }
                }
                else if constexpr ((hash >> 9) == 0b001)
                {
                    if constexpr (((hash >> 7) & 3) == 0b10)
                    {
                        if constexpr (((hash >> 4) & 3) == 0b10)
                        {
                            lut[hash] = &T::template psrTransfer<
                                (hash >> 9) & 1,
                                (hash >> 6) & 1,
                                (hash >> 5) & 1
                            >;
                        }
                        else if constexpr (((hash >> 4) & 3) == 0b00)
                        {
                            // undefined instruction
                            lut[hash] = nullptr;
                        }
                        else
                        {
                            lut[hash] = &T::template dataProcessing<
                                (hash >> 9) & 1,
                                (hash >> 5) & 0xF,
                                (hash >> 4) & 1,
                                static_cast<ShiftType>((hash >> 1) & 0x3),
                                hash & 1
                            >;
                        }
                    }
                    else
                    {
                        lut[hash] = &T::template dataProcessing<
                            (hash >> 9) & 1,
                            (hash >> 5) & 0xF,
                            (hash >> 4) & 1,
                            static_cast<ShiftType>((hash >> 1) & 0x3),
                            hash & 1
                        >;
                    }
                }
                else if constexpr ((hash >> 9) == 0b010)
                {
                    if constexpr ((((hash >> 8) & 1) == 1) || (((hash >> 5) & 1) == 0))
                    {
                        lut[hash] = &T::template singleDataTransfer<
                            (hash >> 9) & 1,
                            (hash >> 8) & 1,
                            (hash >> 7) & 1,
                            (hash >> 6) & 1,
                            (hash >> 5) & 1,
                            (hash >> 4) & 1,
                            static_cast<ShiftType>((hash >> 1) & 3)
                        >;
                    }
                }
                else if constexpr ((hash >> 9) == 0b011 && (hash & 1) == 0)
                {
                    if constexpr ((((hash >> 8) & 1) == 1) || (((hash >> 5) & 1) == 0))
                    {
                        lut[hash] = &T::template singleDataTransfer<
                            (hash >> 9) & 1,
                            (hash >> 8) & 1,
                            (hash >> 7) & 1,
                            (hash >> 6) & 1,
                            (hash >> 5) & 1,
                            (hash >> 4) & 1,
                            static_cast<ShiftType>((hash >> 1) & 3)
                        >;
                    }
                }
                else if constexpr ((hash >> 9) == 0b100)
                {
                    lut[hash] = &T::template blockDataTransfer<
                        (hash >> 8) & 1,
                        (hash >> 7) & 1,
                        (hash >> 6) & 1,
                        (hash >> 5) & 1,
                        (hash >> 4) & 1
                    >;
                }
                else if constexpr ((hash >> 9) == 0b101)
                {
                    lut[hash] = &T::template branch<(hash >> 8) & 1>;
                }
            }

            return lut;
        });

        static constexpr auto m_armLUT = ARMTable_t<CPU>{}();

        static constexpr auto m_thumbLUT = ([]()
        {
            std::array<int(CPU::*)(std::uint32_t), 1024> lut;

            template for (constexpr std::uint16_t hash : std::ranges::views::iota(0, 1024))
            {
                lut[hash] = nullptr;
            }

            return lut;
        })();

        #pragma GCC diagnostic pop

        static constexpr auto m_condLUT = ([]()
        {
            std::array<std::array<bool, 16>, 16> lut;

            for (std::uint8_t flags = 0; flags < 16; flags++)
            {
                bool v = flags & 1;
                bool c = (flags >> 1) & 1;
                bool z = (flags >> 2) & 1;
                bool n = (flags >> 3) & 1;

                lut[0b0000][flags] = z;
                lut[0b0001][flags] = !z;
                lut[0b0010][flags] = c;
                lut[0b0011][flags] = !c;
                lut[0b0100][flags] = n;
                lut[0b0101][flags] = !n;
                lut[0b0110][flags] = v;
                lut[0b0111][flags] = !v;
                lut[0b1000][flags] = c & !z;
                lut[0b1001][flags] = !c | z;
                lut[0b1010][flags] = n == v;
                lut[0b1011][flags] = n ^ v;
                lut[0b1100][flags] = !z & (n == v);
                lut[0b1101][flags] = z | (n ^ v);
                lut[0b1110][flags] = true;

                // never (ARMv1,v2 only) (Reserved ARMv3 and up)
                lut[0b1111][flags] = false;
            }

            return lut;
        })();
    };
}