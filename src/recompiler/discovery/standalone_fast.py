"""Build native driving regions from the USA scheduling hints and selected words."""
from collections import defaultdict
import tomllib

import fast
from driving_fast import BRANCHES, supported
from fast_trace import discover
from native_core import native_blocks, handler_table, dispatch_loop
from native_unit import SPECIAL, addresses, batches, emit, partition, publish
from roots import ROOT
from sh4 import decode

PROFILE = ROOT / 'config/usa-driving.toml'
# This indirect call must always go through the guarded target check.
GUARDED_CALL = 0x0c021a32


def region(ops, pc, mode, length):
    if mode not in ('run', 'branch') or not 0 <= length <= 32 or pc & 1:
        raise ValueError(f'Invalid driving region at {pc:#x}')
    end = pc + 2 * length
    branch = end if mode == 'branch' else None
    if branch is not None and branch not in ops:
        raise ValueError(f'Unselected terminal branch at {branch:#x}')
    slot = end + 2 if branch and decode(end, ops[end], host=True).delayed else None
    result = dict(entry=pc, linear=list(range(pc, end, 2)), branch=branch, slot=slot)
    span = addresses(result)
    if not 1 <= len(span) <= 32 or any(p not in ops for p in span):
        raise ValueError(f'Unselected driving region at {pc:#x}')
    return result


def reentries(hints, ops):
    """Short runs entered by the dispatcher after a deadline or a branch.

    They have no inline hooks and cannot change the joins or specialisations
    of the original schedule. Validate every word against the selected graph.
    """
    runs = {}
    for key, starts in hints.items():
        mode, length = key.split('_')
        for pc in starts:
            run = region(ops, pc, mode, int(length))
            if pc in runs or GUARDED_CALL in addresses(run):
                raise ValueError(f'Invalid re-entry at {pc:#x}')
            for p in addresses(run):
                if p == run['branch']:
                    if decode(p, ops[p], host=True).kind not in BRANCHES:
                        raise ValueError(f'Invalid branch at {p:#x}')
                elif not supported(p, ops[p], p == run['slot']):
                    raise ValueError(f'Invalid re-entry operation at {p:#x}')
            runs[pc] = run
    return [runs[p] for p in sorted(runs)]


def emit_reentries(output, runs, ops):
    names = []
    for index, group in enumerate(batches(runs)):
        name = f'cpu-resume-{index:03}.cpp'
        publish(output / name, emit(group, ops, native=True))
        names.append(name)
    return names


def schedule(profile, ops):
    regions = []
    hooks = set(profile['resume'])
    for table in ('dispatch', 'inline'):
        for key, starts in profile[table].items():
            mode, length = key.split('_')
            regions.extend(region(ops, pc, mode, int(length)) for pc in starts)
            if table == 'inline':
                hooks.update(starts)
    regions.sort(key=lambda r: r['entry'])
    # An interior entry is a joined successor. Its own entry point must
    # survive, including when it is the final branch. A delay slot alone
    # does not join regions. Joined runs enable grouped register transfers.
    entries = {r['entry'] for r in regions}
    for r in regions:
        body = r['linear'] + ([r['branch']] if r['branch'] is not None else [])
        joined = [p for p in body[1:] if p in entries]
        if joined:
            r['connected'] = joined
    native, host, _, _ = partition(dict(profile, regions=regions, opcodes=ops))
    if host:
        raise ValueError('Driving regions must be entirely native')
    blocks = {}
    for length, starts in profile['integer'].items():
        for pc in starts:
            if pc in blocks or not 3 <= int(length) <= 16:
                raise ValueError(f'Invalid integer run at {pc:#x}')
            blocks[pc] = [(p, ops[p]) for p in range(pc, pc + 2 * int(length), 2)]
    hooks.update(blocks)
    # Recheck the complete polling pattern and its guarded callback against
    # the selected instructions before allowing the batched implementation.
    pc = profile['poll_loop']
    head = dict(unit=0, entry=pc, locations=[pc, pc + 2, pc + 4],
                edges=[dict(kind='call', target=profile['poll_leaf'])])
    traces = discover({'blocks': [head]}, ops, {0})
    if len(traces) != 1 or pc not in entries:
        raise ValueError('Missing guarded polling loop or its ordinary fallback')
    hooks.add(pc)
    if hooks - ops.keys():
        raise ValueError('Fast resume outside selected instructions')
    return native, blocks, traces[0], hooks


def dispatch(entries, blocks, chain):
    retained = sorted(set(blocks) - set(entries))
    lines = ['#include "dispatch.h"', 'namespace f355::cpu::fast {', 'namespace retained {',
             'u32 trace(Context&,Totals&,u32,u64);']
    lines += [f'u32 block_{pc:x}(Context&,u32,u64);' for pc in retained]
    lines.append('}')
    lines += [f'u32 region_{pc:x}(Context&,u32,u64);' for pc in entries]
    handlers = [(pc, f'retained::block_{pc:x}') for pc in retained]
    handlers += [(pc, f'region_{pc:x}') for pc in entries]
    if len(handlers) >= 65536:
        raise ValueError('Driving table exceeds u16')
    pages = defaultdict(dict)
    for index, (pc, name) in enumerate(handlers, 1):
        pages[pc >> 12][(pc & 4095) // 2] = index
    for page, values in sorted(pages.items()):
        data = ','.join(str(values.get(i, 0)) for i in range(2048))
        lines.append(f'static const u16 page_{page:x}[2048]={{{data}}};')
    table = ','.join(f'page_{p:x}' if p in pages else 'nullptr' for p in range(0xc000, 0xd000))
    lines += [f'static const u16* const pages[4096]={{{table}}};',
              'static const Handler handlers[]={nullptr,' + ','.join(name for _, name in handlers) + '};',
              handler_table(max(pages) - 0xc000 + 1), dispatch_loop(chain)]
    return '\n'.join(lines)


def generate(output, ops):
    with PROFILE.open('rb') as stream:
        profile = tomllib.load(stream)
    regions, blocks, trace, hooks = schedule(profile, ops)
    specials = [set(profile[k]) for k in SPECIAL]
    names = []
    for index, group in enumerate(batches(regions)):
        name = f'cpu-driving-{index:03}.cpp'
        publish(output / name, emit(group, ops, native=True, specials=specials))
        names.append(name)
    extra = reentries(profile.get('reentry', {}), ops)
    if {r['entry'] for r in extra} & ({r['entry'] for r in regions} | blocks.keys()):
        raise ValueError('Re-entry shadows an existing handler')
    names.extend(emit_reentries(output, extra, ops))
    chain = f"{trace['entry']:x}"
    body = fast.source(list(blocks.values()), [trace], batch_traces=True, definitions_only=True)
    publish(output / 'cpu-fast.cpp', native_blocks(body, chain))
    publish(output / 'cpu-fast-dispatch.cpp', dispatch([r['entry'] for r in regions + extra], blocks, chain))
    return names + ['cpu-fast.cpp', 'cpu-fast-dispatch.cpp'], hooks, trace['entry']
