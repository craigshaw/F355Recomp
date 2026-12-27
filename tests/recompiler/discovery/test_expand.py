"""Connected admission preserves slots, byte classifications and bounded batches."""
import sys
import copy
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'src/recompiler/discovery'))
from expand import select,captured_seeds,append_graph,discover_frontier,checked_coverage,discover_literal_callbacks,registration_readers,validate_constant_image,linear_variants
from graph import build,emit
from driving_fast import refresh_hooks
from map import Walker


class ExpansionTests(unittest.TestCase):
    def test_suzuka_callbacks_require_matching_registration_and_literals(self):
        import struct
        from suzuka_expansion import BASE, FRONTIER, callbacks

        image = bytearray(0x0c05e400 - BASE)
        entries = [FRONTIER, 0x0c05dbe0, 0x0c05e6a0]
        for pc, target in zip((0x0c05c860, 0x0c05da8a, 0x0c05e16c), entries):
            # The middle load pair straddles a four-byte boundary.
            struct.pack_into("<HHH", image, pc - BASE, 0xd504, 0xd108, 0x410b)
            struct.pack_into("<I", image, ((pc+4) & ~3) + 16 - BASE, target)
            struct.pack_into("<I", image, ((pc+6) & ~3) + 32 - BASE, 0x0c02a760)
        self.assertEqual(callbacks(image), entries)
        for address in (0x0c05c861, 0x0c05c863, 0x0c05c864, 0x0c05da9c, 0x0c05e190):
            changed = image.copy()
            changed[address - BASE] ^= 1
            with self.assertRaises(ValueError):
                callbacks(changed)

    def test_course_batch_requires_exact_image_bytes_and_the_real_stop(self):
        from save_expansion import BASE, unmapped
        from track_expansion import course_roots

        image = bytes.fromhex("0900 11e2 0b00 0900 11e3")
        block = dict(type="compiled", pc=BASE | 0x80000000, mmu=False, source_hex=image.hex())
        self.assertFalse(unmapped([dict(block, mmu=True)], {}, image, len(image)))
        self.assertFalse(unmapped([dict(block, source_hex="ffff")], {}, image, len(image)))
        self.assertFalse(unmapped([block], {}, image, len(image)-2))
        unseen = unmapped([block, block], {BASE+6: {}}, image, len(image))
        self.assertEqual(unseen, {BASE, BASE+2, BASE+4, BASE+8})
        self.assertEqual(course_roots(unseen, BASE+2), [BASE+2, BASE, BASE+8])
        self.assertEqual(course_roots(unseen, BASE), [BASE, BASE+8])
        with self.assertRaises(ValueError):
            course_roots(unseen, BASE+6)
        with self.assertRaises(ValueError):
            course_roots(set(range(BASE, BASE+2*8193, 2)), BASE)

    def test_xtrct_combines_source_low_and_destination_high_halves(self):
        from live_pilot import emit_static
        from sh4 import decode
        for op in (0x23ad, 0x277d):
            decoded = decode(0, op, host=True)
            n, m = op >> 8 & 15, op >> 4 & 15
            self.assertEqual((decoded.kind, decoded.n, decoded.m), ('xtrct', n, m))
            body = emit_static(op)
            self.assertIn(f's.r[{n}]=(s.r[{n}]>>16)|(s.r[{m}]<<16);', body)
            self.assertNotIn('Result::Delay', body)

    def test_alternate_prefix_requires_observed_and_mapped_bytes(self):
        pc=0xc00fa0c;image=b'\x01\xe0\x01\x70\x09\x00'
        table=[[8,0,'invalid',0,0,0,False] for _ in range(65536)]
        for op in (0xe001,0x7001,9):table[op]=[0,0,'linear',0,0,0,False]
        regions=[dict(id='bootstrap',physical=pc,file_offset=0,size=len(image))]
        nodes=Walker(image,regions,table,[dict(physical=pc)]).walk().nodes
        admitted={pc:9,pc+2:9,pc+4:9}
        report=dict(policy='strict',armed=True,stale=1,declined=0,
            stop=dict(pc=pc|0xa0000000,opcode=0xe001,reason='changed_opcode',after_fetch=True))
        original=copy.deepcopy(admitted)
        self.assertEqual(linear_variants(report,nodes,image,regions,table,admitted),[(pc,0xe001),(pc+2,0x7001)])
        self.assertEqual(admitted,original)
        for change in (dict(stale=0),dict(declined=1),dict(policy='hybrid')):
            with self.assertRaisesRegex(ValueError,'byte-version boundary'):
                linear_variants(dict(report,**change),nodes,image,regions,table,admitted)
        bad=copy.deepcopy(report);bad['stop']['opcode']=0x7001
        with self.assertRaisesRegex(ValueError,'differs'):
            linear_variants(bad,nodes,image,regions,table,admitted)
        with self.assertRaisesRegex(ValueError,'Unverified'):
            linear_variants(report,nodes,b'\x09\x00'+image[2:],regions,table,admitted)
        nodes[pc]['slots']=[pc-2]
        with self.assertRaisesRegex(ValueError,'Unsupported'):
            linear_variants(report,nodes,image,regions,table,admitted)

    def test_constant_image_requires_complete_byte_matched_mappings(self):
        base=0xc008000;image=b'MAINBOOT';constant=b'BOOTMAIN'
        regions=[dict(id='main',physical=base+4,file_offset=0,size=4),
                 dict(id='bootstrap',physical=base,file_offset=4,size=4),
                 dict(id='copy',physical=base-4,file_offset=0,size=4)]
        self.assertEqual(validate_constant_image(image,regions,constant,base),('main','bootstrap'))
        with self.assertRaisesRegex(ValueError,'differs'):
            validate_constant_image(image,regions,b'BOOTFAIL',base)
        for partial in (regions[:1],regions[1:]):
            with self.assertRaisesRegex(ValueError,'Unmapped'):
                validate_constant_image(image,partial,constant,base)
        with self.assertRaisesRegex(ValueError,'Invalid'):
            validate_constant_image(image,regions,constant,base|0x80000000)

    def test_frontier_batches_explicit_candidates_without_inventing_edges(self):
        pc=0xc010000
        table=[[8,0,'invalid',0,0,0,False] for _ in range(65536)]
        table[9]=[0,0,'nop',0,0,0,False];table[11]=[6,1,'rts',0,0,0,False]
        image=b'\x09\x00\x0b\x00\x09\x00\x00\x00\x0b\x00\x09\x00'
        regions=[dict(physical=pc,file_offset=0,size=len(image),id='main')]
        stop=dict(pc=pc,opcode=9,reason='untranslated_pc',after_fetch=False)
        old=Walker(image,regions,table,[dict(physical=pc+2)]).walk().nodes
        before=copy.deepcopy(old)
        extra,_=discover_frontier(old,image,regions,table,stop,{pc+8},candidate_roots=[pc+8])
        self.assertEqual(old,before)
        self.assertEqual(set(extra),{pc,pc+8,pc+10})
        self.assertEqual(extra[pc]['edges'],[['fallthrough',pc+2,'decoder']])
        self.assertEqual(extra[pc+8]['classification'],'literal_code_overlap')
        self.assertEqual(extra[pc+8]['via'],['root',pc+8])
        for candidates in ([pc|0x80000000],list(range(pc,pc+130,2))):
            with self.assertRaisesRegex(ValueError,'canonical candidate'):
                discover_frontier(old,image,regions,table,stop,set(),candidate_roots=candidates)
        with self.assertRaisesRegex(ValueError,'analysis limit'):
            discover_frontier(old,image,regions,table,stop,set(),limit=2,candidate_roots=[pc+8])

    def test_registration_siblings_use_mapped_readers_not_heuristic_code_extents(self):
        pc=0xc010000
        table=[[8,0,'invalid',0,0,0,False] for _ in range(65536)]
        table[9]=[0,0,'nop',0,0,0,False];table[11]=[6,1,'rts',0,0,0,False]
        table[0xd503]=[0,0,'mov.l',3,3,5,False]
        table[0xd504]=[0,0,'mov.l',3,4,5,False]
        image=bytearray(68);image[:8]=b'\x03\xd5\x04\xd5\x0b\x00\x09\x00'
        image[16:20]=(pc+64).to_bytes(4,'little');image[20:24]=(pc+32).to_bytes(4,'little')
        image[32:36]=image[64:68]=b'\x0b\x00\x09\x00'
        regions=[dict(physical=pc,file_offset=0,size=len(image),id='main')]
        mapped=Walker(image,regions,table,[dict(physical=pc),dict(physical=pc+64)]).walk().nodes
        extra={p:n for p,n in mapped.items() if p>=pc+64};original=copy.deepcopy(mapped)
        functions=[dict(entry=hex(pc|0x80000000),end=hex((pc+64)|0x80000000))]
        readers,scopes=registration_readers(mapped,image,regions,table,{pc+64},functions)
        self.assertEqual(set(readers),{pc,pc+2,pc+4,pc+6})
        self.assertEqual(scopes[0]['target'],pc+64)
        added,evidence,_=discover_literal_callbacks(mapped,image,regions,table,{pc+32,pc+64},set(),extra,[pc+64],readers=readers)
        self.assertIn(pc+32,added)
        self.assertEqual([e['reader'] for e in evidence],[pc+2])
        self.assertNotIn(pc+16,added)
        self.assertEqual(mapped,original)
        self.assertFalse(registration_readers(mapped,image,regions,table,{pc+48},functions)[0])

    def test_literal_callbacks_follow_only_corroborated_loads_and_keep_edges_honest(self):
        pc=0xc010000
        table=[[8,0,'invalid',0,0,0,False] for _ in range(65536)]
        table[9]=[0,0,'nop',0,0,0,False]
        table[11]=[6,1,'rts',0,0,0,False]
        table[0xd502]=[0,0,'mov.l',3,2,5,False]
        image=bytearray(68)
        for start,target in ((0,32),(32,64)):
            image[start:start+6]=b'\x02\xd5\x0b\x00\x09\x00'
            image[start+12:start+16]=(pc+target|0x80000000).to_bytes(4,'little')
        image[64:68]=b'\x0b\x00\x09\x00'
        regions=[dict(physical=pc,file_offset=0,size=len(image),id='main')]
        old=Walker(image,regions,table,[dict(physical=pc)]).walk().nodes
        before=copy.deepcopy(old)
        args=(old,image,regions,table,{pc+32,pc+64},set(),old,[pc])
        extra,evidence,_=discover_literal_callbacks(*args)
        self.assertEqual(old,before)
        self.assertEqual([e['target'] for e in evidence],[pc+32,pc+64])
        self.assertIn(pc+64,extra)
        self.assertEqual(extra[pc]['edges'],[['fallthrough',pc+2,'decoder']])
        # A pointer-shaped value without pinned candidate corroboration stays data.
        self.assertFalse(discover_literal_callbacks(old,image,regions,table,set(),set(),old,[pc])[1])
        self.assertFalse(discover_literal_callbacks(old,image,regions,table,{pc+32},{pc+32},old,[pc])[1])
        # PC-relative loads in delay slots cannot use the standalone PC model.
        slots=copy.deepcopy(old);slots[pc]['slots']=[pc-2]
        self.assertFalse(discover_literal_callbacks(slots,image,regions,table,{pc+32},set(),slots,[pc])[1])
        with self.assertRaisesRegex(ValueError,'analysis limit'):
            discover_literal_callbacks(*args,limit=1)
        changed=bytearray(image);changed[0:2]=b'\x09\x00'
        with self.assertRaisesRegex(ValueError,'reader bytes differ'):
            discover_literal_callbacks(old,changed,regions,table,{pc+32},set(),old,[pc])

    def test_frontier_reuses_constant_pass_across_prior_supplementary_calls(self):
        pc=0xc010000
        table=[[8,0,'invalid',0,0,0,False] for _ in range(65536)]
        table[9]=[0,0,'nop',0,0,0,False]
        table[11]=[6,1,'rts',0,0,0,False]
        table[0xd102]=[0,0,'mov.l',3,2,1,False]
        table[0x410b]=[5,1,'jsr',0,0,1,False]
        image=bytearray(68)
        for start in (0,32):
            for off,op in enumerate((0xd102,0x410b,9,11,9)):
                image[start+off*2:start+off*2+2]=op.to_bytes(2,'little')
        image[64:68]=b'\x0b\x00\x09\x00'
        regions=[dict(physical=pc,file_offset=0,size=len(image),id='main')]
        old=Walker(image,regions,table,[dict(physical=pc)]).walk().nodes
        original=copy.deepcopy(old);queries_seen=[]
        def resolve(queries):
            queries_seen.append(queries)
            return {p:dict(start=s,target_virtual=(pc+(32 if p==pc+2 else 64))|0x80000000,
                           target=pc+(32 if p==pc+2 else 64)) for s,p in queries}
        added,_=discover_frontier(old,image,regions,table,
            dict(pc=pc+32,opcode=0xd102,reason='untranslated_pc',after_fetch=False),set(),
            constants=resolve,supplemental=old,prior_roots=[pc])
        self.assertEqual(old,original)
        self.assertIn(pc+64,added)
        self.assertIn((pc,pc+2),queries_seen[-1])
        self.assertIn((pc+32,pc+34),queries_seen[-1])
        self.assertIn(['constant_target',pc+64,dict(start=pc+32,virtual=(pc+64)|0x80000000)],added[pc+34]['edges'])
        # A byte-checked extra image can opt into the same constant pass;
        # the default still excludes images with a different address model.
        bootstrap=[dict(regions[0],id='bootstrap')]
        stop=dict(pc=pc,opcode=0xd102,reason='untranslated_pc',after_fetch=False)
        without,_=discover_frontier({},image,bootstrap,table,stop,set(),constants=resolve)
        self.assertNotIn(pc+32,without)
        with_bootstrap,_=discover_frontier({},image,bootstrap,table,stop,set(),constants=resolve,
            constant_regions=('bootstrap',))
        self.assertIn(pc+64,with_bootstrap)
        # A newly discovered entry at the call cuts off its earlier load.
        # Reject an unstable target rather than keeping the old constant.
        def unstable(queries):
            return {p:dict(start=s,target_virtual=p|0x80000000,target=p)
                    for s,p in queries if s==pc}
        with self.assertRaisesRegex(ValueError,'did not converge'):
            discover_frontier({},image,regions,table,
                dict(pc=pc,opcode=0xd102,reason='untranslated_pc',after_fetch=False),set(),constants=unstable)

    def test_retained_fast_hooks_survive_expansion_without_source_churn(self):
        nodes={pc:dict(pc=pc,opcode=9,edges=[['fallthrough',pc+2,'decoder']]) for pc in (0x100,0x102,0x104,0x106)}
        first=[(0x100,9),(0x102,9)];second=[(0x104,9),(0x106,9)]
        original=build(nodes,first);expanded=append_graph(original,build(nodes,second))
        old=refresh_hooks('\n'.join(emit(original,first,[0],False,False)),{0x100})
        new=refresh_hooks('\n'.join(emit(expanded,first+second,[0],False,False)),{0x100})
        self.assertEqual(old,new)
        self.assertEqual(old,refresh_hooks(old,{0x100}))
        self.assertEqual(old.count('/*driving*/'),1)

    def test_new_frontier_uses_executable_bytes_and_stops_at_existing_map(self):
        pc=0xc001000
        table=[[8,0,'invalid',0,0,0,False] for _ in range(65536)]
        table[9]=[0,0,'nop',0,0,0,False]
        table[11]=[6,1,'rts',0,0,0,False]
        regions=[dict(physical=pc,file_offset=0,size=6,id='fixture')]
        stop=dict(pc=pc,opcode=9,reason='untranslated_pc',after_fetch=False)
        existing={pc+2:dict(pc=pc+2,opcode=11,normal_entry=False,edges=[])}
        added,gaps=discover_frontier(existing,b'\x09\x00\x0b\x00\x09\x00',regions,table,stop,set())
        self.assertEqual(set(added),{pc})
        self.assertFalse(existing[pc+2]['normal_entry'])
        self.assertEqual(added[pc]['edges'],[['fallthrough',pc+2,'decoder']])
        with self.assertRaisesRegex(ValueError,'differs'):
            discover_frontier({},b'\x0b\x00\x09\x00\x09\x00',regions,table,stop,set())
        with self.assertRaisesRegex(ValueError,'canonical'):
            discover_frontier({},b'',regions,table,dict(stop,after_fetch=True),set())
        added,_=discover_frontier(existing,b'\x09\x00\x0b\x00\x09\x00',regions,table,stop,{pc})
        self.assertEqual(added[pc]['classification'],'literal_code_overlap')

    def test_capture_seeds_require_byte_match_and_supported_mapping(self):
        nodes={0xc001000:dict(opcode=9),0xc001002:dict(opcode=0x1234),
            0xc001004:dict(opcode=9,classification='literal')}
        rows=[dict(type='compiled',pc=0x8c001000,mmu=False,source_hex='090034120900'),
            dict(type='compiled',pc=0x0c001002,mmu=True,source_hex='3412'),
            dict(type='compiled',pc=0x0c001002,mmu=False,source_hex='7856'),
            dict(type='compiled',pc=0x7e001000,mmu=False,source_hex='0900')]
        self.assertEqual(captured_seeds(rows,nodes,{0xc001000}),[0xc001002])

    def test_new_coverage_requires_closed_complete_instruction_bytes(self):
        header=dict(type='header',schema=2,mode='dynarec_block_entry',backend='x64')
        end=dict(type='end',compiled=1,compile_drops=0,source_drops=0,missing_source_blocks=0,snapshot_failed=False)
        rows=[header,dict(type='compiled',pc=0xc001000,source_hex='0900'),end]
        self.assertEqual(checked_coverage(rows),rows)
        for bad in (rows[:-1],[header,end],rows[:-1]+[dict(end,source_drops=1)],rows[:-1]+[dict(end,snapshot_failed=True)]):
            with self.assertRaises(ValueError):checked_coverage(bad)
        bios=[header,dict(type='compiled',pc=0xa0000000,source_hex=''),dict(end,missing_source_blocks=1)]
        self.assertEqual(checked_coverage(bios),bios)
        with self.assertRaises(ValueError):checked_coverage([header,dict(bios[1],pc=0xc001000),bios[-1]])

    def test_appending_preserves_generated_bodies_and_indices(self):
        nodes={pc:dict(pc=pc,opcode=9,edges=[['fallthrough',pc+2,'decoder']]) for pc in (0x100,0x102,0x104,0x106)}
        first=[(0x100,9),(0x102,9)];second=[(0x104,9),(0x106,9)]
        a=build(nodes,first);b=build(nodes,second);combined=append_graph(a,b)
        self.assertEqual(emit(a,first,[0],False,False),emit(combined,first+second,[0],False,False))
        self.assertEqual(combined['units'][0],a['units'][0])
        self.assertEqual(combined['blocks'][-1]['unit'],1)
        self.assertEqual(combined['locations'],4)
        with self.assertRaises(ValueError):append_graph(a,a)

    def test_existing_locations_remain_traversable(self):
        nodes={p:dict(pc=p,opcode=9,edges=[['fallthrough',p+2,'decoded']]) for p in (0x100,0x102,0x104)}
        selected,gaps,pending=select(nodes,[0x100],{0x100},set(),2)
        self.assertEqual(selected,[0x102,0x104])

    def test_branch_and_slot_are_admitted_together(self):
        nodes={0x100:dict(pc=0x100,opcode=0xa001,edges=[['branch',0x106,'decoder'],['delay_slot',0x102,'decoder']]),
            0x102:dict(pc=0x102,opcode=9,edges=[]),0x106:dict(pc=0x106,opcode=9,edges=[])}
        selected,gaps,pending=select(nodes,[0x100],set(),set(),1)
        self.assertFalse(selected);self.assertEqual(gaps[0]['reason'],'batch_limit')
        self.assertEqual(select(nodes,[0x100],set(),set(),2)[0],[0x100,0x102])
        self.assertFalse(select(nodes,[0x100],set(),set(),2,deferred={0x102})[0])
        nodes[0x102]['opcode']=0xd000
        self.assertFalse(select(nodes,[0x100],set(),set(),10)[0])

    def test_conflicted_bytes_and_missing_fp_stay_boundaries(self):
        nodes={0x100:dict(pc=0x100,opcode=9,classification='literal'),
            0x102:dict(pc=0x102,opcode=0xf120)}
        selected,gaps,pending=select(nodes,[0x100,0x102,0x104],set(),set(),100)
        self.assertFalse(selected);self.assertEqual(len(gaps),3)


if __name__=='__main__':unittest.main()
