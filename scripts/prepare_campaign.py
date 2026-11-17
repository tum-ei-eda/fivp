#!/usr/bin/env python3

# SPDX-License-Identifier: Apache-2.0
# Copyright 2023 Chair of EDA, Technical University of Munich


import sys
import random
import math
import os
import threading
import logging
import copy
from pathlib import Path
import concurrent
from concurrent.futures import ThreadPoolExecutor
import numpy as np
import tempfile
import hdf_types
from tqdm import tqdm
from itertools import cycle as iterools_cycle

format = "%(asctime)s: %(message)s"
logging.basicConfig(format=format, level=logging.INFO, datefmt="%H:%M:%S")

def mkdirs(path):
    if not os.path.exists(path):
        os.makedirs(path)

def clean_exit(return_code, error_msg = "", tempsdir = -1):
    logging.error("FATAL_ERROR: " +  error_msg)
    if type(tempsdir) == tempfile.TemporaryDirectory:
        logging.info("INFO: " + "cleaning up temporary directory:" + str(tempsdir))
        tempsdir.cleanup()
    raise SystemExit(return_code)

def main():
    def check_dir(dir):
        from os.path import isdir, abspath
        if(isdir(dir)): return abspath(dir)
        else:
            clean_exit(1, error_msg=dir+" is not a directory!")
    def check_file(file):
        from os.path import isfile, abspath
        if(isfile(file)): return abspath(file)
        else:
            clean_exit(1, error_msg=file+" is not a file!")


    import argparse
    parser = argparse.ArgumentParser(
        description='Prepare FIVP Campaign as HDF5 database.\n\
    Original Authors: Bo Liu, Philipp Nassua, Johannes Geier',
        formatter_class=argparse.RawTextHelpFormatter)

    parser.add_argument('--start_clock_cycle',
                        '-scc',
                        type=int,
                        default=0,
                        help="FI start clock cycle",
                        required=True,
                        dest='scc'
    )
    parser.add_argument('--end_clock_cycle',
                        '-ecc',
                        type=int,
                        default=-1,
                        help="FI end/stop clock cycle (inclusive)",
                        required=True,
                        dest='ecc'
    )
    parser.add_argument('--number_experiments',
                        '-N',
                        type=int,
                        default=1,
                        help="FI number of normally (bits vs. clocks) distributed FI experiments",
                        required=True,
                        dest='N'
    )
    parser.add_argument('--fivp_exe',
                        '-fivp',
                        type=check_file,
                        help='FIVP executable (e.g., within fivp build dir)',
                        required=True,
                        dest='fivp'
    )
    parser.add_argument('--cro_dir',
                        '-cro_dir',
                        type=str,
                        default=None,
                        help="Checkpoint reference output directory. Will host ...\n\
    - <out>/cro Checkpoint Reference Objects",
                        required=False,
                        dest='cro_dir'
    )
    parser.add_argument('--out',
                        '-o',
                        type=str,
                        default='out',
                        help="Main Output directory. Will host ...\n\
    - <out>/cro Checkpoint Reference Objects,\n\
    - <out>/mro Mask Reference Objects,\n\
    - <out>/campaign.h5",
                        required=True,
                        dest='out_dir'
    )
    parser.add_argument('--cro_start_clock_cycle',
                        '-cro_scc',
                        type=int,
                        default=0,
                        help="Checkpoint Reference start clock cycle",
                        required=True,
                        dest='cro_scc'
    )
    parser.add_argument('--cro_end_clock_cycle',
                        '-cro_ecc',
                        type=int,
                        default=-1,
                        help="Checkpoint Reference start clock cycle",
                        required=True,
                        dest='cro_ecc'
    )
    parser.add_argument('--cro_interval',
                        '-cro_int',
                        type=int,
                        default=10000,
                        help="Checkpoint Reference clock cycle interval (res:[cro_scc, cro_scc+cro_int, cro_scc+2*cro_int, ..., cro_ecc])",
                        required=True,
                        dest='cro_int'
    )
    parser.add_argument('--elf',
                        '-elf',
                        type=check_file,
                        help='Target software to be evaluated on FIVP (e.g., built with FIVP-SDK)',
                        required=True,
                        dest='elf'
    )
    parser.add_argument('--ini',
                        '-ini',
                        type=check_dir,
                        help='Target software to be evaluated on FIVP (e.g., built with FIVP-SDK)',
                        required=True,
                        dest='ini_dir'
    )
    parser.add_argument('--fivp_add_args',
                        '-fargs',
                        type=str,
                        help='Additional FIVP args appended to the generated simulator commands',
                        required=False,
                        default=None,
                        dest='fargs'
    )
    parser.add_argument('-dhash', '--enable_dhash',
                        action='store_true',
                        dest='dhash_enabled'
    )
    parser.add_argument('-skipcp', '--skip_verify_cp',
                        action='store_true',
                        dest='skip_verify_cp',
                        required=False,
                        default=False,
    )
    

    args = parser.parse_args()
    if args.scc < 0 or args.ecc < args.scc:
        parser.error("FI cycles must satisfy 0 <= start <= end")
    if args.cro_scc < 0 or args.cro_ecc < args.cro_scc or args.cro_int <= 0:
        parser.error("checkpoint cycles require 0 <= start <= end and a positive interval")
    args.out_dir = os.path.abspath(args.out_dir)
    if args.cro_dir is not None:
        args.cro_dir = os.path.abspath(args.cro_dir)
    for name in ('vp.ini', 'etiss.ini', 'vrtl.ini'):
        check_file(os.path.join(args.ini_dir, name))

    mkdirs(args.out_dir)
    if args.cro_dir == None:
        mkdirs(args.out_dir+"/cro")
    else:
        mkdirs(args.cro_dir)

    mkdirs(args.out_dir+"/mro")

    #################################### creating HDF5 file##########################################
    import h5py
    from td import get_target_ubit_map, get_target_ubit_config, get_target_id_map

    enum_dt = h5py.enum_dtype(hdf_types.enum_dt_raw, basetype='i')
    logging.debug("new enumeration type: " + str(h5py.check_enum_dtype(enum_dt)))
    enum_fault_type_dt = h5py.enum_dtype(hdf_types.enum_dt_raw_fault_type, basetype='i')
    logging.debug("new enumeration type: " + str(h5py.check_enum_dtype(enum_fault_type_dt)))

    fivp_tools = os.path.dirname(args.fivp) + "/vrtl/td_module.so"

    env_cfg = hdf_types.get_empty_h5_env_attrs_dict()
    cr_cfg = hdf_types.get_empty_checkpoint_cfg_attrs_dict()

    td_ubit_map = get_target_ubit_map(os.path.dirname(fivp_tools))
    nmb_ubits = len(td_ubit_map)
    cycle_count = args.ecc - args.scc + 1
    population = nmb_ubits * cycle_count
    if args.N > population:
        parser.error(f"requested {args.N} unique experiments, but the fault space contains {population}")
    n_exp = population if args.N < 0 else args.N
    target_id_map = get_target_id_map(os.path.dirname(fivp_tools))

    with h5py.File(args.out_dir + '/campaign.hdf5', 'w', libver='latest') as hdf:
        # create configuration for the entire environment ##########################
        G0 = hdf.create_group('env_config')
        env_cfg['FIVP_EXE'] = args.fivp
        env_cfg['FIVP_TD_MODULE'] = fivp_tools #args.fivp_tools
        env_cfg['targetsoftware'] = args.elf
        env_cfg['output_directory'] = check_dir(args.out_dir)
        env_cfg['vp_ini_fpath'] = check_file(args.ini_dir+"/vp.ini")
        env_cfg['etiss_ini_fpath'] = check_file(args.ini_dir+"/etiss.ini")
        env_cfg['vrtl_ini_fpath'] = check_file(args.ini_dir+"/vrtl.ini")
        env_cfg['clock_start'] = args.scc
        env_cfg['clock_end'] = args.ecc
        env_cfg['number_of_experiments'] = n_exp
        env_cfg['cro_path'] = args.out_dir+"/cro" if args.cro_dir == None else args.cro_dir
        env_cfg['mro_path'] = args.out_dir+"/mro"
        if args.dhash_enabled:
            env_cfg['dhash_path'] = args.out_dir+"/dhash.h5"
        env_cfg['fargs'] = args.fargs if args.fargs != None else ''

        hdf_types.write_h5_group_attributes(G0, env_cfg)
        ############################################################################
        # create the experiment groups and specify the configuration for each expriment.
        G1 = hdf.create_group('exps')
        experiments = []

        ############################################################################
        # create the campaign target dictionary
        #G3 = hdf.create_group('target_dictionary')
        dt = np.dtype([ ('name', h5py.string_dtype(encoding='utf-8')), ('size', 'uint64'), ('ubit_start', 'uint64'), ('ubit_end', 'uint64')
        ])
        td_ds = hdf.create_dataset('target_dictionary', dtype=dt, shape=(len(target_id_map),), data=[ (v['name'], v['size'], v['ubit_start'], v['ubit_end']) for v in target_id_map])

        # Select without replacement, including both clock endpoints. Sampling
        # the flattened range also terminates when requesting the whole space.
        if args.N < 0:
            selected = range(population)
        else:
            selected = random.sample(range(population), n_exp)
        rawexps = [divmod(index, cycle_count) for index in selected]
        rawexps.sort(key=(lambda pair: (pair[1], pair[0])) if args.dhash_enabled
                     else (lambda pair: (pair[0], pair[1])))
        with tqdm(total=n_exp, desc="Generate Experiment Configurations") as pbar:
            for ubit, cycle_offset in rawexps:
                target_id, target_name, bit_offset = get_target_ubit_config(ubit, td_ubit_map)
                experiments.append((ubit, target_id, bit_offset, args.scc + cycle_offset,
                                    hdf_types.enum_dt_raw_fault_type["BITFLIP"]))
                pbar.update()

        logging.info("Writing Experiments to main HDF5:")
        #print(experiments)
        dt = np.dtype([ ('ubit', 'uint32'), ('target_id', 'uint16'), ('bit_offset', 'uint16'),
                        ('cycle', 'uint64'), ('fault_type', 'uint8')
        ])
        exp_cfgs = hdf.create_dataset('exps_cfgs', dtype=dt, shape=(len(experiments),), data=experiments)#data=[ (v['ubit'], v['target_id'], v['bit_offset'], v['cycle'], v['fault_type']) for v in experiments])
        #    for ex_num, ex_cfg in experiments:

        logging.info("Genering Checkpoint Restore Objects (CRO):")

        G2 = hdf.create_group('REF')
        #ex_num = "EX_REF"
        #G2_1 = G2.create_group(ex_num)

        #G2_1 = G2.create_group('CFG') # group for configuration

        cr_cfg['checkpoint_reference_start'] = args.cro_scc
        cr_cfg['checkpoint_reference_end'] = args.cro_ecc
        cr_cfg['checkpoint_reference_interval'] = args.cro_int
        hdf_types.write_h5_group_attributes(G2, cr_cfg)

        G2_1 = G2.create_group('DAT')

    logging.info("Run Fault Free Reference Simulation:")
    from simulate import get_tcp_port, run_reference, running_dhash_server
    rcfg = env_cfg
    dhash_cmd = None
    if args.dhash_enabled:
        rcfg = copy.deepcopy(env_cfg)
        port = get_tcp_port()
        rcfg['dhash_host_address'] = '127.0.0.1'
        rcfg['dhash_host_port'] = port
        # rcfg['experiment_uid'] = 0 <- EID not needed because in reference run will be forced "-1"
        # Launch the first instance of the DhashServer
        dhash_server_exe = os.path.dirname(rcfg['FIVP_EXE']) + "/src/common/dhash_server"
        dhash_cmd = [dhash_server_exe, str(port), rcfg['dhash_path']]
    with running_dhash_server(dhash_cmd, shutdown_timeout=1):
        stdout, stderr, rc = run_reference(rcfg, cr_cfg, h5_file_path=(args.out_dir + '/campaign.hdf5'), h5_group_path='REF/DAT')

    if rc != 0:
        logging.error("Reference simulation failed with return code %s", rc)
        return 1

    checkpoints_ok = True
    faulty_checkpoints = []

    if args.skip_verify_cp == False:
        logging.info("Verify Checkpoints:")
        def get_checkpoints(cro_dir):
            return sorted(int(path.name) for path in Path(cro_dir).iterdir()
                          if path.is_dir() and path.name.isdecimal())

        checkpoints = get_checkpoints(env_cfg['cro_path'])

        #if if args.dhash_enabled: -> Not needed to verify checkpoints, because they never enter 
        #                             a cooldown stage and are forced to finish at RTL

        hdfs = {}
        with tqdm(total=len(checkpoints), desc="Issued Checkpoint Runs...") as ipbar:
            with tqdm(total=len(checkpoints), desc="Completed Checkpoint Runs...") as pbar:
                out_dir = tempfile.TemporaryDirectory(dir = '/tmp')
                import multiprocessing

                with ThreadPoolExecutor(max_workers=multiprocessing.cpu_count()) as executor:
                    def do_cr_ref(env_cfg, cp):
                        from simulate import run_checkpoint
                        hdfs[cp] = out_dir.name + "/ref" + str(cp) + ".h5"
                        with h5py.File(hdfs[cp], 'w', libver='latest') as hdf:
                            hdf.create_group('DAT')
                        ipbar.update()
                        stdout, stderr, rc = run_checkpoint(env_cfg, cp, h5_file_path=hdfs[cp], h5_group_path='DAT')

                        pbar.update()
                        return stdout, stderr, rc, cp

                    futures = [executor.submit(do_cr_ref, env_cfg, cp) for cp in checkpoints]
                    for idx, future in enumerate(concurrent.futures.as_completed(futures)):
                        stdout, stderr, rc, cp = future.result()
                        # consume results: The checkpoint run must not produce a simulation artifact (as indicated by FIVP return value != 0)
                        # nor must it deviate from the reference run w.r.t. simulation reference values

                        if rc != 0:
                            checkpoints_ok &= False
                            logging.error("cp["+str(cp)+"] ... FATAL return value")
                            logging.info(stdout)
                            logging.info(stderr)
                            faulty_checkpoints.append(cp)
                        else:
                            logging.info(stdout)

        def compare_checkpoint_results(campaign_h5_fpath, checkpoint):
            logging.info(f"=====================================")
            logging.info(f"Comparing checkpoint {checkpoint} ...")
            from hdf_types import get_res_as_dict, get_perf_as_dict, get_cfgs_as_dict
            checkflag = True
            with h5py.File(campaign_h5_fpath, 'r', libver='latest') as hdf:
                h5_ref_dat = hdf['REF']['DAT']
                h5_chk_dat = hdf['REF']['CHECKPOINTS']['DAT_'+str(checkpoint)]

                res_ref = get_res_as_dict(h5_ref_dat['res'][0]) # default to use the latest result element
                chk_ref = get_res_as_dict(h5_chk_dat['res'][0]) # "

                logging.info('Test cp[' + str(checkpoint) + '] against reference ...')
                logging.info('[KEY]:\t[REF],\t[CHECKPOINT]')
                for ref_key in res_ref:
                    logging.info(f"{ref_key}:\t{res_ref[ref_key]},\t{chk_ref[ref_key]}")

                # check simulation flags, these must not differ
                if res_ref['main_ret'] != chk_ref['main_ret']:
                    logging.error("> checkpoint <main return value> mismatch")
                    checkflag &=False

                # check simulation flags, these may differ
                from hdf_types import is_mask, is_error
                if is_error(chk_ref):
                    logging.error("> checkpoint simulation flags indicate error [" + hex(chk_ref['sim_flags'])+"]")
                    checkflag &= False
                if is_mask(chk_ref, 'CHECKPOINT_RESTORE_SUCCESSFUL') == False:
                    logging.error("> checkpoint simulation flags does not indicate restored checkpoint [" + hex(chk_ref['sim_flags'])+"]")
                    logging.info("Using checkpoint to boot ... not ok!")
                    checkflag &= False
                else:
                    logging.info("Using checkpoint to boot? ... ok!")

                # check final clock cycle count, they should not differ, but we give a +-1 tolerance (TODO is this ok?)
                #smaller = chk_ref['final_cc'] < (res_ref['final_cc'] - 1)
                #larger = chk_ref['final_cc'] > (res_ref['final_cc'] + 1)
                #if smaller or larger:
                if chk_ref['final_cc'] != res_ref['final_cc']:
                    checkflag &= False
                    logging.error("> checkpoint <final clock cycle> mismatch")

                # check final program counter of the faulty cores, these must not differ
                if res_ref['final_pc_faulty'] != chk_ref['final_pc_faulty']:
                    logging.error("> checkpoint <final pc faulty> mismatch")
                    checkflag &= False

                # check final program counter of the faulty cores, these should differ because we do not converge with reference core
                if res_ref['final_pc_shadow'] == chk_ref['final_pc_shadow']:
                    logging.error("> checkpoint <final pc shadow> mismatch")
                    checkflag &= False

                # check final program counter of the ISS cores, these must not differ
                if res_ref['final_pc_iss'] != chk_ref['final_pc_iss']:
                    logging.error("> checkpoint <final pc iss> mismatch")
                    checkflag &= False

                if ("mem_hash" in h5_ref_dat) and ("mem_hash" in h5_chk_dat):
                    from checkmatch_campaign import compare_memory_hashes

                    ref_mem_hashes = h5_ref_dat['mem_hash'][()]
                    rtl_mem_hashes = h5_chk_dat['mem_hash'][()]
                    eq = compare_memory_hashes(ref_mem_hashes, rtl_mem_hashes)
                    checkflag &= eq
                    if not eq:
                        logging.info("Comparing mem_hash ... not ok!")
                    else:
                        logging.info("Comparing mem_hash ... ok.")
                else:
                    if ("mem_hash" in h5_ref_dat) or ("mem_hash" in h5_chk_dat):
                        logging.error(f"mem_hash mismatch.")
                        checkflag &= False
            skipflag = False
            if(checkflag == False and checkpoint == res_ref['final_cc']):
                logging.warning(f"Hold on! This is an EOS checkpoint (final checkpoint as such unbootable). Is safe to ignore.")
                skipflag = True
            logging.info(f"=====================================")
            return checkflag, skipflag, ( res_ref['final_cc'] - chk_ref['final_cc'])

        # consolidate:
        with tqdm(total=len(checkpoints), desc="Comparing Checkpoints Runs...") as pbar:
            with h5py.File(args.out_dir + '/campaign.hdf5', 'a', libver='latest') as hdf:
                if 'CHECKPOINTS' not in hdf['REF']:
                    hdf['REF'].create_group('CHECKPOINTS')

                for cp in checkpoints:
                    if cp in faulty_checkpoints:
                        pbar.update()
                        continue
                    outgroup = 'DAT_' + str(cp)
                    if outgroup not in hdf['REF']['CHECKPOINTS']:
                        hdf['REF']['CHECKPOINTS'].create_group(outgroup)
                    with h5py.File(hdfs[cp], 'r', libver='latest') as hdf_cr:
                        if 'res' not in hdf_cr['DAT'] or len(hdf_cr['DAT']['res']) == 0:
                            logging.error("cp[%s] produced no result", cp)
                            faulty_checkpoints.append(cp)
                            checkpoints_ok = False
                            pbar.update()
                            continue
                        hdf['REF']['CHECKPOINTS'][outgroup]['res'] = hdf_cr['DAT']['res'][()]
                        # performance not really relevant for reference runs, but maybe useful to estimate RTL convergence worst case scenario
                        if 'perf' in hdf_cr['DAT']:
                            hdf['REF']['CHECKPOINTS'][outgroup]['perf'] = hdf_cr['DAT']['perf'][()]
                        if 'march' in hdf_cr['DAT']:
                            hdf['REF']['CHECKPOINTS'][outgroup]['march'] = hdf_cr['DAT']['march'][()]
                        if 'mem_hash' in hdf_cr['DAT']:
                            hdf['REF']['CHECKPOINTS'][outgroup]['mem_hash'] = hdf_cr['DAT']['mem_hash'][()]
                        if 'tlm' in hdf_cr['DAT']:
                            hdf['REF']['CHECKPOINTS'][outgroup]['tlm'] = hdf_cr['DAT']['tlm'][()]
                        if 'rtl' in hdf_cr['DAT']:
                            hdf['REF']['CHECKPOINTS'][outgroup]['rtl'] = hdf_cr['DAT']['rtl'][()]

                    cmp, mute_checkpoint, cc_dev = compare_checkpoint_results(args.out_dir + '/campaign.hdf5', cp)
                    if cmp == False and mute_checkpoint == False:
                        logging.error("cp["+str(cp)+"] ... Compare failed.")
                        logging.warning(f"removing cp[{cp}] from cp list with renaming to /faulty-{cp}")
                        os.rename(f"{env_cfg['cro_path']}/{str(cp)}", f"{env_cfg['cro_path']}/faulty-{str(cp)}")
                        faulty_checkpoints.append(cp)
                    elif cmp == True and mute_checkpoint == False:
                        if cc_dev != 0:
                            os.rename(env_cfg['cro_path']+"/"+str(cp), env_cfg['cro_path']+"/"+str(cp-cc_dev))
                    else:
                        _unused_ = False #nothing to do.

                    checkpoints_ok &= cmp | mute_checkpoint
                    pbar.update()

        out_dir.cleanup()
        logging.info(str(len(checkpoints)-len(faulty_checkpoints)) + "/" + str(len(checkpoints)) + " Boot Checkpoints match!")

    if checkpoints_ok != True or len(faulty_checkpoints) != 0:
        if args.skip_verify_cp == False: 
            logging.error(f"Faulty checkpoints: {faulty_checkpoints}.")
            logging.error("Checkpoint Verification Failed!")
        logging.error("Prepare Campaign Failed.")
        return 1
    logging.info("Prepare Campaign Done.")
    return 0

if __name__ == "__main__":
    sys.exit(main())
