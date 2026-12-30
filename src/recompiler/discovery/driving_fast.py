"""Profile-selected driving regions over live registers, with precise native exits.

Reuse existing decode/integer/RAM lowering and pinned FP arithmetic. This extends
the existing region contract; it does not recover functions or alter host timing.
"""
import argparse
from collections import Counter,defaultdict
import gzip
import json
from pathlib import Path
import re
from roots import ROOT,read,identity
from sh4 import decode
from live import emit_control
from live_pilot import emit_static
from dream_live.fp import descriptor
from fast import source as retained_source
from fast_trace import counted_stack_loop,emit_counter_batch
from graph_split import cmake_sources

BOUNDARIES={'unsupported','hle_service','trapa','rte','ldc_sr','ldc_vbr','lds_fpscr',
    'pop_fpscr','pop_sr','ldtlb','ocbi','ocbp','ocbwb'}
FP_KINDS={'Binary','Mac','Fsts','Flds','Float','Truncate','Bits','Sqrt','Rsqrt',
    'Constant','Inner','Transform','SinCos','Move','FpulToReg','RegToFpul'}
BRANCHES={'bt','bf','bts','bfs','bra','bsr','jmp','jsr','rts','braf','bsrf'}


def supported(pc,op,slot=False):
    i=decode(pc,op,host=True)
    if i.flow!='linear' or i.kind in BOUNDARIES:return False
    if slot and i.kind in ('pcload','mova','pref'):return False
    if i.kind=='pref':return True
    if i.kind=='external_fp':return descriptor(op)[0] in FP_KINDS
    try:emit_static(op)
    except ValueError:return False
    return True


def regions(graph,ops,units,excluded=(),max_length=16,protected_calls=(),cuts=()):
    """Lower contiguous linear segments and a supported terminating transfer."""
    result=[];excluded=set(excluded)
    for block in graph['blocks']:
        if block['unit'] not in units:continue
        run=[]
        def flush(branch=None,slot=None):
            entry=run[0] if run else branch
            # Isolated FP operations avoid the register-copy bridge; isolated
            # queue flushes avoid generic instruction dispatch.
            single_direct=len(run)==1 and (decode(run[0],ops[run[0]],host=True).kind in ('external_fp','frchg','fschg','pref') or
                decode(run[0],ops[run[0]],host=True).kind.startswith('fmov_'))
            if (len(run)+int(branch is not None)+int(slot is not None)>=2 or single_direct) and entry not in excluded:
                result.append(dict(entry=entry,linear=run[:],branch=branch,slot=slot))
            run.clear()
        for pc in block['locations']:
            op=ops[pc];i=decode(pc,op,host=True)
            if run and (pc!=run[-1]+2 or pc in excluded or pc in cuts):flush()
            if supported(pc,op):
                run.append(pc)
                # A queue flush publishes state to the hardware host. End the
                # region there: it may also overwrite subsequent guest code.
                if len(run)==max_length or i.kind=='pref':flush()
            elif i.kind in BRANCHES and pc not in protected_calls:
                slot=pc+2 if i.delayed else None
                if slot is None or slot in ops and supported(slot,ops[slot],True):
                    flush(pc,slot)
                    # An untaken delayed conditional executes its slot as the
                    # following outer instruction in the pinned interpreter.
                    if i.kind in ('bts','bfs') and slot not in excluded:
                        result.append(dict(entry=slot,linear=[slot],branch=None,slot=None))
                else:flush()
            else:flush()
        flush()
    return result


def fp_body(op, *, native=False):
    """Single-precision direct expressions; mode checks occur once per region."""
    kind,n,m=descriptor(op);c='s.cpu' if native else 's.ctx'
    sz=f'{c}.wide()' if native else f'{c}.fpscr.SZ'
    dn=f'{c}.denormalsZero()' if native else f'{c}.fpscr.DN'
    mac='std::fmaf' if native else 'dream::sh4::fmac'
    truncate='truncateFloat' if native else 'dream::sh4::ftrc'
    zero='std::copysign(0.0f,value)' if native else f'dream::sh4::u2f({c}.fr_hex({n})&0x80000000u)'
    if kind=='Binary':
        low=op&15
        if low<4:return f'{c}.fr[{n}] = fp'+('Add','Sub','Mul','Div')[low]+f'({c}.fr[{n}],{c}.fr[{m}]);'
        return f's.set_t({c}.fr[{n}] '+('==' if low==4 else '>')+f' {c}.fr[{m}]);'
    if kind=='Mac':return f'{c}.fr[{n}]={mac}({c}.fr[0],{c}.fr[{m}],{c}.fr[{n}]);'
    if kind=='Move':return f'if({sz}) {c}.{"xd_hex" if n&1 else "dr_hex"}({n>>1})={c}.{"xd_hex" if m&1 else "dr_hex"}({m>>1}); else {c}.fr_hex({n})={c}.fr_hex({m});'
    if kind=='Fsts':return f'{c}.fr_hex({n})={c}.fpul;'
    if kind=='Flds':return f'{c}.fpul={c}.fr_hex({n});'
    if kind=='Float':return f'{c}.fr[{n}]=static_cast<float>(static_cast<s32>({c}.fpul));'
    if kind=='Truncate':return f'{c}.fpul={truncate}({c}.fr[{n}]);'
    if kind=='Bits':return f'{c}.fr_hex({n}) '+('^=0x80000000u;' if m==4 else '&=0x7fffffffu;')
    if kind=='Constant':return f'{c}.fr[{n}]={"0.0f" if m==8 else "1.0f"};'
    if kind in ('Sqrt','Rsqrt'):
        # Preserve the established DAZ workaround without a copied context.
        return f'''float value={c}.fr[{n}];
    if({dn} && ({c}.fr_hex({n})&0x7fffffffu)<0x00800000u) value={zero};
    {c}.fr[{n}]={"1.0f/" if kind=='Rsqrt' else ""}std::sqrt(value);'''
    if kind=='Inner':return f'{c}.fr[{n+3}]=fpInner({c}.fr+{n},{c}.fr+{m});'
    if kind=='Transform':return f'fpTransform({c}.fr+{n},{c}.xf);'
    if kind=='SinCos' and native:return f'sinCos({c}.fpul,{c}.fr+{n});'
    if kind=='SinCos':return f'const auto& value=dream::sh4::detail::fsca_table()[{c}.fpul&65535u]; {c}.fr[{n}]=value.s; {c}.fr[{n+1}]=value.c;'
    if kind=='FpulToReg':return f's.r[{n}]={c}.fpul;'
    if kind=='RegToFpul':return f'{c}.fpul=s.r[{n}];'
    raise ValueError('Unsupported direct FP kind '+kind)


def connect_regions(selected,profile,max_length=32,ops=None,min_samples=3):
    """Join sampled straight-line successors while retaining every entry point.

    An interior PREF continues only when it is a no-op; a queue destination
    performs the original flush and ends the region immediately. Forward
    conditional branches can continue on their untaken path; taken paths exit
    with their own exact timing and delay-slot accounting.
    """
    if min_samples<1:raise ValueError('Connection sample threshold must be positive')
    by_entry={r['entry']:r for r in selected};counts=Counter()
    for row in profile.get('functions',[]):
        match=re.search(r'region_([0-9a-f]+)@',row['symbol'])
        if match:counts[int(match[1],16)]+=row['samples']
    for host,pc,mode,cycles in profile.get('guest_samples',[]):
        if (pc&0x1fffffff) in by_entry:counts[pc&0x1fffffff]+=1
    result=[]
    for original in selected:
        region=dict(original,linear=original['linear'][:]);joined=[]
        if counts[region['entry']]>=min_samples:
            while region['linear'] or region['branch'] is not None:
                branch=region['branch'];interior=[]
                if branch is not None:
                    if ops is None:break
                    ins=decode(branch,ops[branch],host=True)
                    if ins.kind not in ('bt','bf','bts','bfs') or ins.target<=branch:break
                    following=by_entry.get(branch+2);interior=[branch]
                else:following=by_entry.get(region['linear'][-1]+2)
                if following is None:break
                length=len(region['linear'])+len(interior)+len(following['linear'])+int(following['branch'] is not None)+int(following['slot'] is not None)
                if length>max_length:break
                joined.append(following['entry'])
                region['linear']+=interior+following['linear']
                region.update(branch=following['branch'],slot=following['slot'])
        if joined:region['connected']=joined
        result.append(region)
    return result


def guarded_sample(profile,ip):
    symbol,obj=profile.get('resolved_ips',{}).get(str(ip),('',''))
    return (obj in ('f355_trace.obj','f355_region.obj') and 'fetch@f355' in symbol
        or obj.startswith(('units-','expansion-')) or obj in
        ('sh4_cycles.obj','addrspace.obj','f355_fp.obj','slots.obj','sh4_interpreter.obj'))


def resume_hooks(selected,profile):
    """Find existing regions sampled in the guarded path, after fetch advanced PC.

    Coverage added through the common dispatcher can still be bypassed by an
    existing graph's internal links. Add label hooks only where the resolved
    host samples show this happening; no new guest bytes are admitted here.
    """
    if not profile.get('resolved_ips'):raise ValueError('Resume profile needs saved host symbol resolution')
    owners=defaultdict(set)
    for region in selected:
        for location in region['linear']+[region['branch'],region['slot']]:
            if location is not None:owners[location].add(region['entry'])
    counts=Counter()
    for ip,pc,*_ in profile.get('guest_samples',[]):
        if not guarded_sample(profile,ip):continue
        # Connected regions and standalone delay-slot entries overlap. Attribute
        # each sample once to every containing region, so the earlier entry can
        # also leave guarded execution before its sampled successor.
        counts.update(owners.get((pc-2)&0x1fffffff,()))
    return {pc for pc,count in counts.items() if count>=3}


def sampled_legacy_blocks(retained,profile):
    """Promote sampled old linear blocks to regions with native branch exits."""
    admitted={b['entry'] for b in retained['blocks']};counts=Counter()
    for row in profile.get('functions',[]):
        match=re.search(r'block_([0-9a-f]+)@',row['symbol'])
        if match and row.get('object')=='fast.obj':counts[int(match[1],16)]+=row['samples']
    return {pc for pc,count in counts.items() if pc in admitted and count>=3}


def operation(op, *, native=False, transfer_size=None):
    i=decode(0,op,host=True)
    if i.kind=='pref':
        # Other queue mappings could reach control registers. Their guarded
        # path remains responsible for changes to the execution environment.
        area='s.area' if native else 'CCN_QACR0.Area'
        return f'''static Result op_{op:04x}(State& s,Memory&,bool) {{
    return (s.r[{i.n}]>>26)==0x38 && {area}!=3 && {area}!=4 ? Result::Memory : Result::Applied;
}}'''
    if i.kind=='external_fp':
        return f'static Result op_{op:04x}(State& s,Memory&,bool) {{ {fp_body(op,native=native)} return Result::Applied; }}'
    if i.kind.startswith('fmov_'):
        load=i.kind in ('fmov_post','fmov_load','fmov_indexload');reg=i.n if load else i.m
        address=f's.r[{i.m if load else i.n}]'+('+s.r[0]' if 'index' in i.kind else '-size' if i.kind=='fmov_pre' else '')
        c='s.cpu' if native else 's.ctx'
        size=f'{transfer_size}u' if transfer_size else 's.cpu.wide()?8u:4u' if native else 's.ctx.fpscr.SZ?8u:4u'
        wide=f'{c}.{"xd_hex" if reg&1 else "dr_hex"}({reg>>1})'
        transfer=(f'const u64 value=mem.readTransfer(address,size); if(size==4) {c}.fr_hex({reg})=u32(value); else {wide}=value;' if load else
            f'const u64 value=size==4?{c}.fr_hex({reg}):{wide};mem.writeTransfer(address,value,size);')
        update=f's.r[{i.m}]+=size;' if i.kind=='fmov_post' else f's.r[{i.n}]=address;' if i.kind=='fmov_pre' else ''
        return f'''static Result op_{op:04x}(State& s,Memory& mem,bool) {{
    const u32 size={size},address={address};
    if(!mem.allowedTransfer(address,size)) return Result::Memory;
    {transfer} {update} return Result::Applied;
}}'''
    text=emit_static(op,native=native).replace('template<bool Direct>\n','').replace('Memory<Direct>','Memory')
    # FD cannot change inside an admitted region. Check FPU availability once
    # at entry, including regions containing only moves or bank/size switches.
    text=text.replace('if (s.ctx.sr.FD) throw SH4ThrownException(s.pc-2,Sh4Ex_FpuDisabled);','')
    if native:
        text=text.replace('s.ctx.sr.getFull()', '(s.cpu.status() | s.t())')
        text=text.replace('s.ctx.fpscr.full','s.cpu.fpscr').replace('s.ctx.','s.cpu.')
    return text


def move_run(linear,ops,start):
    """Consecutive FMOVs between one address and contiguous live FP registers."""
    first=decode(linear[start],ops[linear[start]],host=True)
    if first.kind not in ('fmov_post','fmov_pre') or start+2>=len(linear):return None
    load=first.kind=='fmov_post';base=first.m if load else first.n
    register=lambda ins:ins.n if load else ins.m
    following=decode(linear[start+1],ops[linear[start+1]],host=True)
    stride=(register(following)-register(first))*(1 if load else -1)
    if stride not in (1,2):return None
    end=start+1
    while end<len(linear):
        ins=decode(linear[end],ops[linear[end]],host=True)
        if (ins.kind!=first.kind or (ins.m if load else ins.n)!=base or
            register(ins)!=register(first)+(end-start)*stride*(1 if load else -1)):break
        end+=1
    if end-start<3:return None
    low=register(first) if load else register(decode(linear[end-1],ops[linear[end-1]],host=True))
    return dict(end=end,load=load,base=base,wide=stride==2,bank='xf' if stride==2 and low&1 else 'fr',
        first=low&~1 if stride==2 else low,bytes=(end-start)*stride*4)


def refresh_transfers(text):
    """Refresh guarded FMOV helpers without rediscovering/rebuilding the graph."""
    pattern=r'template<bool Direct>\nstatic Result op_([0-9a-f]{4})\(State& s, Memory<Direct>& mem, bool delay\) \{\n.*?\n\}'
    def replace(match):
        op=int(match[1],16)
        return emit_static(op) if decode(0,op,host=True).kind.startswith('fmov_') else match[0]
    return re.sub(pattern,replace,text,flags=re.S)


def refresh_hooks(text,hooks):
    """Keep retained region entry hooks stable across graph regeneration."""
    marker=' /*driving*/ if constexpr(!Direct) { if(b.fast()) goto next; }'
    text=text.replace(marker,'')
    return re.sub(r'L([0-9a-f]+):',lambda m:m[0]+(marker if int(m[1],16) in hooks else ''),text)


def single_transfers(region,ops):
    """Specialise repeated transfers only while their size mode is invariant."""
    locations=region['linear']+([region['branch']] if region['branch'] else [])+([region['slot']] if region['slot'] else [])
    kinds=[decode(p,ops[p],host=True).kind for p in locations]
    return bool(region.get('connected')) and 'fschg' not in kinds and sum(k.startswith('fmov_') for k in kinds)>=3


def region_source(region,ops,batch_counter=False,*,native=False):
    pc=region['entry'];linear=region['linear'];branch=region['branch'];slot=region['slot']
    locations=linear+([branch] if branch else [])+([slot] if slot else [])
    timing=linear+([slot] if slot else [])+([branch] if branch else [])
    n=len(timing);kinds=[decode(p,ops[p],host=True).kind for p in locations]
    fp='external_fp' in kinds
    uses_fpu=fp or any(k in ('frchg','fschg','push_fpscr','pop_fpul') or k.startswith('fmov_') for k in kinds)
    conditional=branch is not None and decode(branch,ops[branch],host=True).kind in ('bts','bfs')
    specialise=single_transfers(region,ops)
    wide='ctx.regs.wide()' if native else 'ctx.fpscr.SZ'
    disabled='ctx.regs.disabled()' if native else 'ctx.sr.FD'
    mode='!ctx.regs.singleArithmetic()' if native else 'ctx.fpscr.PR || ctx.fpscr.RM>1'
    def call(p,slot=False,whole=False):
        args=f'(s,memory,{str(slot).lower()})'
        generic=f'op_{ops[p]:04x}'+args
        if native and p==0x0c04088e and ops[p]==0x6203 and not slot:
            return '::f355::wheel::takeCommand<op_6203>'+args
        if native and p==0x0c02425c and ops[p]==0x04bd and not slot:
            return '::f355::presentation::cameraYaw<op_04bd>'+args
        if whole and specialise and decode(p,ops[p],host=True).kind.startswith('fmov_'):
            # Both bodies have already tested SZ on entry. Prefixes still
            # share the dynamic operation and FSCHG blocks never specialise.
            other=f'op_{ops[p]:04x}_wide{args}' if native else generic
            return f'(Single?op_{ops[p]:04x}_single{args}:{other})'
        return generic
    def plan(size, name='block', table='plan', codes='timingOps'):
        issue=',ctx.issue' if native else ''
        clock='' if native else 'cycles,'
        return f'static const CyclePlan<{size}> {table}({codes}{issue}); Block<{size}> {name}(ctx,{clock}{table});'
    def delayed(size):
        return f'ctx.delayed={size};' if native else f'accountDelayedRegion({size});'
    def prefetch(j,p):
        reg=decode(p,ops[p],host=True).n
        return f'block.commit({j}); ctx.prefetch(s.r[{reg}],0x{ops[p]:04x}); return {j+1};'
    def flush_queue(j,p):
        i=decode(p,ops[p],host=True)
        if i.kind!='pref':return []
        if j!=len(linear)-1 or branch:return []
        if native:return [prefetch(j,p)]
        # Match the guarded instruction's observable order: commit its prefix,
        # advance fetch PC, invoke the existing hardware handler, then charge
        # PREF. The existing hardware callback performs the full device effect.
        return [f'block.commit({j}); ctx.pc+=2;',
            f'if((s.r[{i.n}]>>26)==0x38) ctx.doSqWrite(s.r[{i.n}],&ctx);',
            f'cycles.executeCycles(0x{ops[p]:04x}); return {j+1};']
    def execute(j,p,whole=False):
        i=decode(p,ops[p],host=True)
        if i.kind in ('bt','bf','bts','bfs'):
            result=[f's.pc=block.pc+{p-pc+2};',f'if(const auto flow=control_{ops[p]:04x}(s); flow.taken) {{']
            if i.delayed:
                if j+1>=len(linear) or linear[j+1]!=p+2:raise ValueError('Interior branch has no linear slot')
                result += [f'if(remaining<{j+2}) return block.commit({j});',
                    f's.pc=block.pc+{p-pc+4};',
                    f'if({call(p+2,True,whole)}!=Result::Applied) return block.sideExit({j});',
                    'static const u16 takenOps[]={'+','.join(f'0x{ops[x]:04x}' for x in linear[:j]+[p+2,p])+'};',
                    plan(j+2,'taken','takenPlan','takenOps'),
                    f'taken.commit({j+2}); ctx.pc=flow.target; {delayed(j+2)} return {j+1};']
            else:result += [f'block.commit({j+1}); ctx.pc=flow.target; return {j+1};']
            return result+['}']
        if i.kind=='pref' and (j!=len(linear)-1 or branch):
            # A real flush publishes the prefix, performs the original host
            # callback, then returns. Subsequent code must be checked afresh.
            flush=[prefetch(j,p)] if native else [f'block.commit({j}); ctx.pc+=2;',
                f'ctx.doSqWrite(s.r[{i.n}],&ctx); cycles.executeCycles(0x{ops[p]:04x}); return {j+1};']
            return [f's.pc=block.pc+{p-pc+2};',
                f'if((s.r[{i.n}]>>26)==0x38) {{',
                f'if(op_{ops[p]:04x}(s,memory,false)!=Result::Applied) return block.sideExit({j});',
                *flush,'}']
        return [f's.pc=block.pc+{p-pc+2};',
            f'if({call(p,whole=whole)}!=Result::Applied) return block.sideExit({j});',
            *flush_queue(j,p)]
    code='static const u16 code[]={'+','.join(f'0x{ops[p]:04x}' for p in locations)+'};'
    charges=','.join(f'0x{ops[p]:04x}' for p in timing)
    args='Context& ctx' if native else 'Sh4Context& ctx,Sh4Cycles& cycles'
    lines=[f'u32 region_{pc:x}({args},u32 budget,u64 remaining) {{',
        code,'static const u16 timingOps[]={'+charges+'};',plan(n)]
    if specialise:lines[0]=f'template<bool Single> static u32 body_{pc:x}({args},u32 budget,u64 remaining) {{'
    if fp:lines.append(f'if({disabled} || {mode}) return 0;')
    elif uses_fpu:lines.append(f'if({disabled}) return 0;')
    # The host charges the last outer instruction atomically (including a taken
    # delay slot). It may cross the deadline; every preceding instruction must
    # finish before it. Avoid rejecting a whole region solely for that last step.
    before_last=len(linear) if branch else n-1
    scale='*ctx.ratio' if native else '*cycles.aotRatio()'
    lines += [f'const bool whole=budget>={n-int(slot is not None)} && remaining>={n} && ctx.cycle_counter>block.timing[{before_last}].cycles{scale};',
        'if(!whole && (!budget || !remaining || ctx.cycle_counter<=0)) return 0;',
        'if(!block.matches(code)) return 0;' if native else '++codeChecks; if(!codeMatches(&mem_b[block.pc&0xffffffu],code)) return 0;']
    prefix=[]
    if linear:
        # Only this cold path checks prefixes. Successful complete regions below
        # retain one entry boundary and one timing commit, without per-op checks.
        # Keep it outlined so optimizer tail-merging cannot add prefix checks to
        # the hot path just to share the otherwise identical instruction bodies.
        context='Context' if native else 'Sh4Context'
        prefix.append(f'F355_DRIVING_COLD static u32 prefix_{pc:x}({context}& ctx,u32 budget,u64 remaining,Block<{n}>& block) {{')
        if not native:prefix.append('auto& cycles=block.cycles;')
        prefix.append(f'State s(ctx); Memory memory{{ctx,0x{pc:x},0x{locations[-1]+2:x}}};')
        for j,p in enumerate(linear):
            prefix += [*execute(j,p),
                f'if(budget=={j+1} || remaining=={j+1} || ctx.cycle_counter<=block.timing[{j+1}].cycles{scale}) return block.commit({j+1});']
        prefix += [f'return block.commit({len(linear)});','}']
        lines.append(f'if(!whole) return prefix_{pc:x}(ctx,budget,remaining,block);')
    else:lines.append('if(!whole) return 0;')
    lines+=[f'State s(ctx); Memory memory{{ctx,0x{pc:x},0x{locations[-1]+2:x}}};']
    j=0
    while j<len(linear):
        move=move_run(linear,ops,j) if region.get('connected') else None
        if move:
            size=move['bytes'];base=move['base']
            bank='ctx.regs' if native else 'ctx'
            register=f'{bank}.{move["bank"]}+{move["first"]}'
            address=f's.r[{base}]'+('' if move['load'] else f'-{size}u')
            lines += ['{',f'const u32 address={address},physical=address&0x1fffffffu,alias=address>>29;',
                f'if({"" if move["wide"] else "!"}{wide} && (alias==0 || alias==4 || alias==5) && !(address&3u) &&',
                f'physical>=0x0c000000u && physical<=0x0d000000u-{size}u && (physical+{size}u<=memory.first || physical>=memory.last)) {{']
            ram='&ctx.ram[physical&0xffffffu]' if native else '&mem_b[physical&0xffffffu]';dest,source=(register,ram) if move['load'] else (ram,register)
            lines += [f'memcpy({dest},{source},{size});',f's.r[{base}]{"+=" if move["load"] else "-="}{size}u;','} else {']
            for index in range(j,move['end']):lines+=execute(index,linear[index],True)
            lines+=['}','}'];j=move['end']
        else:
            lines+=execute(j,linear[j],True);j+=1
    if branch:
        lines += [f's.pc=block.pc+{branch-pc+2};',f'const auto flow=control_{ops[branch]:04x}(s);']
        if conditional:
            # Ordinary region operations have not committed PC or pipeline
            # timing yet. Prepare the alternate timing row only on its exit;
            # taken loop iterations need neither its table lookup nor a copy.
            lines += ['if(!flow.taken) {',
                'static const u16 untakenOps[]={'+','.join(f'0x{ops[p]:04x}' for p in linear+[branch])+'};',
                plan(n-1,'untaken','untakenPlan','untakenOps'),
                f'return untaken.commit({n-1});','}']
        if slot:
            lines += [f's.pc=block.pc+{slot-pc+2};',f'if({call(slot,True,True)}!=Result::Applied) return block.sideExit({len(linear)});']
        lines += [f'block.commit({n});',f'ctx.pc=flow.taken?flow.target:block.pc+{branch-pc+2};']
        if batch_counter and (loop:=counted_stack_loop(region,ops)):
            lines+=emit_counter_batch(loop,native=native)
        if decode(branch,ops[branch],host=True).kind in ('bsr','jsr','bsrf'):
            lines.append(f'ctx.pr=block.pc+{branch-pc+4};')
        if slot:lines.append(delayed(n))
        lines += [f'return {n-int(slot is not None)};']
    else:lines.append(f'return block.commit({n});')
    lines+=['}']
    if specialise:
        forwarded='ctx' if native else 'ctx,cycles'
        lines += [f'u32 region_{pc:x}({args},u32 budget,u64 remaining) {{',
            f'if(!{wide}) return body_{pc:x}<true>({forwarded},budget,remaining);',
            f'return body_{pc:x}<false>({forwarded},budget,remaining);','}']
    return prefix+lines


def unit_header(group,ops,*,native=False):
    linear={ops[p] for r in group for p in r['linear']+([r['slot']] if r['slot'] else [])
        if decode(p,ops[p],host=True).kind not in BRANCHES}
    branches={ops[p] for r in group for p in r['linear']+([r['branch']] if r['branch'] else [])
        if decode(p,ops[p],host=True).kind in BRANCHES}
    lines=['// Private generated game code. Do not distribute.']
    lines += ['#include "fast_region.h"'] if native else [
        '#include "debug/f355_fast_memory.h"','#include "debug/f355_fast_fp.h"',
        '#include "debug/f355_fast_code.h"','#include "hw/sh4/modules/ccn.h"']
    lines += ['#ifdef _MSC_VER','#define F355_DRIVING_COLD __declspec(noinline)',
        '#else','#define F355_DRIVING_COLD __attribute__((noinline,cold))','#endif']
    lines += ['namespace f355::cpu::fast {'] if native else [
        '#include "dream/runtime/sh4/ops.h"','namespace f355fast::driving {',
        'using f355aot::Control;','using Memory=DrivingMemory;']
    return lines+[operation(op,native=native) for op in sorted(linear)]+[emit_control(op) for op in sorted(branches)]


def selected_units(graph,profile,prefix,counts=None):
    units=set();shards=Counter()
    for entry in profile['functions']:
        expansion='@expansion@' in entry['symbol']
        if expansion!=(prefix=='expansion'):continue
        match=re.search(r'unit_(\d+)',entry['symbol'])
        if match:units.add(int(match[1]))
    for obj,count in profile['objects']:
        match=re.fullmatch(prefix+r'-(\d+)\.obj',obj)
        if match:shards[int(match[1])]+=count
    # Folded helper samples identify a shard rather than a caller. Admit bounded
    # neighboring units in the hottest shards, retaining explicit provenance.
    for shard,count in shards.most_common(6):
        if count>=25:units.update(range(shard*128,min((shard+1)*128,len(graph['units']))))
    if counts:
        owner={p:b['unit'] for b in graph['blocks'] for p in b['locations']}
        frequency=Counter()
        for kind in ('call_sites','return_sites'):
            for pc,count in counts[kind]:
                if (pc&0x1fffffff) in owner:frequency[owner[pc&0x1fffffff]]+=count
        units.update(u for u,count in frequency.items() if count>=10000)
    if profile.get('guest_samples'):
        owner={p:b['unit'] for b in graph['blocks'] for p in b['locations']}
        sampled=Counter()
        for host,pc,mode,cycles in profile['guest_samples']:
            unit=owner.get(pc&0x1fffffff,owner.get((pc-2)&0x1fffffff))
            if unit is not None:sampled[unit]+=1
        units.update(u for u,count in sampled.items() if count>=3)
    return units


def onchip_selection(selected,ops,entries,profile=None):
    """Keep the extra memory mapping local to bounded, sampled integer regions."""
    entries=set(entries);by_entry={r['entry']:r for r in selected}
    if len(entries)>64 or not entries<=by_entry.keys():
        raise ValueError('On-chip selection must name at most 64 existing regions')
    samples=Counter((pc-(2 if guarded_sample(profile,ip) else 0))&0x1fffffff
        for ip,pc,_,_ in (profile or {}).get('guest_samples',[]))
    for entry in entries:
        r=by_entry[entry]
        locations=r['linear']+([r['branch']] if r['branch'] else [])+([r['slot']] if r['slot'] else [])
        kinds=[decode(p,ops[p],host=True).kind for p in locations]
        if any(k=='external_fp' or k=='pref' or k.startswith('fmov_') or k in BOUNDARIES for k in kinds):
            raise ValueError('On-chip selection requires an integer region without host callbacks')
        if profile is not None and sum(samples[p] for p in locations)<3:
            raise ValueError('On-chip region lacks measured guest samples')
    return entries


def onchip_source(text):
    # Preserve Result::Memory and the ordinary helpers used by other regions in
    # this shard. Public region names and dispatch entries remain unchanged.
    text=re.sub(r'\bMemory(?=&|\s+memory\b)','OnChipMemory',text)
    return re.sub(r'\bop_([0-9a-f]{4})\b',r'onchip_op_\1',text)


def vram_source(text):
    text=re.sub(r'\bMemory(?=&|\s+memory\b)','VramMemory',text)
    return re.sub(r'\bop_([0-9a-f]{4})\b',r'vram_op_\1',text)


def poll_selection(selected,ops,entries,profile=None):
    entries=onchip_selection(selected,ops,entries,profile)
    for r in selected:
        if r['entry'] not in entries:continue
        decoded=[decode(p,ops[p],host=True) for p in r['linear']]
        branch=decode(r['branch'],ops[r['branch']],host=True) if r['branch'] else None
        if (r['slot'] or [i.kind for i in decoded]!=['pcload','load','tsti'] or
            decoded[0].width!=4 or decoded[1].width!=4 or decoded[0].n!=decoded[1].m or
            decoded[1].n!=0 or not branch or branch.kind not in ('bt','bf') or branch.target!=r['entry']):
            raise ValueError('Status polling requires a read-only literal/load/test/back-edge region')
    return entries


def poll_source(text):
    text=re.sub(r'\bMemory(?=&|\s+memory\b)','PollMemory',text)
    return re.sub(r'\bop_([0-9a-f]{4})\b',r'poll_op_\1',text)


def driving_unit(group,ops,onchip,vram,poll,batched_counters,*,native=False):
    """Use the same lowering for retained files and regrouped host entries."""
    lines=unit_header(group,ops,native=native)
    if native and any(0x0c04088e in r['linear'] for r in group):
        lines.insert(0,'#include "../input/wheel_command.h"')
    if native and any(0x0c02425c in r['linear'] for r in group):
        lines.insert(0,'#include "../presentation/look_behind.h"')
    onchip_ops={ops[p] for r in group if r['entry'] in onchip
        for p in r['linear']+([r['slot']] if r['slot'] else []) if decode(p,ops[p],host=True).kind not in BRANCHES}
    if onchip_ops:
        if not native:lines.insert(1,'#include "debug/f355_fast_onchip.h"')
        lines += [onchip_source(operation(op,native=native)) for op in sorted(onchip_ops)]
    vram_ops={ops[p] for r in group if r['entry'] in vram
        for p in r['linear']+([r['slot']] if r['slot'] else []) if decode(p,ops[p],host=True).kind not in BRANCHES}
    if vram_ops:
        if not native:lines.insert(1,'#include "debug/f355_fast_vram.h"')
        lines += [vram_source(operation(op,native=native)) for op in sorted(vram_ops)]
    poll_ops={ops[p] for r in group if r['entry'] in poll for p in r['linear']}
    if poll_ops:
        if not native:lines.insert(1,'#include "debug/f355_fast_poll.h"')
        lines += [poll_source(operation(op,native=native)) for op in sorted(poll_ops)]
    single_ops={ops[p] for r in group if single_transfers(r,ops)
        for p in r['linear']+([r['slot']] if r['slot'] else []) if decode(p,ops[p],host=True).kind.startswith('fmov_')}
    for op in sorted(single_ops):
        lines.append(operation(op,native=native,transfer_size=4).replace(f'op_{op:04x}(',f'op_{op:04x}_single('))
        if native:
            lines.append(operation(op,native=True,transfer_size=8).replace(f'op_{op:04x}(',f'op_{op:04x}_wide('))
    for r in group:
        body=region_source(r,ops,batch_counter=r['entry'] in batched_counters,native=native)
        transform=onchip_source if r['entry'] in onchip else vram_source if r['entry'] in vram else poll_source if r['entry'] in poll else lambda s:s
        lines += [transform(line) for line in body]
    return '\n'.join(lines+['}',''])


def generate(output,profile_path,counts_path,connect_profile=None,no_connect=False,resume_profile=None,connect_min_samples=None,onchip_entries=(),batch_counter_loops=None,vram_entries=(),poll_entries=()):
    manifest=read(output/'sources.json')
    for item in manifest['files']:
        if identity(ROOT/item['path'])!=item:raise ValueError('Changed source '+item['path'])
    retained=read(output/'fast.json');profile=read(profile_path);counts=read(counts_path)['counters']
    previous=read(output/'driving-fast.json') if (output/'driving-fast.json').exists() else {}
    if connect_min_samples is None:connect_min_samples=previous.get('connect_min_samples',3)
    original=read(output/'generation.json')['original_generation'];base=Path(ROOT/original['path']).parent
    if identity(ROOT/original['path'])!=original:raise ValueError('Changed base generation')
    original_generation=read(base/'generation.json')
    pairs=original_generation['locations'];ops=dict(pairs)
    expansion=read(output/'expansion.json');ops.update(expansion['locations'])
    promoted=set(previous.get('promoted_blocks',[])) | sampled_legacy_blocks(retained,profile)
    excluded={b['entry'] for b in retained['blocks']}-promoted
    continuations={b['entry']+len(b['ops'])*2 for b in retained['blocks'] if b['entry'] not in promoted}
    selected=[];selection={}
    for prefix,path in [('units',base/'graph.json.gz'),('expansion',output/'expansion-graph.json.gz')]:
        graph=json.loads(gzip.decompress(path.read_bytes()));units=selected_units(graph,profile,prefix,counts)
        units.update(previous.get('units',{}).get(prefix,[]))
        selection[prefix]=sorted(units)
        protected_calls={original_generation['call_chain']['call_site']} if original_generation.get('call_chain') else set()
        selected+=regions(graph,ops,units,excluded,protected_calls=protected_calls,cuts=continuations)
    selected=sorted({r['entry']:r for r in selected}.values(),key=lambda r:r['entry'])
    if not no_connect:
        if connect_profile is None and previous.get('connected_profile'):
            connect_profile=ROOT/previous['connected_profile']['path']
            if identity(connect_profile)!=previous['connected_profile']:raise ValueError('Changed connection profile')
        if connect_profile is not None:selected=connect_regions(selected,read(connect_profile),ops=ops,min_samples=connect_min_samples)
    added_onchip=onchip_selection(selected,ops,onchip_entries,profile)
    onchip=onchip_selection(selected,ops,set(previous.get('onchip_entries',[]))|added_onchip)
    # Reuse the bounded sampled-integer contract; these helpers admit only the
    # separately audited 32-bit VRAM mapping, without on-chip or MMIO access.
    added_vram=onchip_selection(selected,ops,vram_entries,profile)
    vram=onchip_selection(selected,ops,set(previous.get('vram_entries',[]))|added_vram)
    if vram&onchip:raise ValueError('Memory specializations must not overlap')
    added_poll=poll_selection(selected,ops,poll_entries,profile)
    poll=poll_selection(selected,ops,set(previous.get('poll_entries',[]))|added_poll)
    if poll&(vram|onchip):raise ValueError('Memory specializations must not overlap')
    if batch_counter_loops is None:batch_counter_loops=previous.get('batch_counter_loops',False)
    batched_counters={r['entry'] for r in selected if batch_counter_loops and r['entry'] in onchip and counted_stack_loop(r,ops)}
    trace_fallbacks={t['entry'] for t in retained['traces']} & {r['entry'] for r in selected}
    files=[]
    def publish(path,text):
        if not path.exists() or path.read_text()!=text:path.write_text(text)
    def write(name,text):
        path=output/name
        publish(path,text)
        files.append(identity(path))
    for start in range(0,len(selected),128):
        group=selected[start:start+128]
        body=driving_unit(group,ops,onchip,vram,poll,batched_counters)
        write(f'driving-fast-{start//128:03}.cpp',body)
    selected_entries={r['entry'] for r in selected}
    retained_entries=[(b['entry'],f'block_{b["entry"]:x}') for b in retained['blocks'] if b['entry'] not in selected_entries]+[(t['entry'],f'{"chain" if t["entry"] in trace_fallbacks else "trace"}_{t["entry"]:x}') for t in retained['traces']]
    handlers=retained_entries+[(r['entry'],f'driving::region_{r["entry"]:x}') for r in selected if r['entry'] not in trace_fallbacks]
    if len(handlers)>=65536:raise ValueError('Direct handler index exceeds u16')
    lines=['// Private generated game code. Do not distribute.','#include "debug/f355_fast_impl.h"','namespace f355fast {']
    lines += [f'u32 {name}(Sh4Context&,Sh4Cycles&,u32,u64);' for pc,name in retained_entries]
    lines.append('namespace driving {')
    pages=defaultdict(dict)
    for j,(pc,name) in enumerate(handlers):pages[pc>>12][(pc&4095)//2]=j+1
    for r in selected:
        pc=r['entry']
        lines.append(f'u32 region_{pc:x}(Sh4Context&,Sh4Cycles&,u32,u64);')
    for page,entries in sorted(pages.items()):lines.append(f'static const u16 page_{page:x}[2048]={{'+','.join(str(entries.get(i,0)) for i in range(2048))+'};')
    if any(p<0xc000 or p>=0xd000 for p in pages):raise ValueError('Direct page outside RAM')
    lines+=['static const u16* const pages[4096]={'+','.join(f'page_{p:x}' if p in pages else 'nullptr' for p in range(0xc000,0xd000))+'};',
        'u16 lookup(u32 pc) { const auto page=pages[(pc-0x0c000000u)>>12]; return page?page[(pc&4095)>>1]:0; }','}',
        'using Handler=u32(*)(Sh4Context&,Sh4Cycles&,u32,u64);',
        'static const Handler handlers[]={nullptr,'+','.join(name for pc,name in handlers)+'};',
        'u32 drivingGenerated(Sh4Context& c,Sh4Cycles& cycles,u32 budget,u64 remaining) {',
        'const auto handler=handlers[driving::lookup(c.pc&0x1fffffffu)];',
        'return handler?handler(c,cycles,budget,remaining):0;}']
    dispatch_text='\n'.join(lines+['}',''])
    old_blocks=[[(b['entry']+j*2,op) for j,op in enumerate(b['ops'])] for b in retained['blocks']]
    text=retained_source(old_blocks,retained['traces'],batch_traces=True)
    text=text[:text.index('u32 generated(')]+'}\n'
    text=text.replace('static u32 block_','u32 block_').replace('static u32 trace_','u32 trace_')
    # Preserve the proven batched trace as first choice. When its whole-trace
    # admission fails, the ordinary graph region can still retire a precise
    # prefix, including the atomic call/slot, over live state.
    for pc in sorted(trace_fallbacks):
        text+=f'''namespace f355fast {{
namespace driving {{ u32 region_{pc:x}(Sh4Context&,Sh4Cycles&,u32,u64); }}
u32 chain_{pc:x}(Sh4Context& ctx,Sh4Cycles& cycles,u32 budget,u64 remaining) {{
    const u32 n=trace_{pc:x}(ctx,cycles,budget,remaining);
    return n?n:driving::region_{pc:x}(ctx,cycles,budget,remaining);
}}
}}
'''
    # Stay in direct execution across region transfers. Re-entering the generic
    # graph after every block repeats lookup, context and accounting work. Slots
    # publish their native count separately; subtract both kinds from the limit.
    # Keep the chaining loop beside its lookup/table so the compiler can inline
    # dispatch rather than crossing another function boundary for every region.
    dispatch_text+='''
namespace f355static::detail { extern u64 native; }
namespace f355fast {
u32 drivingGenerated(Sh4Context&,Sh4Cycles&,u32,u64);
u32 generated(Sh4Context& ctx,Sh4Cycles& cycles,u32 budget,u64 remaining) {
    u32 done=0;
    while(budget && remaining && ctx.cycle_counter>0) {
        const u32 physical=ctx.pc&0x1fffffffu,alias=ctx.pc>>29;
        if((ctx.pc&1) || (alias!=0 && alias!=4 && alias!=5) || physical<0x0c000000u || physical>=0x0d000000u) break;
        const auto pipeline=cycles.aotPipeline();lastPipelineMemory=pipeline.memoryOps;
        if(pipeline.memoryOps>std::numeric_limits<int>::max()-32 || unsigned(pipeline.unit)>=6) break;
        const u64 before=f355static::detail::native;
        const u32 n=drivingGenerated(ctx,cycles,budget,remaining);
        if(!n) break;
        remaining-=n+(f355static::detail::native-before);
        budget-=n;done+=n;
    }
    return done;
}
}
'''
    write('fast.cpp',text)
    write('driving-fast-dispatch.cpp',dispatch_text)
    entries={r['entry'] for r in selected}
    # A retained block's continuation is reached by the direct loop above.
    # Existing hooks remain; new continuation-only regions need no large native
    # shard rebuild merely to add another label hook.
    old_hooks=set(previous.get('hooks',[r['entry'] for r in previous.get('regions',[])]))
    # Preserve existing label hooks. New coverage is entered through the common
    # dispatch gate and direct chaining, avoiding rewrites of large native units.
    hooks=old_hooks if previous else entries-continuations
    if resume_profile is None and previous.get('resume_profile'):
        resume_profile=ROOT/previous['resume_profile']['path']
        if identity(resume_profile)!=previous['resume_profile']:raise ValueError('Changed resume profile')
    if resume_profile is not None:
        hooks=hooks | (resume_hooks(selected,read(resume_profile))-trace_fallbacks)
    for item in manifest['files']:
        path=ROOT/item['path']
        if path.suffix=='.cpp' and not path.name.startswith('driving-fast-') and path.name!='fast.cpp':
            publish(path,refresh_transfers(path.read_text()));item.update(identity(path))
        if path.name=='dispatch.cpp':
            text=path.read_text();entry='u32 generatedDispatch(Execution& b,bool direct) {'
            hook=' /*driving*/ if(!direct && b.fast()) return b.done;'
            text=text.replace(entry+hook,entry).replace(entry,entry+hook)
            publish(path,text);item.update(identity(path))
        if re.fullmatch(r'(units|expansion)-\d+\.cpp',path.name):
            text=path.read_text()
            # Remove only hooks owned by this extension; preserve yesterday's.
            text=refresh_hooks(text,hooks)
            if path.read_text()!=text:path.write_text(text)
            item.update(identity(path))
    manifest['files']=[p for p in manifest['files'] if not Path(p['path']).name.startswith('driving-fast-') and Path(p['path']).name!='fast.cpp']+files
    publish(output/'sources.json',json.dumps(manifest,indent=2)+'\n')
    publish(output/'kernel.inc','// Split native graph: '+identity(output/'sources.json')['sha256']+'\n')
    publish(output/'kernel.inc.sources.cmake',cmake_sources(manifest['files']))
    generation=read(output/'generation.json');generation.update(generated=identity(output/'kernel.inc'),manifest=identity(output/'sources.json'),sources=len(manifest['files']))
    publish(output/'generation.json',json.dumps(generation,indent=2)+'\n')
    retained['generated']=identity(output/'fast.cpp');publish(output/'fast.json',json.dumps(retained,indent=2)+'\n')
    result=dict(profile=identity(profile_path),units=selection,regions=selected,opcodes=[[p,ops[p]] for p in sorted({p for r in selected for p in r['linear']+([r['branch']] if r['branch'] else [])+([r['slot']] if r['slot'] else [])})],sources=files)
    result['compiler']=[identity(ROOT/p) for p in ('src/recompiler/discovery/driving_fast.py','src/recompiler/discovery/live_pilot.py',
        'src/recompiler/discovery/fast.py','src/recompiler/discovery/fast_trace.py','src/recompiler/sh4.py','src/recompiler/live.py','src/recompiler/dream_live/fp.py')]
    result['counts']=identity(counts_path)
    if onchip:
        result['onchip_entries']=sorted(onchip)
        result['onchip_selections']=previous.get('onchip_selections',[])+(
            [dict(entries=sorted(added_onchip),profile=identity(profile_path))] if added_onchip else [])
    if batch_counter_loops:
        result.update(batch_counter_loops=True,batched_counters=sorted(batched_counters))
    if vram:
        result['vram_entries']=sorted(vram)
        result['vram_selections']=previous.get('vram_selections',[])+(
            [dict(entries=sorted(added_vram),profile=identity(profile_path))] if added_vram else [])
    if poll:
        result['poll_entries']=sorted(poll)
        result['poll_selections']=previous.get('poll_selections',[])+(
            [dict(entries=sorted(added_poll),profile=identity(profile_path))] if added_poll else [])
    if connect_profile is not None and not no_connect:
        result.update(connected_profile=identity(connect_profile),connect_min_samples=connect_min_samples)
    if resume_profile is not None:result['resume_profile']=identity(resume_profile)
    result['hooks']=sorted(hooks)
    result['promoted_blocks']=sorted(promoted & selected_entries)
    result['profiles']=list({p['path']:p for p in previous.get('profiles',[previous['profile']] if previous else [])+[identity(profile_path)]}.values())
    publish(output/'driving-fast.json',json.dumps(result,indent=2)+'\n')
    print(json.dumps(dict(regions=len(selected),locations=len(result['opcodes']),shards=len(files),connected=sum('connected' in r for r in selected),new_hooks=len(hooks-old_hooks))))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--profile',type=Path,default=ROOT/'private/recomp/static-v1/driving/driving-profile.json')
    p.add_argument('--counts',type=Path,default=ROOT/'private/recomp/static-v1/driving/native.json')
    group=p.add_mutually_exclusive_group()
    group.add_argument('--connect-profile',type=Path,help='Join sampled straight-line region successors')
    group.add_argument('--no-connect',action='store_true',help='Generate the original region boundaries for a comparison')
    p.add_argument('--resume-profile',type=Path,help='Add sampled guarded-path entry hooks to existing regions')
    p.add_argument('--connect-min-samples',type=int,help='Minimum samples to join a region; defaults to retained threshold or 3')
    p.add_argument('--onchip-entry',type=lambda s:int(s,0),action='append',default=[],help='Admit enabled on-chip RAM in a sampled integer region (repeatable, at most 64)')
    p.add_argument('--batch-counter-loops',action='store_true',default=None,help='Batch recognized counted loops within sampled on-chip regions, preserving scheduler and pipeline boundaries')
    p.add_argument('--vram-entry',type=lambda s:int(s,0),action='append',default=[],help='Admit aligned 16/32-bit host VRAM accesses in a sampled integer region (repeatable, at most 64)')
    p.add_argument('--poll-entry',type=lambda s:int(s,0),action='append',default=[],help='Admit read-only normal-interrupt-status polling in a sampled literal/load/test/back-edge region')
    a=p.parse_args();generate(ROOT/'private/recomp/static-v1/feasibility/generated',a.profile,a.counts,a.connect_profile,a.no_connect,a.resume_profile,a.connect_min_samples,a.onchip_entry,a.batch_counter_loops,a.vram_entry,a.poll_entry)
