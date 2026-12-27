// SPDX-License-Identifier: GPL-2.0-or-later
// Only the pinned one-instruction functions cross the dream ABI. The
// compiler has already separated all FMOV memory operations.
#include "engine.h"
#include "dream/runtime/sh4/abi.h"
#include <stdexcept>

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

namespace dream::gen {
#define F355_KERNEL(code, kind, n, m) void f355_fp_##code(dream::sh4::Ctx&, dream::Memory&);
#include "guarded_kernels.inc"
#undef F355_KERNEL
}


namespace {
using dream::sh4::Ctx;
enum class Kind { Binary,Move,Mac,
    Fsts,Flds,Float,Truncate,Bits,Sqrt,Rsqrt,Constant,ConvertDouble,ConvertSingle,
    SinCos,Inner,Transform,FpulToReg,RegToFpul,FpulStore };
struct Descriptor { Kind kind; unsigned n,m; };
// Kernel fallthrough is a checked boundary, never a guest call or CPU fallback.
class KernelMemory final : public dream::Memory {
public:
    u32 address, value = 0;
    bool store, written = false, ended = false;
    KernelMemory(u32 a, bool s) : address(a), store(s) {}
    u32 read32(u32) override { throw std::runtime_error("Unexpected FP read"); }
    void write32(u32 a, u32 v) override {
        if (!store || written || address != a)
            throw std::runtime_error("Invalid FP store");
        written = true;
        value = v;
    }
    u8 read8(u32) override { throw std::runtime_error("Unexpected FP byte read"); }
    u16 read16(u32) override { throw std::runtime_error("Unexpected FP word read"); }
    u64 read64(u32) override { throw std::runtime_error("Unexpected FP wide read"); }
    void write8(u32,u8) override { throw std::runtime_error("Unexpected FP byte write"); }
    void write16(u32,u16) override { throw std::runtime_error("Unexpected FP word write"); }
    void write64(u32,u64) override { throw std::runtime_error("Unexpected FP wide write"); }
    void sq_write32(u32,u32) override { throw std::runtime_error("Unexpected FP store queue"); }
    void sq_flush(u32) override { throw std::runtime_error("Unexpected FP store queue flush"); }
};
bool special32(u32 bits) {
    const u32 exponent=bits&0x7f800000u;
    return exponent==0x7f800000u || (!exponent && (bits&0x007fffffu));
}
bool special(const f355::cpu::fast::Registers& c,unsigned n,bool wide) {
    if (!wide) { u32 bits; memcpy(&bits,c.fr+n,4); return special32(bits); }
    u32 high,low; n&=~1u; memcpy(&high,c.fr+n,4); memcpy(&low,c.fr+n+1,4);
    const u32 exponent=high&0x7ff00000u;
    return exponent==0x7ff00000u || (!exponent && ((high&0xfffffu)|low));
}
}
namespace dream::sh4 {
void register_functions(const FunctionEntry*,std::size_t) noexcept {}
void call_indirect(Ctx& c,dream::Memory& memory,u32 target) {
    auto& m=static_cast<KernelMemory&>(memory);
    if (m.ended || target!=c.pc || target<0x0c000000u || target>=0x0c010000u || (target&3)!=2 || c.cycles!=1)
        throw std::runtime_error("External FP kernel failed its instruction boundary");
    m.ended=true;
}
void resume_miss(Ctx&,dream::Memory&,u32) { throw std::runtime_error("Unexpected FP kernel resume"); }
[[noreturn]] void nonlocal_return(Ctx&,dream::Memory&,u32) { throw std::runtime_error("Unexpected FP kernel return"); }
[[noreturn]] void unimplemented(Ctx&,u32,u32) { throw std::runtime_error("Unlowered FP kernel instruction"); }
}
namespace f355::cpu::guarded {
namespace {
using Function = void(*)(dream::sh4::Ctx&, dream::Memory&);

bool execute(fast::Context& cpu, Function kernel, Descriptor d) {
    auto& c = cpu.regs;
    const bool pr = (c.fpscr & 0x80000u) != 0;
    const Kind k = d.kind;
    // Upstream FABS addresses FRn directly, whereas Flycast masks an odd DRn
    // encoding to the even high word in PR=1. Keep that alias on the reference.
    if (pr && k==Kind::Bits && d.m==5 && (d.n&1)) return false;
    if ((pr && (k==Kind::Mac || k==Kind::Rsqrt || k==Kind::Constant || k==Kind::SinCos || k==Kind::Inner || k==Kind::Transform))
        || (!pr && (k==Kind::ConvertDouble || k==Kind::ConvertSingle))) return false;
    bool numeric=k==Kind::Binary || k==Kind::Mac || k==Kind::Float || k==Kind::Truncate || k==Kind::Sqrt
        || k==Kind::Rsqrt || k==Kind::ConvertDouble || k==Kind::ConvertSingle || k==Kind::Inner || k==Kind::Transform;
    if (numeric && (c.fpscr & 3u)>1) return false;
    bool unusual=false;
    if (k==Kind::Binary) unusual=special(c,d.n,pr)||special(c,d.m,pr);
    if (k==Kind::Mac) unusual=special(c,0,false)||special(c,d.n,false)||special(c,d.m,false);
    if (k==Kind::Truncate || k==Kind::Sqrt || k==Kind::Rsqrt || k==Kind::ConvertSingle) unusual=special(c,d.n,pr);
    if (k==Kind::ConvertDouble) unusual=special32(c.fpul);
    if (k==Kind::Inner || k==Kind::Transform) {
        for (unsigned i=0;i<4;++i) unusual|=special(c,d.n+i,false);
        if (k==Kind::Inner) { for (unsigned i=0;i<4;++i) unusual|=special(c,d.m+i,false); }
        else { for (unsigned i=0;i<16;++i) { u32 bits; memcpy(&bits,c.xf+i,4); unusual|=special32(bits); } }
    }
    // The strict static path admits validated single-precision exceptional
    // operands under the same host FP environment as the pinned interpreter.
    // Keep the legacy bridge and unvalidated double-precision cases guarded.
    if (unusual && pr) return false;
    const bool store = k == Kind::FpulStore;
    const u32 address = store ? cpu.r[d.n] - 4 : 0;
    if (store && !ramAccess(address, 4) &&
        !(onChip::contains(address) && cpu.io.enabled && !(address & 3))) return false;
    Ctx native{};
    memcpy(native.r,cpu.r,64); memcpy(native.fr,c.fr,64); memcpy(native.xf,c.xf,64);
    native.fpul=c.fpul; native.fpscr=c.fpscr; native.t=cpu.condition;
    native.next_event=~u64{0};
    if (!pr && c.denormalsZero() && (k==Kind::Sqrt || k==Kind::Rsqrt)) {
        // MSVC's std::sqrt float wrapper may test the sign before the SSE DAZ
        // step used by Flycast's sqrtf. Present the same signed-zero operand to
        // the unchanged kernel; this scratch context is published only on success.
        u32 bits; memcpy(&bits,native.fr+d.n,4);
        if ((bits&0x7fffffffu)<0x00800000u) {
            bits&=0x80000000u; memcpy(native.fr+d.n,&bits,4);
        }
    }
    KernelMemory mem(address, store);
    kernel(native, mem);
    if (!mem.ended || store != mem.written)
        throw std::runtime_error("Incomplete FP instruction");
    if (store) fast::OnChipMemory(cpu, 0, 0).write(address, mem.value, 4);
    memcpy(cpu.r,native.r,64); memcpy(c.fr,native.fr,64); memcpy(c.xf,native.xf,64);
    c.fpul=native.fpul; cpu.condition=native.t;
    return true;
}
} // namespace

template<u16> struct Kernel;
template<u16 opcode> bool Backend::floating() {
    using K = Kernel<opcode>;
    return execute(device.cpu, K::function, K::descriptor);
}
#define F355_KERNEL(code, kind, n, m) \
    template<> struct Kernel<0x##code> { \
        static constexpr auto function = dream::gen::f355_fp_##code; \
        static constexpr Descriptor descriptor{Kind::kind, n, m}; \
    }; \
    template bool Backend::floating<0x##code>();
#include "guarded_kernels.inc"
#undef F355_KERNEL
} // namespace f355::cpu::guarded
