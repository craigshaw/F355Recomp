"""Direct driving regions preserve transfers and explicit semantic boundaries."""
import sys
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from driving_fast import regions,region_source,operation,supported,connect_regions,resume_hooks,move_run,refresh_transfers,single_transfers,sampled_legacy_blocks,onchip_selection,onchip_source,vram_source
from live_pilot import emit_static
from fast_trace import counted_stack_loop
from driving_fast import driving_unit,poll_selection


class DrivingFastTests(unittest.TestCase):
    def test_resume_hooks_include_connected_owner_without_duplicate_samples(self):
        pc=0xc010000
        selected=[dict(entry=pc,linear=[pc,pc+2,pc+4],branch=pc+6,slot=pc+8,connected=[pc+4]),
            dict(entry=pc+4,linear=[pc+4],branch=pc+6,slot=pc+8),
            dict(entry=pc+8,linear=[pc+8],branch=None,slot=None)]
        profile=dict(guest_samples=[[1,pc+2,0,0],[1,pc+6,0,0],[1,pc+10,0,0]],
            resolved_ips={'1':['fetch','addrspace.obj']})
        self.assertEqual(resume_hooks(selected,profile),{pc})
        profile['guest_samples'].append([1,pc+8,0,0])
        self.assertEqual(resume_hooks(selected,profile),{pc,pc+4})

    def test_resume_hooks_include_branch_owner_of_standalone_delay_slot(self):
        pc=0xc010000
        selected=[dict(entry=pc,linear=[pc],branch=pc+2,slot=pc+4),
            dict(entry=pc+4,linear=[pc+4],branch=None,slot=None)]
        profile=dict(guest_samples=[[1,pc+2,0,0]]+[[1,pc+6,0,0]]*2,
            resolved_ips={'1':['fetch','sh4_interpreter.obj']})
        self.assertEqual(resume_hooks(selected,profile),{pc})
        profile['guest_samples'].append([1,pc+6,0,0])
        self.assertEqual(resume_hooks(selected,profile),{pc,pc+4})

    def test_resume_hooks_accept_fetch_hooks_but_not_other_diagnostics(self):
        pc=0xc010000;r=dict(entry=pc,linear=[pc,pc+2],branch=None,slot=None)
        p=dict(guest_samples=[[1,pc+2,0,0]]*3,resolved_ips={'1':['?fetch@f355trace@@','f355_trace.obj']})
        self.assertEqual(resume_hooks([r],p),{pc})
        p['resolved_ips']['1']=['?finish@f355trace@@','f355_trace.obj']
        self.assertEqual(resume_hooks([r],p),set())

    def test_status_polling_rejects_writes_and_other_region_forms(self):
        pc=0xc010000;ops={pc+2*j:op for j,op in enumerate((0xd313,0x6032,0xc808,0x89fb))}
        r=dict(entry=pc,linear=list(ops)[:-1],branch=pc+6,slot=None)
        profile=dict(guest_samples=[[1,pc,0,0]]*3)
        self.assertEqual(poll_selection([r],ops,[pc],profile),{pc})
        for off,op in ((2,0x2302),(2,0x6042),(2,0x6132),(0,0x9313),(6,0x8900)):
            with self.assertRaises(ValueError):poll_selection([r],{**ops,pc+off:op},[pc],profile)

    def test_vram_region_keeps_precise_memory_exit_and_original_entry(self):
        pc=0xc010000;ops={pc+2*j:op for j,op in enumerate((0x6046,0x2106,0x4710,0x8bfb))}
        region=dict(entry=pc,linear=list(ops)[:-1],branch=pc+6,slot=None)
        source=vram_source(operation(0x2106)+'\n'+'\n'.join(region_source(region,ops)))
        self.assertIn('VramMemory& mem',source)
        self.assertIn('VramMemory memory{ctx',source)
        self.assertIn('Result::Memory',source)
        self.assertIn('return block.sideExit(1)',source)
        self.assertIn('u32 region_c010000(',source)
        self.assertIn('vram_op_2106(s,memory,false)',source)
        self.assertNotIn('OnChipMemory',source)

    def test_counted_loop_requires_invariant_base_bound_and_exact_back_edge(self):
        pc=0xc008000;ops={pc+2*j:op for j,op in enumerate((0x51f2,0x7101,0x1f12,0x931b,0x52f2,0x3233,0x8bf8))}
        r=dict(entry=pc,linear=list(ops)[:-1],branch=pc+12,slot=None)
        self.assertEqual(counted_stack_loop(r,ops),dict(base=15,counter=1,observed=2,bound=3,offset=8,literal=pc+0x40))
        for offset,op in ((2,0x7102),(4,0x1f11),(6,0x911b),(8,0x5212),(10,0x3323),(12,0x8bf7)):
            self.assertIsNone(counted_stack_loop(r,{**ops,pc+offset:op}))
        self.assertIsNone(counted_stack_loop(dict(r,slot=pc+14),ops))
        self.assertNotIn('untilExit','\n'.join(region_source(r,ops)))
        source='\n'.join(region_source(r,ops,batch_counter=True))
        self.assertIn('u64(untilExit-1)',source)
        self.assertIn('u64((ctx.cycle_counter-1)/charge)',source)
        self.assertIn('(remaining-7)/7',source)
        self.assertIn('physical+4u<=0xc008040u',source)

    def test_onchip_selection_requires_bounded_sampled_integer_regions(self):
        pc=0xc008000;ops={pc:0x51f2,pc+2:0x7101}
        rs=[dict(entry=pc,linear=list(ops),branch=None,slot=None)]
        profile=dict(guest_samples=[[1,pc|0xa0000000,0,0]]*3)
        self.assertEqual(onchip_selection(rs,ops,[pc],profile),{pc})
        for entries,samples in (([pc+2],profile),([pc],{}),(range(65),profile)):
            with self.assertRaises(ValueError):onchip_selection(rs,ops,entries,samples)
        for op in (0xf120,0xf429,0x0083,0x400e):
            with self.assertRaises(ValueError):onchip_selection(rs,{**ops,pc:op},[pc],profile)

    def test_onchip_helpers_preserve_memory_exit_and_public_region_names(self):
        pc=0xc008000;ops={pc:0x51f2,pc+2:0x7101}
        source=operation(ops[pc])+'\n'+'\n'.join(region_source(dict(entry=pc,linear=list(ops),branch=None,slot=None),ops))
        changed=onchip_source(source)
        self.assertIn('OnChipMemory& mem',changed)
        self.assertIn('OnChipMemory memory{ctx',changed)
        self.assertIn('Result::Memory',changed)
        self.assertIn('u32 region_c008000(',changed)
        self.assertIn('onchip_op_51f2(s,memory,false)',changed)
        self.assertIn('static Result onchip_op_51f2(',changed)
        self.assertNotIn('Result::OnChipMemory',changed)

    def test_onchip_samples_distinguish_guarded_next_pc_from_direct_entry(self):
        pc=0xc008000;ops={pc:0x51f2}
        rs=[dict(entry=pc,linear=[pc],branch=None,slot=None)]
        profile=dict(guest_samples=[[1,pc+2,0,0]]*3,
            resolved_ips={'1':['fetch','addrspace.obj']})
        self.assertEqual(onchip_selection(rs,ops,[pc],profile),{pc})
        profile['resolved_ips']['1']=['region','driving-fast-001.obj']
        with self.assertRaises(ValueError):onchip_selection(rs,ops,[pc],profile)
        profile['guest_samples']=[[1,pc,0,0]]*3
        self.assertEqual(onchip_selection(rs,ops,[pc],profile),{pc})

    def test_only_sampled_admitted_legacy_blocks_are_promoted(self):
        retained=dict(blocks=[dict(entry=0xc095540),dict(entry=0xc095622)])
        profile=dict(functions=[dict(symbol='?block_c095540@f355fast',object='fast.obj',samples=3),
            dict(symbol='?block_c095622@f355fast',object='fast.obj',samples=2),
            dict(symbol='?block_c012340@f355fast',object='fast.obj',samples=30),
            dict(symbol='?trace_c095622@f355fast',object='fast.obj',samples=30)])
        self.assertEqual(sampled_legacy_blocks(retained,profile),{0xc095540})

    def test_single_transfer_specialisation_stops_at_size_mode_changes(self):
        pc=0xc010000;ops={pc+2*j:op for j,op in enumerate((0xf60b,0xf1fd,0xf66b,0x74e0,0xf64b))}
        region=dict(entry=pc,linear=list(ops),branch=None,slot=None,connected=[pc+4])
        self.assertTrue(single_transfers(region,ops))
        source='\n'.join(region_source(region,ops))
        self.assertIn('if(!ctx.fpscr.SZ) return body_c010000<true>',source)
        self.assertIn('Single?op_f66b_single',source)
        native=driving_unit([region],ops,set(),set(),set(),set(),native=True)
        self.assertIn('if(!ctx.regs.wide()) return body_c010000<true>',native)
        self.assertIn('Single?op_f66b_single(s,memory,false):op_f66b_wide(s,memory,false)',native)
        self.assertIn('const u32 size=8u,address=s.r[6]',native)
        self.assertIn('const u32 size=4u,address=s.r[6]',native)
        self.assertIn('const u32 size=s.cpu.wide()?8u:4u,address=s.r[6]',native)
        self.assertNotIn('op_f66b_wide',source)
        # A size switch anywhere, including the delay slot, invalidates this
        # one entry-time mode decision. Bank switches leave size unchanged.
        ops[pc+2]=0xfbfd
        self.assertTrue(single_transfers(region,ops))
        ops[pc+2]=0xf3fd
        self.assertFalse(single_transfers(region,ops))
        self.assertNotIn('Single?', '\n'.join(region_source(region,ops)))
        ops[pc+2]=0xf1fd;ops[pc+10]=0x000b;ops[pc+12]=0xf3fd
        region.update(branch=pc+10,slot=pc+12)
        self.assertFalse(single_transfers(region,ops))
        self.assertNotIn('_wide(',driving_unit([region],ops,set(),set(),set(),set(),native=True))

    def test_guarded_transfer_refresh_keeps_wide_access_atomic(self):
        old=emit_static(0xf64b).replace('mem.writeTransfer(address,value,size);',
            'mem.write(address,u32(value),4); if(size==8) mem.write(address+4,u32(value>>32),4);')
        integer=emit_static(0xe001)
        source=refresh_transfers(old+'\n'+integer)
        self.assertIn('mem.writeTransfer(address,value,size);',source)
        self.assertIn(integer,source)
        self.assertEqual(source,refresh_transfers(source))

    def test_contiguous_moves_copy_live_registers_only_after_full_ram_admission(self):
        pc=0xc010000;ops={pc+2*j:0xf049+j*0x100 for j in range(4)}
        run=move_run(list(ops),ops,0)
        self.assertEqual((run['bytes'],run['base'],run['wide'],run['first']),(16,4,False,0))
        r=dict(entry=pc,linear=list(ops),branch=None,slot=None,connected=[pc+4])
        body='\n'.join(region_source(r,ops))
        self.assertIn('!ctx.fpscr.SZ',body)
        self.assertIn('physical+16u<=memory.first || physical>=memory.last',body)
        self.assertIn('memcpy(ctx.fr+0,&mem_b[physical&0xffffffu],16)',body)
        self.assertIn('if(op_f349(s,memory,false)!=Result::Applied)',body)
        # Wide odd-register encodings address contiguous XF pairs; changing
        # direction or the address register cannot be batched.
        wide={pc+2*j:0xf4fb-j*0x20 for j in range(3)}
        run=move_run(list(wide),wide,0)
        self.assertEqual((run['bytes'],run['bank'],run['first']),(24,'xf',10))
        wide[pc+2]=0xf5db
        self.assertIsNone(move_run(list(wide),wide,0))

    def test_resume_hooks_require_guarded_samples_inside_existing_regions(self):
        pc=0xc010000
        selected=[dict(entry=pc,linear=[pc,pc+2],branch=pc+4,slot=pc+6)]
        profile=dict(guest_samples=[[1,pc+4,0,0]]*3+[[2,pc+20,0,0]]*4,
            resolved_ips={'1':['fp','f355_fp.obj'],'2':['fetch','sh4_interpreter.obj']})
        self.assertEqual(resume_hooks(selected,profile),{pc})
        profile['resolved_ips']['1']=['region','driving-fast-000.obj']
        self.assertEqual(resume_hooks(selected,profile),set())

    def test_direct_fp_has_no_context_copy_or_bridge(self):
        for op in (0xf120,0xf12e,0xf1ed,0xf1fd,0xf16d,0xf13d,0xf2e9):
            body=operation(op)
            self.assertNotIn('f355fp::execute',body)
            self.assertNotIn('Ctx native',body)
            self.assertIn('s.ctx',body)

    def test_context_writes_and_pc_relative_slots_stay_boundaries(self):
        for op in (0x400e,0x406a,0x0038):
            self.assertFalse(supported(0xc010000,op))
        for op in (0xfbfd,0xf3fd):
            self.assertTrue(supported(0xc010000,op))
        self.assertFalse(supported(0xc010000,0xd001,True))
        self.assertTrue(supported(0xc010000,0xf120,True))
        self.assertFalse(supported(0xc010000,0x0083,True))

    def test_queue_flush_ends_the_region_before_further_code(self):
        pc=0xc010000;ops={pc:9,pc+2:0x0083,pc+4:9,pc+6:9}
        result=regions(dict(blocks=[dict(unit=0,locations=list(ops))]),ops,{0})
        self.assertEqual([r['linear'] for r in result],[[pc,pc+2],[pc+4,pc+6]])

    def test_connected_prefetch_keeps_entries_and_returns_after_a_real_flush(self):
        pc=0xc010000;ops={pc:9,pc+2:0x0083,pc+4:9,pc+6:0x000b,pc+8:9}
        original=regions(dict(blocks=[dict(unit=0,locations=list(ops)[:-1])]),ops,{0})
        profile=dict(functions=[dict(symbol='?region_c010000@driving',samples=3)])
        joined=connect_regions(original,profile)
        self.assertEqual([r['entry'] for r in joined],[r['entry'] for r in original])
        self.assertEqual(joined[0]['linear'],[pc,pc+2,pc+4])
        self.assertEqual(joined[0]['branch'],pc+6)
        text='\n'.join(region_source(joined[0],ops))
        self.assertIn('if((s.r[0]>>26)==0x38) {',text)
        self.assertIn('block.commit(1); ctx.pc+=2;',text)
        self.assertIn('ctx.doSqWrite(s.r[0],&ctx); cycles.executeCycles(0x0083); return 2;',text)
        self.assertEqual(connect_regions(original,profile,max_length=4),original)
        self.assertEqual(connect_regions(original,{}),original)
        sparse=dict(guest_samples=[[0,pc,0,0]])
        self.assertEqual(connect_regions(original,sparse),original)
        self.assertEqual(connect_regions(original,sparse,min_samples=1),joined)
        with self.assertRaises(ValueError):connect_regions(original,sparse,min_samples=0)

    def test_connection_stops_at_control_transfer_and_missing_successor(self):
        pc=0xc010000
        original=[dict(entry=pc,linear=[pc],branch=pc+2,slot=None),
            dict(entry=pc+4,linear=[pc+4,pc+6],branch=None,slot=None),
            dict(entry=pc+10,linear=[pc+10],branch=None,slot=None)]
        profile=dict(guest_samples=[[0,r['entry'],0,0] for r in original for _ in range(3)])
        self.assertEqual(connect_regions(original,profile),original)

    def test_connected_delayed_condition_has_distinct_taken_timing(self):
        pc=0xc010000;ops={pc:9,pc+2:0x8d02,pc+4:0xf120,pc+6:9,pc+8:9}
        original=[dict(entry=pc,linear=[pc],branch=pc+2,slot=pc+4),
            dict(entry=pc+4,linear=[pc+4],branch=None,slot=None),
            dict(entry=pc+6,linear=[pc+6,pc+8],branch=None,slot=None)]
        result=connect_regions(original,dict(guest_samples=[[0,pc,0,0]]*3),ops=ops)
        self.assertEqual(result[0]['linear'],list(ops))
        source='\n'.join(region_source(result[0],ops))
        self.assertIn('timingOps[]={0x0009,0x8d02,0xf120,0x0009,0x0009}',source)
        self.assertIn('takenOps[]={0x0009,0xf120,0x8d02}',source)
        self.assertIn('if(remaining<3) return block.commit(1)',source)
        self.assertIn('accountDelayedRegion(3); return 2;',source)
        backward=dict(ops);backward[pc+2]=0x8dfd
        self.assertEqual(connect_regions(original,dict(guest_samples=[[0,pc,0,0]]*3),ops=backward),original)

    def test_delay_slot_cycles_precede_branch_and_step_budget_excludes_slot(self):
        ops={0xc010000:0xe001,0xc010002:0x7001,0xc010004:0x410b,0xc010006:0xe123}
        graph=dict(blocks=[dict(unit=0,locations=list(ops)[:3])])
        rs=regions(graph,ops,{0})
        self.assertEqual(len(rs),1)
        text='\n'.join(region_source(rs[0],ops))
        self.assertIn('timingOps[]={0xe001,0x7001,0xe123,0x410b}',text)
        self.assertIn('budget>=3 && remaining>=4',text)
        self.assertIn('ctx.cycle_counter>block.timing[2].cycles',text)
        self.assertIn('accountDelayedRegion(4)',text)
        self.assertIn('return 3;',text)
        self.assertLess(text.index('const auto flow'),text.index('op_e123(s,memory,true)'))
        self.assertLess(text.index('op_e123(s,memory,true)'),text.index('ctx.pr='))

    def test_existing_fast_entries_are_preserved(self):
        ops={0xc010000+j*2:9 for j in range(8)}
        graph=dict(blocks=[dict(unit=0,locations=list(ops))])
        result=regions(graph,ops,{0},[0xc010006])
        self.assertEqual([r['entry'] for r in result],[0xc010000])

    def test_proven_guarded_call_is_preserved_from_graph_metadata(self):
        ops={0xc010000:9,0xc010002:9,0xc010004:0x410b,0xc010006:9}
        graph=dict(blocks=[dict(unit=0,locations=list(ops)[:3])])
        result=regions(graph,ops,{0},protected_calls={0xc010004})
        self.assertIsNone(result[0]['branch'])

    def test_return_with_only_a_delay_slot_is_a_region(self):
        pc=0xc010000;ops={pc:0x000b,pc+2:0x6ef6}
        result=regions(dict(blocks=[dict(unit=0,locations=[pc])]),ops,{0})
        self.assertEqual(result,[dict(entry=pc,linear=[],branch=pc,slot=pc+2)])

    def test_retained_block_continuation_can_use_direct_return(self):
        pc=0xc010000;ops={pc:9,pc+2:9,pc+4:0x000b,pc+6:9}
        graph=dict(blocks=[dict(unit=0,locations=[pc,pc+2,pc+4])])
        result=regions(graph,ops,{0},excluded={pc},cuts={pc+4})
        self.assertEqual(result,[dict(entry=pc+4,linear=[],branch=pc+4,slot=pc+6)])

    def test_untaken_conditional_slot_has_an_independent_outer_step(self):
        pc=0xc010000;ops={pc:0x8d01,pc+2:0xf125}
        result=regions(dict(blocks=[dict(unit=0,locations=[pc])]),ops,{0})
        self.assertEqual(result,[dict(entry=pc,linear=[],branch=pc,slot=pc+2),
            dict(entry=pc+2,linear=[pc+2],branch=None,slot=None)])
        text='\n'.join(region_source(result[0],ops))
        self.assertIn('untakenOps[]={0x8d01}',text)
        self.assertLess(text.index('if(!flow.taken)'),text.index('op_f125(s,memory,true)'))


if __name__=='__main__':unittest.main()
