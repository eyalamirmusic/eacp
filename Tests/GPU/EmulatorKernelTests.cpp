#include "CpuCrossCheck.h"

#include <eacp/GPU/Codegen/ShaderEmitter.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <string>

// The shape of an interpreter kernel - a CPU emulator stepping a program held
// in a buffer - with every piece of it the EDSL has to carry at once: the
// machine's state in workgroup memory, flattened into u32 words with a named
// offset per field (a float and a signed field bitcast in and out), helper
// functions that read and assign that state and module variables without
// being passed them, an opcode switch whose cases are gathered at runtime,
// u32 bit operations and selects of every family, buffer atomics, and a fetch
// loop that continues and breaks. Each thread runs the same program from its
// own registers; the GPU, the CPU executor and a plain C++ interpreter below
// must agree word for word.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CrossChecks;

namespace EmulatorKernelTests
{
namespace
{
constexpr auto groupWidth = 8;
constexpr auto threadCount = 32;
constexpr auto maxSteps = 256u;

// One lane's machine, flattened: WGSL's
//   struct Hot { regs: array<u32, 8>, ip: u32, flags: u32, acc: f32,
//                seg: i32, halted: u32 }
// as consecutive u32 words of a shared<UInt> array. A field is a constant
// offset from the lane's base; acc and seg are stored as their bits.
enum Field : unsigned
{
    regs = 0,
    ip = 8,
    flags = 9,
    acc = 10,
    seg = 11,
    halted = 12,
    stateWords = 13
};

constexpr auto scratchWords = 4u;
constexpr auto outputWords = stateWords + 1u + scratchWords;
constexpr auto counterCount = 5;

enum Op : unsigned
{
    nop,
    movi,
    add,
    xorOp,
    shl,
    rol,
    sar,
    cmp,
    jnz,
    dec,
    popcnt,
    bfx,
    facc,
    segadd,
    atom,
    hlt,
    tally,
    order,
    opCount
};

constexpr std::uint32_t encode(Op op, unsigned a, unsigned b, unsigned imm)
{
    return ((std::uint32_t) op << 24u) | (a << 20u) | (b << 16u) | (imm & 0xffffu);
}

// A count-down loop mixing every op, then a jump that odd threads take into
// an opcode no case names, which halts them through the default.
Vector<std::uint32_t> program()
{
    return {
        encode(movi, 1, 0, 10), // 0
        encode(movi, 2, 0, 0x1234), // 1
        encode(add, 3, 0, 0), // 2: loop top
        encode(rol, 3, 0, 5), // 3
        encode(xorOp, 3, 2, 0), // 4
        encode(facc, 1, 0, 0), // 5
        encode(segadd, 3, 0, 0), // 6
        encode(atom, 3, 0, 0), // 7
        encode(tally, 1, 0, 0), // 8
        encode(nop, 0, 0, 0), // 9
        encode(dec, 1, 0, 0), // 10
        encode(jnz, 1, 0, 2), // 11
        encode(shl, 4, 0, 28), // 12
        encode(sar, 4, 0, 3), // 13
        encode(popcnt, 5, 3, 0), // 14
        encode(bfx, 6, 3, 4u | (9u << 5u)), // 15
        encode(cmp, 5, 6, 0), // 16
        encode(order, 6, 7, 0), // 17
        encode(bfx, 7, 0, 0u | (1u << 5u)), // 18: r7 = id & 1
        encode(jnz, 7, 0, 21), // 19
        encode(hlt, 0, 0, 0), // 20
        0xee000000u, // 21: no such op
        encode(hlt, 0, 0, 0), // 22: never reached
    };
}

struct EmulatorKernel final : ComputeProgram
{
    EmulatorKernel()
        : ComputeProgram({groupWidth})
    {
        compile();
    }

    void define() override
    {
        auto id = threadId();
        auto state = shared<UInt>(groupWidth * (int) stateWords);
        auto base = moduleVar(0u);
        auto retired = moduleVar(0u);
        auto scratch = moduleArray<UInt, scratchWords>();

        // The accessors every op goes through: module scope, so no state is
        // passed along, and the struct's field names stay in C++.
        auto get = function<UInt(UInt)>(
            "hotGet", [&](UInt field) { return state[base.get() + field]; });
        auto set = function<void(UInt, UInt)>(
            "hotSet", [&](UInt field, UInt value)
            { write(state, base.get() + field, value); });
        auto reg = [&](const UInt& index) { return get(index & 7u); };
        auto setReg = [&](const UInt& index, const UInt& value)
        { set(index & 7u, value); };

        auto fetch = function<UInt()>("fetch",
                                      [&]
                                      {
                                          auto at = get(unsignedInteger(ip));
                                          set(unsignedInteger(ip), at + 1u);
                                          return code[at];
                                      });

        auto exec = function<void(UInt)>(
            "exec",
            [&](UInt insn)
            {
                auto a = (insn >> 20u) & 7u;
                auto b = (insn >> 16u) & 7u;
                auto imm = insn & 0xffffu;
                auto shift = imm & 31u;

                // Gathered at runtime, as a JIT assembles a kernel from the
                // ops a block uses.
                auto cases = SwitchCases {};
                auto on = [&](Op op, auto body) { cases.add(caseOf((unsigned) op, body)); };

                on(movi, [&] { setReg(a, imm); });
                on(add, [&] { setReg(a, reg(a) + reg(b)); });
                on(xorOp, [&] { setReg(a, reg(a) ^ reg(b)); });
                on(shl, [&] { setReg(a, reg(a) << shift); });
                on(rol,
                   [&]
                   {
                       auto value = reg(a);
                       auto rotated = (value << shift) | (value >> ((32u - shift) & 31u));
                       setReg(a, select(shift == 0u, value, rotated));
                   });
                on(sar, [&] { setReg(a, toUInt(toInt(reg(a)) >> toInt(shift))); });
                on(cmp,
                   [&]
                   {
                       auto x = reg(a);
                       auto y = reg(b);
                       set(unsignedInteger(flags),
                           select(x < y, 1u, 0u) | select(x == y, 2u, 0u)
                               | select(toInt(x) < toInt(y), 4u, 0u));
                   });
                on(jnz,
                   [&]
                   {
                       auto at = get(unsignedInteger(ip));
                       set(unsignedInteger(ip), select(reg(a) != 0u, imm, at));
                   });
                on(dec, [&] { setReg(a, reg(a) - 1u); });
                on(popcnt, [&] { setReg(a, countOneBits(reg(b))); });
                on(bfx, [&] { setReg(a, extractBits(reg(b), shift, (imm >> 5u) & 31u)); });
                on(facc,
                   [&]
                   {
                       auto sum = asFloat(get(unsignedInteger(acc)))
                                  + toFloat(reg(a) & 0xffu) * 0.5f;
                       set(unsignedInteger(acc), asUInt(sum));
                   });
                on(segadd,
                   [&]
                   {
                       auto sum = toInt(get(unsignedInteger(seg)))
                                  + toInt(reg(a) & 0xffu) - 100;
                       set(unsignedInteger(seg), toUInt(sum));
                   });
                on(atom,
                   [&]
                   {
                       auto value = reg(a);
                       atomicAdd(counters, value & 3u, value & 0xffu);
                       atomicMax(counters, 4u, value);
                   });
                on(hlt, [&] { set(unsignedInteger(halted), unsignedInteger(1u)); });
                on(tally,
                   [&]
                   {
                       auto slot = reg(a) & 3u;
                       scratch.set(slot, scratch[slot] + 1u);
                   });
                on(order,
                   [&]
                   {
                       auto x = reg(a);
                       auto y = reg(b);
                       auto pair = select(x > y, uint2(y, x), uint2(x, y));
                       setReg(a, pair.x());
                       setReg(b, pair.y());
                   });

                cases.add(defaultCase(
                    [&]
                    {
                        auto bad = get(unsignedInteger(flags)) | 0x80000000u;
                        set(unsignedInteger(flags), bad);
                        set(unsignedInteger(halted), unsignedInteger(1u));
                    }));

                switchOn(insn >> 24u, cases);
                retired += 1u;
            });

        base = localId() * (unsigned) stateWords;

        for (auto r = 0u; r < 8u; ++r)
            set(unsignedInteger(regs + r), id * (r + 1u) + r);

        for (auto f: {ip, flags, acc, seg, halted})
            set(unsignedInteger(f), unsignedInteger(0u));

        auto steps = var(0u);
        auto step = [&]
        {
            steps += 1u;
            auto insn = fetch();
            ifThen((insn >> 24u) == (unsigned) nop, [&] { continueLoop(); });
            exec(insn);
            ifThen(get(unsignedInteger(halted)) != 0u, [&] { breakLoop(); });
        };

        loop(steps.get() < maxSteps, step);

        auto out = id * outputWords;

        for (auto f = 0u; f < stateWords; ++f)
            write(output, out + f, get(unsignedInteger(f)));

        write(output, out + stateWords, retired.get());

        for (auto s = 0u; s < scratchWords; ++s)
            write(output, out + stateWords + 1u + s, scratch[s]);
    }

    Uniform<UIntInputBuffer> code;
    Uniform<UIntOutputBuffer> output;
    Uniform<AtomicBuffer> counters;
    EACP_SHADER(code, output, counters)
};

// The same machine on the host, the reference both backends answer to.
struct Reference
{
    Vector<std::uint32_t> output;
    Vector<std::uint32_t> counters;
};

std::uint32_t extract(std::uint32_t value, std::uint32_t offset, std::uint32_t count)
{
    offset = std::min(offset, 32u);
    count = std::min(count, 32u - offset);

    if (count == 0u)
        return 0u;

    auto shifted = offset == 32u ? 0u : value >> offset;
    return count == 32u ? shifted : shifted & ((1u << count) - 1u);
}

Reference reference()
{
    auto code = program();
    auto result = Reference {};

    for (auto i = 0; i < counterCount; ++i)
        result.counters.add(0u);

    for (auto id = 0u; id < (std::uint32_t) threadCount; ++id)
    {
        std::uint32_t h[stateWords] = {};
        std::uint32_t scratch[scratchWords] = {};
        auto retired = 0u;

        for (auto r = 0u; r < 8u; ++r)
            h[regs + r] = id * (r + 1u) + r;

        for (auto steps = 0u; steps < maxSteps;)
        {
            ++steps;
            auto insn = code[(int) h[ip]];
            h[ip] += 1u;
            auto op = insn >> 24u;

            if (op == nop)
                continue;

            auto a = (insn >> 20u) & 7u;
            auto b = (insn >> 16u) & 7u;
            auto imm = insn & 0xffffu;
            auto shift = imm & 31u;
            auto& ra = h[regs + a];
            auto& rb = h[regs + b];

            switch (op)
            {
                case movi: ra = imm; break;
                case add: ra += rb; break;
                case xorOp: ra ^= rb; break;
                case shl: ra <<= shift; break;
                case rol: ra = std::rotl(ra, (int) shift); break;
                case sar: ra = (std::uint32_t) ((std::int32_t) ra >> shift); break;
                case cmp:
                    h[flags] = (ra < rb ? 1u : 0u) | (ra == rb ? 2u : 0u)
                               | ((std::int32_t) ra < (std::int32_t) rb ? 4u : 0u);
                    break;
                case jnz:
                    if (ra != 0u)
                        h[ip] = imm;
                    break;
                case dec: ra -= 1u; break;
                case popcnt: ra = (std::uint32_t) std::popcount(rb); break;
                case bfx: ra = extract(rb, shift, (imm >> 5u) & 31u); break;
                case facc:
                    h[acc] = std::bit_cast<std::uint32_t>(
                        std::bit_cast<float>(h[acc]) + (float) (ra & 0xffu) * 0.5f);
                    break;
                case segadd:
                    h[seg] = (std::uint32_t) ((std::int32_t) h[seg]
                                              + (std::int32_t) (ra & 0xffu) - 100);
                    break;
                case atom:
                    result.counters[(int) (ra & 3u)] += ra & 0xffu;
                    result.counters[4] = std::max(result.counters[4], ra);
                    break;
                case hlt: h[halted] = 1u; break;
                case tally: scratch[ra & 3u] += 1u; break;
                case order:
                    if (ra > rb)
                        std::swap(ra, rb);
                    break;
                default:
                    h[flags] |= 0x80000000u;
                    h[halted] = 1u;
                    break;
            }

            ++retired;

            if (h[halted] != 0u)
                break;
        }

        for (auto word: h)
            result.output.add(word);

        result.output.add(retired);

        for (auto word: scratch)
            result.output.add(word);
    }

    return result;
}
// The scale of pc_cpu.wgsl's main switch: 256 opcodes, each a different mix
// of bit operations and a select over the shared registers, in one function
// called from a loop - the switch emitted once, not once per call.
constexpr auto wideOps = 256u;
constexpr auto wideSteps = 48u;
constexpr auto wideRegisters = 8u;

constexpr std::uint32_t wideConstant(unsigned op)
{
    return op * 0x9e3779b9u ^ 0x5bd1e995u;
}

constexpr std::uint32_t wideOpcode(std::uint32_t id, std::uint32_t step)
{
    return ((id * 31u + step * 17u) ^ (step >> 2u)) % wideOps;
}

struct WideSwitchKernel final : ComputeProgram
{
    WideSwitchKernel()
        : ComputeProgram({groupWidth})
    {
        compile();
    }

    void define() override
    {
        auto id = threadId();
        auto regs = shared<UInt>(groupWidth * (int) wideRegisters);
        auto base = moduleVar(0u);

        auto step = function<void(UInt)>(
            "step",
            [&](UInt op)
            {
                auto cases = SwitchCases {};

                for (auto k = 0u; k < wideOps; ++k)
                    cases.add(caseOf(
                        k,
                        [&, k]
                        {
                            auto target = base.get() + k % wideRegisters;
                            auto other = regs[base.get() + (k + 1u) % wideRegisters];
                            auto value = regs[target];
                            auto picked = select((other & (1u << (k % 32u))) != 0u,
                                                 value ^ wideConstant(k),
                                                 (value << (k % 7u + 1u)) + wideConstant(k));
                            write(regs, target, picked);
                        }));

                switchOn(op, cases);
            });

        base = localId() * wideRegisters;

        for (auto r = 0u; r < wideRegisters; ++r)
            write(regs, base.get() + r, id * (r + 3u));

        auto counter = var(0u);
        auto body = [&]
        {
            auto s = counter.get();
            step(((id * 31u + s * 17u) ^ (s >> 2u)) % wideOps);
        };

        forLoop(counter.get() < wideSteps, [&] { counter += 1u; }, body);

        for (auto r = 0u; r < wideRegisters; ++r)
            write(output, id * wideRegisters + r, regs[base.get() + r]);
    }

    Uniform<UIntOutputBuffer> output;
    EACP_SHADER(output)
};

Vector<std::uint32_t> wideReference()
{
    auto words = Vector<std::uint32_t> {};

    for (auto id = 0u; id < (std::uint32_t) threadCount; ++id)
    {
        std::uint32_t r[wideRegisters] = {};

        for (auto i = 0u; i < wideRegisters; ++i)
            r[i] = id * (i + 3u);

        for (auto s = 0u; s < wideSteps; ++s)
        {
            auto k = wideOpcode(id, s);
            auto& value = r[k % wideRegisters];
            auto other = r[(k + 1u) % wideRegisters];
            value = (other & (1u << (k % 32u))) != 0u
                        ? value ^ wideConstant(k)
                        : (value << (k % 7u + 1u)) + wideConstant(k);
        }

        for (auto word: r)
            words.add(word);
    }

    return words;
}
} // namespace

auto tEmulator = test("EmulatorKernel/anInterpreterAgreesWithTheHostWordForWord") = []
{
    auto kernel = EmulatorKernel {};
    auto expected = reference();

    // Sanity on the reference itself: odd threads fell into the default.
    check((expected.output[(int) flags] >> 31u) == 0u);
    check((expected.output[(int) (outputWords + flags)] >> 31u) == 1u);
    check(expected.output[(int) halted] == 1u);

    CrossCheck {kernel}
        .input(kernel.code, program())
        .output(kernel.output, threadCount * (int) outputWords, 0xdeadbeefu)
        .output(kernel.counters, counterCount)
        .agreeing()
        .run(threadCount,
             [&](const Readback& readback)
             {
                 check(readback.uints(kernel.output) == expected.output,
                       readback.name());
                 check(readback.uints(kernel.counters) == expected.counters,
                       readback.name());
             });
};

// What the kernel emits in each dialect: the accessors defined once and
// called by name, the switch printed once, and every source a size a
// driver compiles in well under a second.
auto tEmulatorSource = test("EmulatorKernel/emitsEachHelperOnceInEveryDialect") = []
{
    auto kernel = EmulatorKernel {};
    const auto& graph = kernel.graph();

    auto wgsl = emitWgsl(graph);
    check(wgsl.find("var<workgroup>") != std::string::npos, wgsl);
    check(wgsl.find("var<private>") != std::string::npos, wgsl);
    check(wgsl.find("fn fn_hotGet(") != std::string::npos, wgsl);
    check(wgsl.find("fn fn_exec(") != std::string::npos, wgsl);
    check(wgsl.find("switch") != std::string::npos, wgsl);
    check(wgsl.find("atomicAdd(&") != std::string::npos, wgsl);

    for (const auto& source:
         {emitMetal(graph), emitHlsl(graph), emitGlsl(graph), wgsl})
    {
        auto definitions = 0;

        for (auto at = source.find("fn_exec("); at != std::string::npos;
             at = source.find("fn_exec(", at + 1))
            ++definitions;

        // Defined once and called once: the switch is not inlined per call.
        check(definitions == 2, source);
        check(source.size() < 64 * 1024, std::to_string(source.size()));
    }
};

auto tWideSwitch = test("EmulatorKernel/aSwitchOf256OpcodesAgreesWithTheHost") = []
{
    auto kernel = WideSwitchKernel {};
    auto expected = wideReference();

    for (const auto& source: {emitMetal(kernel.graph()),
                              emitHlsl(kernel.graph()),
                              emitGlsl(kernel.graph()),
                              emitWgsl(kernel.graph())})
        check(source.size() < 256 * 1024, std::to_string(source.size()));

    CrossCheck {kernel}
        .output(kernel.output, threadCount * (int) wideRegisters, 0xdeadbeefu)
        .agreeing()
        .run(threadCount,
             [&](const Readback& readback)
             { check(readback.uints(kernel.output) == expected, readback.name()); });
};
} // namespace EmulatorKernelTests
