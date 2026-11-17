#!/usr/bin/env python3
"""Native CVA6 adapter checks; prepare by default, run only with --execute."""
import argparse, configparser, hashlib, json, re, subprocess, sys, time
from pathlib import Path
import h5py

SOURCE_ROOT = Path(__file__).resolve().parents[2]
WORK = None
VALUE = 0x123456789abcdef0
BIT = 40
FAULTVALUE = VALUE ^ (1 << BIT)

def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def run_cmd(args, *, cwd=None, timeout=60, log=None):
    start=time.monotonic()
    try:
        p=subprocess.run([str(x) for x in args],cwd=cwd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
        out=p.stdout.decode(errors='replace'); result={'command':[str(x) for x in args],'returncode':p.returncode,'seconds':time.monotonic()-start}
    except subprocess.TimeoutExpired as e:
        out=(e.stdout or b'').decode(errors='replace');result={'command':[str(x) for x in args],'timeout':timeout,'seconds':time.monotonic()-start}
    if log: Path(log).write_text(out)
    return result

def read_state(path):
    with h5py.File(path,'r') as f:
        g=f['run']; r=g['res'][...].reshape(-1)[-1]
        res={n:int(r[n]) for n in r.dtype.names};res['sim_flags'] &= (1<<64)-1
        assert g['march'].dtype.fields['faulty_val'][0].itemsize == 8, 'architectural values truncated below RV64'
        assert g['tlm'].dtype.fields['address'][0].itemsize == 8, 'TLM addresses truncated below RV64'
        assert g['tlm'].dtype.fields['data'][0].itemsize == 8, 'TLM payload data truncated below RV64'
        assert len(g['rtl']) > 0, 'configured pipeline trace is empty'
        for field in ('pcgen','fetch_pc','decode_pc','issue_pc','commit0_pc','commit1_pc','commit0_cause','commit1_cause'):
            assert g['rtl'].dtype.fields[field][0].itemsize == 8, ('pipeline trace truncation', field)
        regs={}
        for row in g['march'][...].reshape(-1):
            typ=chr(int(row['type']));regs[(typ,int(row['id']))]={n:int(row[n]) for n in ('faulty_val','ref_val','abstr_val','abstr_valid')}
        memory={}
        for row in g['tlm'][...].reshape(-1):
            if int(row['command'])!=1 or int(row['response'])!=1: continue
            addr=int(row['address']); data=int(row['data']); be=int(row['byte_enable']); belen=int(row['byte_enable_len'])
            for i in range(int(row['data_length'])):
                if not belen or ((be>>(8*i))&255): memory[addr+i]=(data>>(8*i))&255
        return res,regs,memory

def assert_state(name,path,expected,*,injected=False,late=False,early_timeout=False,words=None):
    result,regs,memory=read_state(path);flags=result['sim_flags']
    assert result['final_pc_iss_valid']==0, 'dormant ISS final PC misreported as valid'
    if late:
        assert result['main_ret'] != 0, 'unreached trigger must report simulation failure'
        error_flag=0x8000400000000000 if early_timeout else 0x8000100000000000
        assert flags & error_flag == error_flag, hex(flags)
        assert not flags & 0x10, 'unreached trigger wrongly marked successful'
        assert bool(flags & 0x40000)==early_timeout, hex(flags)
        if not early_timeout: assert flags & 0x10000, 'late trigger did not retain application EBREAK exit reason'
        return {'result':result,'unreached_trigger_failed_cleanly':True}
    assert result['main_ret']==0, result
    assert not flags & (1<<63), hex(flags)
    assert flags & 0x8, 'missing RTL completion'
    assert flags & 0x10000, 'did not exit on EBREAK'
    assert not flags & 0x40000, 'cycle limit hit'
    assert bool(flags&0x10)==injected, hex(flags)
    assert all(x['abstr_valid']==0 for x in regs.values()), 'dormant ISS misreported as active'
    for key,value in expected.items():
        assert regs[key]['faulty_val']==value, (key,hex(regs[key]['faulty_val']),hex(value))
    assert len([k for k in regs if k[0]=='x'])==32, 'incomplete integer register dump'
    assert len([k for k in regs if k[0]=='f'])==32, 'incomplete floating-point register dump'
    assert ('i',0) in regs and ('p',0) in regs, 'missing PC/privilege state'
    assert regs[('p',0)]['faulty_val']==3, regs[('p',0)]
    if not injected:
        for key in expected: assert regs[key]['faulty_val']==regs[key]['ref_val'], ('reference mismatch',key,regs[key])
    else:
        assert regs[('c',0x340)]['ref_val']==VALUE, 'reference CSR was modified by faulty injection'
    for addr,value in words or []:
        got=sum(memory[addr+i]<<(8*i) for i in range(8))
        assert got==value, ('RAM writeback',hex(addr),hex(got),hex(value))
    return {'result':result,'checked_registers':{f'{k[0]}{k[1]}':hex(v) for k,v in expected.items()},'checked_memory_words':[[hex(a),hex(v)] for a,v in words or []]}

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--binary',type=Path,required=True,help='built fivp-cva6 executable')
    ap.add_argument('--sources',type=Path,default=SOURCE_ROOT,help='FIVP source root (normally inferred)')
    ap.add_argument('--clang',default='clang',help='Clang supporting RV64GC, with LLD available')
    ap.add_argument('--model-api',type=Path,required=True,help='generated Vcva6_vrtlmodapi.cpp from the tested build')
    ap.add_argument('--output',type=Path,required=True,help='directory for generated ELFs, configs, HDF5 files and results')
    ap.add_argument('--execute',action='store_true')
    ap.add_argument('--timeout',type=int,default=90)
    ap.add_argument('--only',nargs='+',choices=('smoke','smoke_reference','branch_break','csr_reference','csr_bit40','late_trigger','prearm_timeout'))
    args=ap.parse_args()
    global WORK
    WORK=args.output.resolve()
    args.binary=args.binary.resolve()
    args.sources=args.sources.resolve()
    args.model_api=args.model_api.resolve()
    WORK.mkdir(parents=True,exist_ok=True)
    api=args.model_api.read_text()
    target=re.search(r'\{ "([^"]+csr_regfile_i__DOT__mscratch_q)",[^\n]+, 64, 64 \}',api)
    assert target, 'could not verify scalar64-bit MSCRATCH FI target'
    target=target.group(1)
    reports={'target':target,'target_bit':BIT,'model_api_sha256':sha(args.model_api),'targetdictionary_sha256':sha(args.model_api.with_name('targetdictionary.hpp')),'execute':args.execute,'cases':[]}
    etiss=WORK/'etiss.ini'
    etiss_config=configparser.ConfigParser()
    etiss_config.read(args.sources/'ini/cva6/etiss.ini')
    etiss_config.set('IntConfigurations','vp.entry_point','0x80000080')
    etiss_config.set('IntConfigurations','arch.cpu_cycle_time_ps','10000')
    with etiss.open('w') as output: etiss_config.write(output,space_around_delimiters=False)
    vp=WORK/'vp.ini';vp.write_text(args.sources.joinpath('tests/cva6/vp.ini').read_text())
    pf=WORK/'plugins.ini';pf.write_text('[plugins]\nruntime.mode=instruction_data\nruntime.break=0x00100073\nruntime.break_idata=0x9002\nruntime.max_cycles=20000\nruntime.logger=stdout\npipelinetrace0.trace_ranges=20000:0\ntlmtrace.trace_ranges=-1:0\ntlmtrace.dump_ranges=0x8000100f:0x80001000\n')
    elfs={}
    for name in ('smoke','branch_break','fault_csr'):
        elf=WORK/(name+'.elf'); cmd=[args.clang,'--target=riscv64','-march=rv64imafdc','-mabi=lp64d','-nostdlib','-fuse-ld=lld','-Wl,--no-relax','-Wl,-T,'+str(args.sources/'tests/cva6/smoke.ld'),args.sources/f'tests/cva6/{name}.S','-o',elf]
        result=run_cmd(cmd,log=WORK/(name+'.compile.log'));assert result.get('returncode')==0,result;elfs[name]=elf
    def fault_xml(path,late=False):
        field='fivp::clock' if late else target; val=0xffffff if late else VALUE
        path.write_text(f'''<faults><definitions><fault name="mscratch_bit40"><triggers><trigger type="META_COUNTER"><count>1</count><trigger type="VARIABLEVALUE"><injector>rtl</injector><field>{field}</field><value>{val:x}</value></trigger></trigger></triggers><actions><action type="BITFLIP"><injector>rtl</injector><field>{target}</field><bit>{BIT}</bit></action></actions></fault></definitions><initial><fault_ref name="mscratch_bit40"/></initial></faults>\n''')
    cases=[('smoke','smoke',False,False,False),('smoke_reference','smoke',True,False,False),('branch_break','branch_break',False,False,False),('csr_reference','fault_csr',True,False,False),('csr_bit40','fault_csr',False,True,False),('late_trigger','fault_csr',False,True,True),('prearm_timeout','fault_csr',False,True,True)]
    if args.execute: reports['binary_sha256']=sha(args.binary)
    for name,fixture,reference,injected,late in cases:
        if args.only and name not in args.only: continue
        out=WORK/name;out.mkdir(exist_ok=True);h5=out/'result.h5'
        case_pf=pf
        if name=='prearm_timeout':
            case_pf=out/'plugins.ini';case_pf.write_text(pf.read_text().replace('runtime.max_cycles=20000','runtime.max_cycles=10'))
        cmd=[args.binary,'--mode','RTL','--boot','NONE','--converge','NONE','--etiss',etiss,'--vp',vp,'--pf',case_pf,'--elfs',elfs[fixture],'--out',out,'--h5_out_file',h5,'--h5_out_group','run','--dump_macro_arch']
        if reference: cmd.append('--reference')
        if injected: faults=out/'fault.xml';fault_xml(faults,late);cmd += ['--faults',faults]
        info={'name':name,'command':[str(x) for x in cmd],'elf_sha256':sha(elfs[fixture])}
        if args.execute:
            with h5py.File(h5,'w') as f:f.create_group('run')
            info.update(run_cmd(cmd,cwd=out,timeout=args.timeout,log=out/'run.log'))
            if 'timeout' in info: info['passed']=False;info['error']='simulator process timed out'
            else:
                try:
                    if late:
                        assert info.get('returncode', -1) > 0, 'expected a clean nonzero exit, not success or a signal'
                    else:
                        assert info.get('returncode') == 0, info
                    if fixture=='smoke': expected={('x',10):1,('x',11):VALUE+7,('x',12):VALUE+7,('c',0x340):VALUE+7,('f',0):VALUE+7};words=[(0x80001000,VALUE+7),(0x80001008,1)]
                    elif fixture=='branch_break':expected={('x',10):2};words=[]
                    else:v=FAULTVALUE if injected else VALUE;expected={('x',10):1,('x',11):v,('c',0x340):v};words=[(0x80001000,v),(0x80001008,1)]
                    info.update(assert_state(name,h5,expected,injected=injected,late=late,early_timeout=name=='prearm_timeout',words=words));info['passed']=True
                except Exception as e:info['passed']=False;info['error']=repr(e)
        reports['cases'].append(info)
        (WORK/'results.json').write_text(json.dumps(reports,indent=2)+'\n')
    print(json.dumps({'cases':len(reports['cases']),'execute':args.execute,'passed':sum(x.get('passed',False) for x in reports['cases']),'results':str(WORK/'results.json')}))
    if args.execute and not all(x.get('passed') for x in reports['cases']):return 1
    return 0
if __name__=='__main__':sys.exit(main())
