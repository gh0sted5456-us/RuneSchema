#pragma once

// Resolves USpudSubsystem::LoadGame(const FString& SlotName, bool bClientLoadingListen)
// directly from the reflected UFunction's execLoadGame thunk using Zydis dataflow.
// This is independent of UE4SS headers so it can be unit-tested offline against
// real executable bytes and synthetic MSVC/Clang/Server codegen variants.
#include <Zydis/Zydis.h>
#include <cstdint>
#include <set>
#include <span>
#include <stdexcept>
#include <string>

namespace PS::WorldSpudLoadTarget {

inline uintptr_t ResolveFromExec(uintptr_t start, std::span<const unsigned char> bytes)
{
    if (bytes.empty() || bytes.size() > 2048)
        throw std::runtime_error("Native SPUD LoadGame exec bounds are invalid");

    const auto largest = [](ZydisRegister value) {
        return ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64, value);
    };
    const auto isVolatile = [](ZydisRegister reg) {
        return reg == ZYDIS_REGISTER_RAX || reg == ZYDIS_REGISTER_RCX
            || reg == ZYDIS_REGISTER_RDX || reg == ZYDIS_REGISTER_R8
            || reg == ZYDIS_REGISTER_R9 || reg == ZYDIS_REGISTER_R10
            || reg == ZYDIS_REGISTER_R11;
    };

    std::set<ZydisRegister> contextRegs{ZYDIS_REGISTER_RCX};
    std::set<ZydisRegister> stackAddrRegs;
    std::set<int64_t> contextSpills;
    bool rspValid = true;
    int64_t rspDelta = 0;
    bool r8Written = false;
    uintptr_t found = 0;
    bool ended = false;

    const auto recordCandidate = [&](uintptr_t target) {
        if (!target) return;
        if (found && found != target)
            throw std::runtime_error("Native SPUD LoadGame call target is ambiguous");
        found = target;
    };

    for (size_t offset = 0; offset < bytes.size();) {
        const auto at = start + offset;
        ZydisDisassembledInstruction step{};
        if (!ZYAN_SUCCESS(ZydisDisassembleIntel(
                ZYDIS_MACHINE_MODE_LONG_64, at, bytes.data() + offset, bytes.size() - offset, &step)))
            throw std::runtime_error("Native SPUD LoadGame exec decode failed");

        const auto branchTarget = [&]() -> uintptr_t {
            ZyanU64 value = 0;
            if (step.operands[0].type != ZYDIS_OPERAND_TYPE_IMMEDIATE
                || !ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&step.info, &step.operands[0], at, &value)))
                return 0;
            return static_cast<uintptr_t>(value);
        };

        const auto mnemonic = step.info.mnemonic;
        if (mnemonic == ZYDIS_MNEMONIC_CALL) {
            if (contextRegs.contains(ZYDIS_REGISTER_RCX)
                && stackAddrRegs.contains(ZYDIS_REGISTER_RDX)
                && r8Written) {
                const auto target = branchTarget();
                if (!target)
                    throw std::runtime_error("Native SPUD LoadGame call is indirect");
                recordCandidate(target);
            }
            for (auto it = contextRegs.begin(); it != contextRegs.end();)
                it = isVolatile(*it) ? contextRegs.erase(it) : std::next(it);
            for (auto it = stackAddrRegs.begin(); it != stackAddrRegs.end();)
                it = isVolatile(*it) ? stackAddrRegs.erase(it) : std::next(it);
            r8Written = false;
            offset += step.info.length;
            continue;
        }

        if (mnemonic == ZYDIS_MNEMONIC_JMP) {
            const auto target = branchTarget();
            if (target && (target < start || target - start >= bytes.size())) {
                if (contextRegs.contains(ZYDIS_REGISTER_RCX)
                    && stackAddrRegs.contains(ZYDIS_REGISTER_RDX)
                    && r8Written) {
                    recordCandidate(target);
                }
                ended = true;
                break;
            }
            offset += step.info.length;
            continue;
        }

        if (mnemonic == ZYDIS_MNEMONIC_RET) {
            ended = true;
            break;
        }

        // Track RSP adjustments so stack spills of Context (e.g., mov [rsp+disp], rcx) remain canonical.
        if (mnemonic == ZYDIS_MNEMONIC_PUSH && rspValid) {
            rspDelta -= 8;
        } else if (mnemonic == ZYDIS_MNEMONIC_POP && rspValid) {
            rspDelta += 8;
        } else if ((mnemonic == ZYDIS_MNEMONIC_SUB || mnemonic == ZYDIS_MNEMONIC_ADD)
            && step.info.operand_count_visible >= 2
            && step.operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER
            && largest(step.operands[0].reg.value) == ZYDIS_REGISTER_RSP
            && step.operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            if (rspValid) {
                const auto imm = step.operands[1].imm.is_signed
                    ? static_cast<int64_t>(step.operands[1].imm.value.s)
                    : static_cast<int64_t>(step.operands[1].imm.value.u);
                rspDelta += (mnemonic == ZYDIS_MNEMONIC_ADD) ? imm : -imm;
            }
        } else if (mnemonic == ZYDIS_MNEMONIC_LEA
            && step.info.operand_count_visible >= 2
            && step.operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER
            && largest(step.operands[0].reg.value) == ZYDIS_REGISTER_RSP
            && step.operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY
            && step.operands[1].mem.base == ZYDIS_REGISTER_RSP
            && step.operands[1].mem.index == ZYDIS_REGISTER_NONE) {
            if (rspValid && step.operands[1].mem.disp.has_displacement)
                rspDelta += step.operands[1].mem.disp.value;
        }

        // Track stack spill stores: mov [rsp+disp], reg64
        if (mnemonic == ZYDIS_MNEMONIC_MOV
            && step.info.operand_count_visible >= 2
            && step.operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY
            && step.operands[0].size == 64
            && step.operands[0].mem.base == ZYDIS_REGISTER_RSP
            && step.operands[0].mem.index == ZYDIS_REGISTER_NONE
            && rspValid) {
            const int64_t slot = rspDelta
                + (step.operands[0].mem.disp.has_displacement ? step.operands[0].mem.disp.value : 0);
            if (step.operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER
                && step.operands[1].size == 64
                && contextRegs.contains(largest(step.operands[1].reg.value))) {
                contextSpills.insert(slot);
            } else {
                contextSpills.erase(slot);
            }
        }

        // Track register writes.
        for (unsigned i = 0; i < step.info.operand_count_visible; ++i) {
            const auto& op = step.operands[i];
            if (op.type != ZYDIS_OPERAND_TYPE_REGISTER || !(op.actions & ZYDIS_OPERAND_ACTION_MASK_WRITE))
                continue;
            const auto dst = largest(op.reg.value);
            if (dst == ZYDIS_REGISTER_RSP
                && mnemonic != ZYDIS_MNEMONIC_PUSH && mnemonic != ZYDIS_MNEMONIC_POP
                && mnemonic != ZYDIS_MNEMONIC_SUB && mnemonic != ZYDIS_MNEMONIC_ADD
                && !(mnemonic == ZYDIS_MNEMONIC_LEA && step.operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY
                     && step.operands[1].mem.base == ZYDIS_REGISTER_RSP
                     && step.operands[1].mem.index == ZYDIS_REGISTER_NONE)) {
                rspValid = false;
                contextSpills.clear();
            }
            if (dst == ZYDIS_REGISTER_R8)
                r8Written = true;

            if (i == 0 && mnemonic == ZYDIS_MNEMONIC_MOV && op.size == 64
                && step.info.operand_count_visible >= 2) {
                if (step.operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER && step.operands[1].size == 64) {
                    const auto src = largest(step.operands[1].reg.value);
                    if (contextRegs.contains(src)) contextRegs.insert(dst);
                    else contextRegs.erase(dst);
                    if (stackAddrRegs.contains(src)) stackAddrRegs.insert(dst);
                    else stackAddrRegs.erase(dst);
                    continue;
                }
                if (step.operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY
                    && step.operands[1].size == 64
                    && step.operands[1].mem.base == ZYDIS_REGISTER_RSP
                    && step.operands[1].mem.index == ZYDIS_REGISTER_NONE
                    && rspValid) {
                    const int64_t slot = rspDelta
                        + (step.operands[1].mem.disp.has_displacement ? step.operands[1].mem.disp.value : 0);
                    if (contextSpills.contains(slot)) contextRegs.insert(dst);
                    else contextRegs.erase(dst);
                    stackAddrRegs.erase(dst);
                    continue;
                }
            }

            if (i == 0 && mnemonic == ZYDIS_MNEMONIC_LEA && op.size == 64
                && step.info.operand_count_visible >= 2
                && step.operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY
                && step.operands[1].mem.index == ZYDIS_REGISTER_NONE
                && (step.operands[1].mem.base == ZYDIS_REGISTER_RSP
                    || step.operands[1].mem.base == ZYDIS_REGISTER_RBP)) {
                stackAddrRegs.insert(dst);
                contextRegs.erase(dst);
                continue;
            }

            contextRegs.erase(dst);
            stackAddrRegs.erase(dst);
        }

        offset += step.info.length;
    }

    if (!ended || !found)
        throw std::runtime_error("Native SPUD LoadGame call target was not found in execLoadGame");
    return found;
}

} // namespace PS::WorldSpudLoadTarget
