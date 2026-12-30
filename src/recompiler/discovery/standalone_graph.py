"""Emit a single guarded graph with live fetch checks and native entry points."""
from collections import defaultdict

import graph
from graph_split import delay_slot_pairs, slot_source
from native_graph import camera_transfer, operation, slots, wheel_transfer
from standalone_fast import GUARDED_CALL as CALL_SITE
from native_unit import batches, publish
from sh4 import decode

# The guarded translation only constrains this one profiled indirect call.
CALL_TARGET = 0x0c021ae0
HEADER = '#include "guarded.h"\nnamespace f355::cpu::guarded {\n'


def definitions(words):
    # Execution::rte owns exception return and its atomic delay slot.
    return HEADER + ''.join(operation(op) + '\n' for op in sorted(set(words))
                            if decode(0, op, host=True).kind != 'rte')


def unit(index, pcs, ops, hooks, poll):
    """All selected words are valid resume points, including delay slots."""
    local = set(pcs)
    yield f'u32 unit_{index}(Execution& b) {{'
    yield 'next: if(!canonical(b.ctx.pc) || (b.ctx.pc&1)) return b.done;'
    yield '++counts.dispatches; switch(b.ctx.pc&0x1fffffffu) {'
    for pc in pcs:
        yield f'case 0x{pc:x}:goto L{pc:x};'
    yield 'default:return b.done;}'
    for pc in pcs:
        op = ops[pc]
        ins = decode(pc, op, host=True)
        yield f'L{pc:x}:'
        if pc in hooks:
            stop = ' if(b.ctx.backend.fastEnabled() && b.done) return b.done;' if pc == poll else ''
            yield 'if(!b.ctx.direct) { if(b.fast()) goto next;' + stop + ' }'
        if ins.kind == 'rte':
            call = 'b.rte()'
        elif ins.flow == 'linear':
            call = f'b.step<op_{op:04x}>(0x{op:04x}u)'
        else:
            call = f'b.branch<control_{op:04x}>(0x{op:04x}u)'
        yield f'if(!{call}) return b.done;'
        yield 'if(!b.linked) goto next;'
        if ins.flow == 'linear' and ins.kind not in graph.REDIRECTS:
            yield f'++counts.directLinks; goto L{pc+2:x};' if pc + 2 in local else 'return b.done;'
        else:
            # Only link in this unit. Dynamic successors still dispatch on
            # the actual PC, never a presumed register or return value.
            if ins.target in local:
                yield (f'if(canonical(b.ctx.pc) && (b.ctx.pc&0x1fffffffu)==0x{ins.target:x}u) '
                       f'{{ ++counts.directLinks; goto L{ins.target:x}; }}')
            yield 'goto next;'
    yield '}'


def dispatcher(plan, pairs, identity):
    units = range(len(plan['units']))
    if len(units) >= 65536:
        raise ValueError('Graph lookup exceeds u16')
    lookup = graph.emit(plan, pairs, unit_indices=[], dispatch=False)
    names = [f'unit_{i}' for i in units]
    return '\n'.join([HEADER, *lookup, *(f'u32 {name}(Execution&);' for name in names),
        'static u32 (*const units[])(Execution&)={nullptr,' + ','.join(names) + '};',
        'u32 generatedDispatch(Execution& b) {',
        '    if(!b.ctx.direct && b.fast()) return b.done;',
        '    const auto run=units[graphUnit(b.ctx.pc&0x1fffffffu)];',
        '    return run ? run(b) : b.done;',
        '}',
        f'const char* identity="{identity}";',
        'bool admittedCall(u32 pc,u32 target) {',
        f'    return pc!=0x{CALL_SITE:x}u || (canonical(target) && (target&0x1fffffffu)==0x{CALL_TARGET:x}u);',
        '}', '}', ''])


def variants(pairs):
    lines = [definitions(op for _, op in pairs), 'bool variant(Execution& b,u16 opcode) {',
             'switch((b.ctx.pc-2)&0x1fffffffu) {']
    for pc, op in pairs:
        lines.append(f'case 0x{pc:x}: if(opcode!=0x{op:04x}u) return false; '
                     f'b.apply<op_{op:04x}>(opcode); return true;')
    return '\n'.join(lines + ['default: return false;', '}', '}', '}', ''])


def generate(output, ops, alternate, identity, hooks, poll):
    pairs = sorted(ops.items())
    plan = graph.build(defaultdict(dict), pairs)
    names = []
    groups = [[pc for j in group for pc in plan['blocks'][j]['locations']]
              for group in plan['units']]
    if sorted(pc for pcs in groups for pc in pcs) != sorted(ops):
        raise ValueError('Incomplete or overlapping graph units')
    for number, indices in enumerate(batches(range(len(groups)))):
        name = f'cpu-units-{number:03}.cpp'
        prefix = definitions(ops[p] for i in indices for p in groups[i])
        lines = (line for i in indices for line in unit(i, groups[i], ops, hooks, poll))
        publish(output / name, camera_transfer(wheel_transfer(prefix + '\n'.join(lines) + '\n}\n')))
        names.append(name)
    delay = delay_slot_pairs(pairs)
    prefix = definitions(op for pc, op in delay if decode(pc, op, host=True).flow == 'linear')
    publish(output / 'cpu-slots.cpp', prefix + slots('\n'.join(slot_source(delay))))
    publish(output / 'cpu-variants.cpp', variants(alternate))
    publish(output / 'cpu-dispatch.cpp', dispatcher(plan, pairs, identity))
    return names + ['cpu-slots.cpp', 'cpu-variants.cpp', 'cpu-dispatch.cpp'], len(groups)
