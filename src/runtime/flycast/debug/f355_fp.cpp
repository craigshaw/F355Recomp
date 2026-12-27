// SPDX-License-Identifier: GPL-2.0-or-later
// Host adapter for unmodified, bounded instruction kernels emitted by dream-recomp.
#include "f355_fp.h"
#include "dream/runtime/sh4/abi.h"
#include <cstring>

namespace {
using dream::sh4::Ctx;
// Kernel fallthrough is a checked boundary, never a guest call or CPU fallback.
class KernelMemory final : public dream::Memory {
public:
    f355aot::Memory& host;
    u32 address,width,stores=0,reads=0,readMask=0;
    u64 value=0;
    bool store,ended=false;
    KernelMemory(f355aot::Memory& h,u32 a,u32 w,bool s):host(h),address(a),width(w),store(s) {}
    void access(u32 a,bool writing) {
        u32& count=writing?stores:reads;
        const u32 offset=a-address;
        if (writing!=store || (offset&3) || offset>=width || (writing && offset!=count*4)
            || (!writing && (readMask&(1u<<(offset/4)))))
            throw FlycastException("External FP kernel exceeded its memory contract");
        if (!writing) readMask|=1u<<(offset/4);
        ++count;
    }
    u32 read32(u32 a) override { access(a,false); return host.read(a,4); }
    void write32(u32 a,u32 v) override { access(a,true); value|=u64(v)<<((stores-1)*32); }
    u8 read8(u32) override { throw FlycastException("Unexpected FP byte read"); }
    u16 read16(u32) override { throw FlycastException("Unexpected FP word read"); }
    u64 read64(u32) override { throw FlycastException("Unexpected FP wide read"); }
    void write8(u32,u8) override { throw FlycastException("Unexpected FP byte write"); }
    void write16(u32,u16) override { throw FlycastException("Unexpected FP word write"); }
    void write64(u32,u64) override { throw FlycastException("Unexpected FP wide write"); }
    void sq_write32(u32,u32) override { throw FlycastException("Unexpected FP store queue"); }
    void sq_flush(u32) override { throw FlycastException("Unexpected FP store queue flush"); }
};
bool special32(u32 bits) {
    const u32 exponent=bits&0x7f800000u;
    return exponent==0x7f800000u || (!exponent && (bits&0x007fffffu));
}
bool special(const Sh4Context& c,unsigned n,bool wide) {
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
        throw FlycastException("External FP kernel failed its instruction boundary");
    m.ended=true;
}
void resume_miss(Ctx&,dream::Memory&,u32) { throw FlycastException("Unexpected FP kernel resume"); }
[[noreturn]] void nonlocal_return(Ctx&,dream::Memory&,u32) { throw FlycastException("Unexpected FP kernel return"); }
[[noreturn]] void unimplemented(Ctx&,u32,u32) { throw FlycastException("Unlowered FP kernel instruction"); }
}
namespace f355fp {
f355aot::Result execute(f355aot::State& state,f355aot::Memory& memory,Kernel kernel,Descriptor d,bool nativeSpecial) {
    using f355aot::Result;
    auto& c=state.ctx;
    // FPUL transfers are UsesFPU too, despite their non-F opcode encoding.
    // Decline before effects so ExecuteOpcode delivers the original FD fault.
    if (c.sr.FD) return Result::FpMode;
    const bool pr=c.fpscr.PR,sz=c.fpscr.SZ;
    const Kind k=d.kind;
    // Upstream FABS addresses FRn directly, whereas Flycast masks an odd DRn
    // encoding to the even high word in PR=1. Keep that alias on the reference.
    if (pr && k==Kind::Bits && d.m==5 && (d.n&1)) return Result::FpMode;
    if ((pr && (k==Kind::Mac || k==Kind::Rsqrt || k==Kind::Constant || k==Kind::SinCos || k==Kind::Inner || k==Kind::Transform))
        || (!pr && (k==Kind::ConvertDouble || k==Kind::ConvertSingle))) return Result::FpMode;
    bool numeric=k==Kind::Binary || k==Kind::Mac || k==Kind::Float || k==Kind::Truncate || k==Kind::Sqrt
        || k==Kind::Rsqrt || k==Kind::ConvertDouble || k==Kind::ConvertSingle || k==Kind::Inner || k==Kind::Transform;
    if (numeric && c.fpscr.RM>1) return Result::FpMode;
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
    if (unusual && (!nativeSpecial || pr)) return Result::FpSpecial;
    u32 address=0,width=0; bool store=false;
    if (k==Kind::Load || k==Kind::LoadIndex || k==Kind::LoadPost) {
        width=sz?8:4; address=c.r[d.m]+(k==Kind::LoadIndex?c.r[0]:0);
    } else if (k==Kind::Store || k==Kind::StoreIndex || k==Kind::StorePre) {
        width=sz?8:4; address=c.r[d.n]+(k==Kind::StoreIndex?c.r[0]:0)-(k==Kind::StorePre?width:0); store=true;
    } else if (k==Kind::FpulLoad || k==Kind::FpulStore) {
        width=4; store=k==Kind::FpulStore; address=c.r[d.n]-(store?4:0);
    }
    // A full pair is admitted before either half is accessed. Device accesses,
    // misalignment and unsupported contexts decline before changing guest state.
    if (width && !memory.allowed(address,width)) return Result::Memory;
    Ctx native{};
    memcpy(native.r,c.r,64); memcpy(native.fr,c.fr,64); memcpy(native.xf,c.xf,64);
    native.fpul=c.fpul; native.fpscr=c.fpscr.full; native.t=c.sr.T;
    native.next_event=~u64{0};
    if (nativeSpecial && !pr && c.fpscr.DN && (k==Kind::Sqrt || k==Kind::Rsqrt)) {
        // MSVC's std::sqrt float wrapper may test the sign before the SSE DAZ
        // step used by Flycast's sqrtf. Present the same signed-zero operand to
        // the unchanged kernel; this scratch context is published only on success.
        u32 bits; memcpy(&bits,native.fr+d.n,4);
        if ((bits&0x7fffffffu)<0x00800000u) {
            bits&=0x80000000u; memcpy(native.fr+d.n,&bits,4);
        }
    }
    KernelMemory mem(memory,address,width,store);
    kernel(native,mem);
    if (!mem.ended || (store?mem.stores:mem.reads)*4!=width)
        throw FlycastException("External FP kernel did not complete its contract");
    if (store) { if (width==8) memory.writeWide(address,mem.value); else memory.write(address,static_cast<u32>(mem.value),4); }
    memcpy(c.r,native.r,64); memcpy(c.fr,native.fr,64); memcpy(c.xf,native.xf,64);
    c.fpul=native.fpul; c.sr.T=native.t;
    // Synthetic kernel PC/cycles are deliberately not published. The live host
    // owns the fetched PC and charges its exact Sh4Cycles object once.
    return Result::Applied;
}
}
