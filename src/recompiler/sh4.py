"""Explicit, bounded SH-4 integer subset. Unknown instructions remain unsupported.

Semantics are cross-checked against the pinned Flycast interpreter by validate.ps1.
No guest opcodes are interpreted at runtime by the generated C++.
"""
from dataclasses import dataclass, asdict


def signed(value, bits):
    return (value ^ (1 << (bits - 1))) - (1 << (bits - 1))


@dataclass(frozen=True)
class Instruction:
    pc: int
    op: int
    kind: str
    n: int = 0
    m: int = 0
    imm: int = 0
    width: int = 0
    target: int | None = None
    flow: str = "linear"
    delayed: bool = False

    def json(self):
        return asdict(self)


def decode(pc, op, *, host=False):
    n, m = (op >> 8) & 15, (op >> 4) & 15
    def ins(kind, **kw):
        return Instruction(pc & 0xffffffff, op, kind, n, m, **kw)
    # The live hardware adapter owns SR banking/interrupts. Offline emitters
    # keep rejecting this operation rather than assuming those host semantics.
    host_registers={0x400e:'ldc_sr',0x402e:'ldc_vbr',0x406a:'lds_fpscr',
                    0x0002:'stc_sr',0x0022:'stc_vbr',0x006a:'sts_fpscr',0x40fa:'ldc_dbr',
                    0x003a:'stc_sgr',0x403e:'ldc_ssr',0x404e:'ldc_spc',0x401e:'ldc_gbr'}
    if host and op & 0xf0ff in host_registers:
        return ins(host_registers[op & 0xf0ff])
    if host:
        transfers={0x4062:'push_fpscr',0x4023:'push_vbr',0x4003:'push_sr',
                   0x4056:'pop_fpul',0x4066:'pop_fpscr',0x4017:'pop_gbr',
                   0x4006:'pop_mach',0x4016:'pop_macl',0x4047:'pop_spc',
                   0x4037:'pop_ssr',0x4027:'pop_vbr',0x40f6:'pop_dbr',
                   0x4033:'push_ssr',0x4043:'push_spc',0x4032:'push_sgr',
                   0x4012:'push_macl',0x4002:'push_mach',0x4013:'push_gbr'}
        if op & 0xf0ff in transfers: return ins(transfers[op & 0xf0ff],width=4)
        if op & 0xf08f==0x4087: return ins('pop_bank',width=4)
        fp_memory={0xf006:'fmov_indexload',0xf007:'fmov_indexstore',0xf008:'fmov_load',
                   0xf009:'fmov_post',0xf00a:'fmov_store',0xf00b:'fmov_pre'}
        if op & 0xf00f in fp_memory: return ins(fp_memory[op&0xf00f])
        if op & 0xf00f==0x400d: return ins('shld')
        if op & 0xf00f==0x6008: return ins('swapb')
        if op & 0xf00f==0x6009: return ins('swapw')
        if op==0x0038: return ins('ldtlb')
        if op==0x002b: return ins('rte',flow='return',delayed=True)
        # Reuse the pinned external compiler's existing FP admission metadata.
        from dream_live.fp import descriptor
        if descriptor(op): return ins('external_fp')
        if op in (0xfbfd,0xf3fd): return ins('frchg' if op==0xfbfd else 'fschg')
        if op>>8==0xc3: return ins('trapa',imm=op&255)
        if op==0x085b: return ins('hle_service')
        if op&0xf00f==0x200c: return ins('cmpstr')
        if op&0xf00f==0x200d: return ins('xtrct')
        extra={0x600a:'negc',0x400c:'shad',0x200f:'mulsw',0x200e:'muluw',0x3005:'dmulu',
               0x2007:'div0s',0x3004:'div1'}
        if op&0xf00f in extra: return ins(extra[op&0xf00f])
        extra_single={0x4024:'rotcl',0x4025:'rotcr',0x4005:'rotr',0x401b:'tas',
                      0x0083:'pref',0x0093:'ocbi',0x00a3:'ocbp',0x00b3:'ocbwb',
                      0x000a:'sts_mach',0x0012:'stc_gbr',0x401a:'lds_macl',0x400a:'lds_mach'}
        if op&0xf0ff in extra_single: return ins(extra_single[op&0xf0ff])
        if op==0x0019: return ins('div0u')
        if op>>8 in (0xc0,0xc1,0xc2): return ins('gbrstore',width=1<<(op>>8&3),imm=op&255)
    exact = {0x0009: "nop", 0x0008: "clrt", 0x0018: "sett", 0x000b: "rts"}
    if op in exact:
        return ins(exact[op], flow="return" if op == 11 else "linear", delayed=op == 11)
    if op >> 12 in (7, 14):
        return ins("addi" if op >> 12 == 7 else "movi", imm=signed(op & 255, 8))
    rr = {0x6003:"mov", 0x300c:"add", 0x3008:"sub", 0x300e:"addc", 0x300a:"subc",
          0x2009:"and", 0x200a:"xor", 0x200b:"or", 0x2008:"tst", 0x3000:"eq",
          0x3002:"hs", 0x3003:"ge", 0x3006:"hi", 0x3007:"gt", 0x6007:"not",
          0x600b:"neg", 0x600c:"extub", 0x600d:"extuw", 0x600e:"extsb", 0x600f:"extsw", 0x0007:"mull"}
    if op & 0xf00f in rr:
        return ins(rr[op & 0xf00f])
    single = {0x0029:"movt", 0x4010:"dt", 0x4011:"pz", 0x4015:"pl",
              0x4000:"shll", 0x4020:"shll", 0x4001:"shlr", 0x4021:"shar",
              0x4008:"shll2", 0x4018:"shll8", 0x4028:"shll16",
              0x4009:"shlr2", 0x4019:"shlr8", 0x4029:"shlr16",
              0x002a:"sts_pr", 0x402a:"lds_pr", 0x4022:"push_pr", 0x4026:"pop_pr", 0x001a:"sts_macl"}
    if op & 0xf0ff in single:
        return ins(single[op & 0xf0ff])
    if op & 0xff00 in (0xc800, 0xc900, 0xca00, 0xcb00, 0x8800):
        return ins({0xc800:"tsti", 0xc900:"andi", 0xca00:"xori", 0xcb00:"ori", 0x8800:"eqi"}[op & 0xff00],
                   imm=signed(op & 255, 8) if op & 0xff00 == 0x8800 else op & 255)
    for low, kind in ((0x2000,"store"), (0x2004,"prestore"), (0x6000,"load"), (0x6004,"postload")):
        for size_code, width in enumerate((1, 2, 4)):
            if op & 0xf00f == low + size_code:
                return ins(kind, width=width)
    for low,kind in ((0x0004,"indexstore"),(0x000c,"indexload")):
        for size_code,width in enumerate((1,2,4)):
            if op & 0xf00f == low+size_code: return ins(kind,width=width)
    if op&0xff00 in (0x8000,0x8100,0x8400,0x8500):
        width=2 if op&0x0100 else 1
        load=bool(op&0x0400)
        return Instruction(pc&0xffffffff,op,"dispload" if load else "dispstore",
                           0 if load else m,m if load else 0,imm=(op&15)*width,width=width)
    if op >> 12 in (1, 5):
        return ins("dispstore" if op >> 12 == 1 else "dispload", width=4, imm=(op & 15)*4)
    if op >> 12 in (9, 13):
        width = 2 if op >> 12 == 9 else 4
        target = (pc + 4 + (op & 255)*2) if width == 2 else ((pc + 4) & ~3) + (op & 255)*4
        return ins("pcload", width=width, target=target & 0xffffffff)
    if op & 0xff00 == 0xc700:
        return ins("mova", target=(((pc+4) & ~3) + (op & 255)*4) & 0xffffffff)
    if op >> 12 in (10,11):
        return ins("bra" if op >> 12 == 10 else "bsr", target=(pc+4+signed(op & 4095, 12)*2) & 0xffffffff,
                   flow="branch" if op >> 12 == 10 else "call", delayed=True)
    if op & 0xff00 in (0x8900, 0x8b00, 0x8d00, 0x8f00):
        return ins({0x8900:"bt",0x8b00:"bf",0x8d00:"bts",0x8f00:"bfs"}[op&0xff00],
                   target=(pc+4+signed(op & 255, 8)*2) & 0xffffffff, flow="conditional", delayed=bool(op&0x0400))
    if op & 0xf0ff in (0x402b, 0x0023, 0x400b, 0x0003):
        return ins({0x402b:"jmp",0x0023:"braf",0x400b:"jsr",0x0003:"bsrf"}[op&0xf0ff],
                   flow="indirect_call" if op&0xf0ff in (0x400b,0x0003) else "indirect", delayed=True)
    return ins("unsupported")


def block(pc, source):
    if pc & 1 or not source or len(source) & 1 or len(source) > 512:
        raise ValueError("A block needs an aligned PC and 1..256 complete SH-4 instructions")
    decoded = [decode((pc+i) & 0xffffffff, int.from_bytes(source[i:i+2], "little")) for i in range(0, len(source), 2)]
    for i, inst in enumerate(decoded):
        if inst.kind == "unsupported":
            raise ValueError(f"Unsupported opcode 0x{inst.op:04x} at 0x{inst.pc:08x}")
        if inst.flow != "linear":
            if i != len(decoded) - (2 if inst.delayed else 1):
                raise ValueError(f"Control transfer is not at block end: 0x{inst.pc:08x}")
            if inst.delayed:
                slot = decoded[i+1]
                if slot.flow != "linear" or slot.kind in ("pcload", "mova", "unsupported"):
                    raise ValueError(f"Unsupported delay-slot instruction at 0x{slot.pc:08x}")
    return decoded


def hex32(x):
    return f"0x{x & 0xffffffff:08x}u"


def statement(i):
    n, m, k = f"s.r[{i.n}]", f"s.r[{i.m}]", i.kind
    imm = hex32(i.imm)
    simple = {"nop":"", "clrt":"s.set_t(false);", "sett":"s.set_t(true);",
              "mov":f"{n} = {m};", "movi":f"{n} = {imm};", "addi":f"{n} += {imm};",
              "add":f"{n} += {m};", "sub":f"{n} -= {m};", "not":f"{n} = ~{m};",
              "neg":f"{n} = 0u - {m};", "movt":f"{n} = s.t();",
              "dt":f"--{n}; s.set_t({n} == 0);", "sts_pr":f"{n} = s.pr;", "lds_pr":f"s.pr = {n};",
              "mull":f"s.macl = uint32_t(uint64_t({n}) * {m});", "sts_macl":f"{n} = s.macl;",
              "extub":f"{n} = {m} & 255u;", "extuw":f"{n} = {m} & 65535u;",
              "extsb":f"{n} = sext({m}, 8);", "extsw":f"{n} = sext({m}, 16);",
              "shll":f"const auto a={n}; {n}=a<<1; s.set_t(a>>31);",
              "shlr":f"const auto a={n}; {n}=a>>1; s.set_t(a&1);",
              "shar":f"const auto a={n}; {n}=(a>>1)|(a&0x80000000u); s.set_t(a&1);",
              "mova":f"s.r[0] = {hex32(i.target or 0)};",
              "push_pr":f"mem.write({n}-4u, s.pr, 4); {n}-=4u;",
              "pop_pr":f"s.pr=mem.read({n},4); {n}+=4u;"}
    if k in simple:
        return simple[k]
    if k in ("and", "xor", "or"):
        operator = {"and":"&", "xor":"^", "or":"|"}[k]
        return f"{n} {operator}= {m};"
    if k in ("andi", "xori", "ori"):
        return f"s.r[0] {dict(andi='&', xori='^', ori='|')[k]}= {imm};"
    conditions = {"tst":f"({n}&{m})==0", "eq":f"{n}=={m}", "hs":f"{n}>={m}", "hi":f"{n}>{m}",
                  "ge":f"signed32({n})>=signed32({m})", "gt":f"signed32({n})>signed32({m})",
                  "pz":f"signed32({n})>=0", "pl":f"signed32({n})>0", "tsti":f"(s.r[0]&{imm})==0", "eqi":f"s.r[0]=={imm}"}
    if k in conditions:
        return f"s.set_t({conditions[k]});"
    if k in ("addc", "subc"):
        if k == "addc":
            return f"const uint64_t v=uint64_t({n})+{m}+s.t(); {n}=uint32_t(v); s.set_t(v>>32);"
        return f"const uint64_t a={n}, b=uint64_t({m})+s.t(); {n}=uint32_t(a-b); s.set_t(a<b);"
    if k.startswith(("shll", "shlr")):
        return f"{n} {'<<' if k.startswith('shll') else '>>'}= {int(k[4:])};"
    if k in ("load", "postload", "dispload", "pcload", "indexload"):
        addr = hex32(i.target) if k == "pcload" else f"{m} + {i.imm}u"
        if k=="indexload": addr=f"{m} + s.r[0]"
        value = f"mem.read({addr}, {i.width})"
        if i.width < 4:
            value = f"sext({value}, {i.width*8})"
        result = f"{n} = {value};"
        if k == "postload" and i.n != i.m:
            result += f" {m} += {i.width}u;"
        return result
    if k in ("store", "prestore", "dispstore", "indexstore"):
        if k == "prestore":
            # SH-4 snapshots the source before decrement even when m == n.
            return f"const auto value={m}; const auto address={n}-{i.width}u; mem.write(address, value, {i.width}); {n}=address;"
        return f"mem.write({n}+{'s.r[0]' if k=='indexstore' else str(i.imm)+'u'}, {m}, {i.width});"
    raise ValueError(f"No statement emitter for {k}")


def emit_function(name, pc, source):
    instructions = block(pc, source)
    out = [f"void {name}(State& s, Memory& mem) {{", f"  if (s.pc != {hex32(pc)}) throw std::runtime_error(\"entry PC mismatch\");",
           f"  mem.protect({hex32(pc)}, {len(source)}u);"]
    def emit_inst(i, indent="  "):
        return [f"{indent}{{ // {i.pc:08x}: {i.op:04x} {i.kind}",
                f"{indent}  s.pc={hex32(i.pc)}; mem.check(s.pc, 0x{i.op:04x}u);",
                f"{indent}  {statement(i)}", f"{indent}  s.pc={hex32(i.pc+2)};", f"{indent}}}"]
    for index, i in enumerate(instructions):
        if i.flow == "linear":
            out.extend(emit_inst(i)); continue
        out += [f"  s.pc={hex32(i.pc)}; mem.check(s.pc, 0x{i.op:04x}u);"]
        target = {"rts":"s.pr", "jmp":f"s.r[{i.n}]", "jsr":f"s.r[{i.n}]",
                  "braf":f"s.r[{i.n}]+{hex32(i.pc+4)}", "bsrf":f"s.r[{i.n}]+{hex32(i.pc+4)}"}.get(i.kind, hex32(i.target or 0))
        if i.kind in ("bt", "bf"):
            out += [f"  s.pc = {'s.t()' if i.kind=='bt' else '!s.t()'} ? {target} : {hex32(i.pc+2)};"]
        elif i.kind in ("bts", "bfs"):
            out += [f"  const bool taken={'s.t()' if i.kind=='bts' else '!s.t()'};"]
            out.extend(emit_inst(instructions[index+1]))
            out += [f"  s.pc=taken ? {target} : {hex32(i.pc+4)};"]
        else:
            out += [f"  const uint32_t target={target};"]
            out.extend(emit_inst(instructions[index+1]))
            if i.kind in ("jsr","bsr","bsrf"):
                out += [f"  s.pr={hex32(i.pc+4)};"]
            out += ["  s.pc=target;"]
        break
    out += ["  mem.unprotect();", "}"]
    return "\n".join(out)
