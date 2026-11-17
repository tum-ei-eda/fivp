#!/usr/bin/env python3

import logging
format = "%(asctime)s: %(message)s"
logging.basicConfig(format=format, level=logging.INFO, datefmt="%H:%M:%S")

import h5py
import numpy as np
from tqdm import tqdm
import concurrent
from concurrent.futures import ThreadPoolExecutor
import multiprocessing

from hdf_types import get_res_as_dict, is_mask, is_error

def get_exp_cfgs(f_h5, exp_nmb=None):
    with h5py.File(f_h5, 'r', libver='latest') as h5:
        if exp_nmb == None:
            return h5['exps_cfgs'][()]
        else:
            return h5['exps_cfgs'][()][exp_nmb]

def get_result_dataset(path, exp_nmb):
    from hdf_types import get_res_as_dict
    with h5py.File(path, 'r', libver='latest') as h5:
        return get_res_as_dict(h5['exps'][f'EX_%s' % (str(exp_nmb).zfill(3))]['pDAT']['res'][()][0])

def get_dataset(path, ds_name, gp0=None, gp1=None, gp2=None):
    with h5py.File(path, 'r', libver='latest') as h5:
        ds = None
        if gp0 != None and gp1 != None and gp2 != None:
            ds = h5[gp0][gp1][gp2][ds_name]
        elif gp0 != None and gp1 != None:
            ds = h5[gp0][gp1][ds_name]
        elif gp0 != None:
            ds = h5[gp0][ds_name]
        else:
            ds = h5[ds_name]
        return ds[()]

def compare_memory_hashes(A_hashes, B_hashes):
    '''
    hashes of ds(3,) with [0][()] containing start addresses [1][()] end addresses and [2][()] the hash values
    All must match
    '''
    return len(A_hashes) > 0 and np.array_equal(A_hashes, B_hashes)

def compare_rtl_traces(A_trace, B_trace):
    '''
    hashes of ds(9,) with [clock_cycle, fe_addr, fe_dat, if_pc, if_dat, de_pc, de_dat, ecause, eflag] as header
    We take the subset_trace and match it to the longer trace. The traces may have the same length.
    '''
    if len(A_trace) == 0 or len(B_trace) == 0:
        return False
    if len(A_trace) == len(B_trace):
        a_start = 0
        b_start = 0
    elif min(len(A_trace), len(B_trace)) <= 2:
        # The existing checkpoint alignment discards two startup samples.
        # It must leave an observed suffix to compare.
        return False
    elif len(A_trace) > len(B_trace):
        b_start = 2
        a_start = len(A_trace) - (len(B_trace) - 2)
    else:
        a_start = 2
        b_start = len(B_trace) - (len(A_trace) - 2)

    matches = np.array_equal(A_trace[a_start:], B_trace[b_start:])
    if not matches:
        logging.error('RTL trace suffixes differ after rows %d/%d', a_start, b_start)
    return matches

def check_dynamic_as_masked(set_path, exp_nmb, exp_cfg=None):
    exp_str = f'EX_%s' % (str(exp_nmb).zfill(3))

    checkflag = True

    # we need to make sure that the RTL is equal to the reference simulation:
    with h5py.File(set_path+"/rtl/campaign.hdf5", 'r', libver='latest') as h5:
        if f"exps/{exp_str}/pDAT/mem_hash" not in h5:
            logging.error(f"RTL {exp_str} does not have mem_hash dataset")
            return False
        if f"REF/DAT/mem_hash" not in h5:
            logging.error(f"{set_path}/rtl/campaign.hdf5 does not have Memory Hash")
            return False

    ref_mem_hashes = get_dataset(set_path+"/rtl/campaign.hdf5", "mem_hash", "REF/DAT")
    rtl_mem_hashes = get_dataset(set_path+"/rtl/campaign.hdf5", "mem_hash", f"exps/{exp_str}/pDAT")

    checkflag &= compare_memory_hashes(ref_mem_hashes, rtl_mem_hashes)
    if checkflag == False:
        logging.error(f'{exp_str} Failed Memory Hash Check of RTL vs. Reference')
        return checkflag

    # we can also further make sure that the rtl signal trace matches the reference
    rtl_rtl_trace = get_dataset(set_path+"/rtl/campaign.hdf5", "rtl", "REF", "DAT")
    ref_rtl_trace = get_dataset(set_path+"/rtl/campaign.hdf5", "rtl", f"exps/{exp_str}/pDAT")

    checkflag &= compare_rtl_traces(ref_rtl_trace, rtl_rtl_trace)
    if checkflag == False:
        logging.warning(f'{exp_str} Failed to match rtl trace of RTL vs. Reference')
        logging.info('checking simulation stats. Iff matching, the fault masked in-pipeline...')
        checkflag = True

        from hdf_types import get_res_as_dict
        ref_res = get_res_as_dict(get_dataset(set_path+"/rtl/campaign.hdf5", "res", "REF/DAT")[0])
        rtl_res = get_res_as_dict(get_dataset(set_path+"/rtl/campaign.hdf5", "res", f"exps/{exp_str}/pDAT")[0])

        if ref_res['main_ret'] != rtl_res['main_ret']:
            logging.error(f"EX_%d checkpoint <main return value> mismatch [%d != %d]" % (exp_nmb, ref_res['main_ret'], rtl_res['main_ret']))
            checkflag &=False
        if ref_res['final_cc'] != rtl_res['final_cc']:
            checkflag &= False
            logging.error(f"EX_%d final clock cycle mismatch [%d != %d]" % (exp_nmb, ref_res['final_cc'], rtl_res['final_cc']))
        # check final program counter of the faulty cores, these must not differ
        if ref_res['final_pc_faulty'] != rtl_res['final_pc_faulty']:
            logging.error(f"EX_%d <final pc faulty mismatch [%d != %d]" % (exp_nmb, ref_res['final_pc_faulty'], rtl_res['final_pc_faulty']))
            checkflag &= False

        if checkflag == True:
            logging.info('... in-pipeline mask Ok.')
        else:
            logging.error('... in-pipeline mask not Ok.')

    return checkflag

def check_dynamic_as_iss(set_path, exp_nmb, exp_cfg=None):
    exp_str = f'EX_%s' % (str(exp_nmb).zfill(3))
    checkflag = True

    with h5py.File(set_path+"/dyn/campaign.hdf5", 'r', libver='latest') as h5:
        if f"exps/{exp_str}/pDAT/res" not in h5:
            logging.error(f"DYN {exp_str} does not have a res dataset")
            return False
    dyn_res = get_res_as_dict(get_dataset(set_path+"/dyn/campaign.hdf5", "res", f"exps/{exp_str}/pDAT")[0])

    with h5py.File(set_path+"/crrtl/campaign.hdf5", 'r', libver='latest') as h5:
        if f"exps/{exp_str}/pDAT/res" not in h5:
            logging.error(f"CRRTL {exp_str} does not have a res dataset")
            return False
    crrtl_res = get_res_as_dict(get_dataset(set_path+"/crrtl/campaign.hdf5", "res", f"exps/{exp_str}/pDAT")[0])

    if is_mask(dyn_res, 'RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT'):
        # DUE that we can "ignore" as such (not possible to match dynamic traces ISS<->RTL)
        if not is_mask(crrtl_res, 'RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT'):
            logging.error(f"EX[{exp_nmb}] DYN is max cycle, CRRTL not")
            checkflag &= False
    elif is_mask(dyn_res, 'RUNTIME_EXIT_DETECTABLE_UNRECOVERABLE_ERROR'):
        # DUE that we can "ignore" as such (not possible to match dynamic traces ISS<->RTL)
        if not is_mask(crrtl_res, 'RUNTIME_EXIT_DETECTABLE_UNRECOVERABLE_ERROR'):
            logging.error(f"EX[{exp_nmb}] DYN is DUE, CRRTL not")
            checkflag &= False
    else:
        # NO DUE. We need to find out if the Corruption is same.
        # we must make sure that the Memory Hashes are equal to the pure RTL simulation. Reason being that we have finished
        # the Simulation as DYN here so the final state must be as the other
        with h5py.File(set_path+"/crrtl/campaign.hdf5", 'r', libver='latest') as h5:
            if f"exps/{exp_str}/pDAT/mem_hash" not in h5:
                logging.error(f"CRRTL {exp_str} does not have mem_hash dataset")
                return False
        crrtl_mem_hashes = get_dataset(set_path+"/crrtl/campaign.hdf5", "mem_hash", f"exps/{exp_str}/pDAT")

        with h5py.File(set_path+"/dyn/campaign.hdf5", 'r', libver='latest') as h5:
            if f"exps/{exp_str}/pDAT/mem_hash" not in h5:
                logging.error(f"DYN {exp_str} does not have mem_hash dataset")
                return False
        dyn_mem_hashes = get_dataset(set_path+"/dyn/campaign.hdf5", "mem_hash", f"exps/{exp_str}/pDAT")

        checkflag &= compare_memory_hashes(crrtl_mem_hashes, dyn_mem_hashes)
        if checkflag == False:
            logging.error(f'{exp_str} Failed Memory Hash Check of CRRTL vs. DYN')
            return checkflag

    return checkflag

def check_dynamic_as_tlm(set_path, exp_nmb, exp_cfg=None):
    """Compare committed effects at the same configured TLM completion boundary.

    Both execution modes must reach that boundary without simulator errors.
    Cycle counts may differ between ISS and RTL, so compare ordered bus events
    without their timestamps, together with all recorded final memory hashes.
    Missing observations do not establish a match.
    """
    exp_path = f"exps/EX_{str(exp_nmb).zfill(3)}/pDAT"
    observations = []
    for mode in ('dyn', 'crrtl'):
        with h5py.File(f"{set_path}/{mode}/campaign.hdf5", 'r', libver='latest') as h5:
            if any(f"{exp_path}/{name}" not in h5 for name in ('res', 'tlm', 'mem_hash')):
                logging.error(f"{mode} {exp_path} lacks TLM completion observations")
                return False
            result = get_res_as_dict(h5[f"{exp_path}/res"][0])
            if is_error(result) or not is_mask(result, 'FINISHED_TLM_RANGE'):
                return False
            events = h5[f"{exp_path}/tlm"][()]
            memory = h5[f"{exp_path}/mem_hash"][()]
            if len(events) == 0 or len(memory) == 0:
                return False
            observations.append((events, memory))
    (a_events, a_memory), (b_events, b_memory) = observations
    if a_events.shape != b_events.shape or not np.array_equal(a_memory, b_memory):
        return False
    # Structured HDF5 rows and the legacy positional representation are supported.
    if a_events.dtype.names is not None and b_events.dtype.names is not None:
        fields = ('command', 'address', 'data', 'byte_enable', 'data_length', 'byte_enable_len', 'response')
        return all(name in a_events.dtype.names and name in b_events.dtype.names and
                   np.array_equal(a_events[name], b_events[name]) for name in fields)
    return np.array_equal(a_events[:, 1:], b_events[:, 1:])

def check_dynamic_as_rtl(set_path, exp_nmb, exp_cfg=None):
    exp_str = f'EX_%s' % (str(exp_nmb).zfill(3))
    checkflag = True

    # we check against CRRTL here, because the boot matches. Additionally, at this point we have already checked RTL vs.
    # CRRTL equivalence, so we can just take the CRRTL instead of RTL. This simplifies the matching for DYN

    # we must make sure that the Memory Hashes are equal to the pure RTL simulation. Reason being that we have finished
    # the Simulation as DYN here so the final state must be as the other
    with h5py.File(set_path+"/crrtl/campaign.hdf5", 'r', libver='latest') as h5:
        if f"exps/{exp_str}/pDAT/mem_hash" not in h5:
            logging.error(f"CRRTL {exp_str} does not have mem_hash dataset")
            return False
    crrtl_mem_hashes = get_dataset(set_path+"/crrtl/campaign.hdf5", "mem_hash", f"exps/{exp_str}/pDAT")

    with h5py.File(set_path+"/dyn/campaign.hdf5", 'r', libver='latest') as h5:
        if f"exps/{exp_str}/pDAT/mem_hash" not in h5:
            logging.error(f"DYN {exp_str} does not have mem_hash dataset")
            return False
    dyn_mem_hashes = get_dataset(set_path+"/dyn/campaign.hdf5", "mem_hash", f"exps/{exp_str}/pDAT")

    checkflag &= compare_memory_hashes(crrtl_mem_hashes, dyn_mem_hashes)
    if checkflag == False:
        logging.error(f'{exp_str} Failed Memory Hash Check of CRRTL vs. DYN')
        return checkflag

    # we must also further make sure that the rtl signal trace matches the reference
    crrtl_rtl_trace = get_dataset(set_path+"/crrtl/campaign.hdf5", "rtl", f"exps/{exp_str}/pDAT")
    dyn_rtl_trace = get_dataset(set_path+"/dyn/campaign.hdf5", "rtl", f"exps/{exp_str}/pDAT")

    checkflag &= compare_rtl_traces(crrtl_rtl_trace, dyn_rtl_trace)
    if checkflag == False:
        logging.error(f'{exp_str} Failed to match rtl trace of CRRTL vs. DYN')

    return checkflag

def _diffmask_reference(set_path, exp_nmb, exp_cfg):
    with h5py.File(set_path + "/dyn/campaign.hdf5", 'r', libver='latest') as h5:
        reference = h5.get(f'exps/EX_{exp_nmb:03d}/pDAT/dmr')
        if reference is None or len(reference) == 0:
            return None
        target, bit, cycle = tuple(reference[0])[:3]
    return next((index for index, row in enumerate(exp_cfg)
                 if tuple(row)[1:] == (target, bit, cycle, 0)), None)


def check_dynamic_as_diffmask(set_path, exp_nmb, exp_cfg, _seen=None):
    reference = _diffmask_reference(set_path, exp_nmb, exp_cfg)
    if reference is None:
        return False, 'UNKOWN_FAULTY_MISMATCH'
    return compare_dyn_results(set_path, reference, exp_cfg, _seen)


def compare_dyn_results(set_path, exp_nmb, exp_cfg, _seen=None):
    def get_res(mode, number):
        with h5py.File(f"{set_path}/{mode}/campaign.hdf5", 'r', libver='latest') as h5:
            dataset = h5.get(f'exps/EX_{number:03d}/pDAT/res')
            return get_res_as_dict(dataset[0]) if dataset is not None and len(dataset) else None

    seen = set() if _seen is None else _seen
    while True:
        if exp_nmb in seen:
            logging.error('Cyclic differential-match chain at experiment %s', exp_nmb)
            return False, 'UNKOWN_FAULTY_MISMATCH'
        seen.add(exp_nmb)
        crrtl_res = get_res('crrtl', exp_nmb)
        dyn_result = get_res('dyn', exp_nmb)
        if crrtl_res is None or dyn_result is None:
            logging.error('Experiment %s lacks comparison results', exp_nmb)
            return False, 'UNSIM'

        if is_error(dyn_result):
            if is_mask(dyn_result, 'FAULT_INJECTION_MASKED_INJECTION'):
                return check_dynamic_as_masked(set_path, exp_nmb), 'IMASK_FAULTY_MISMATCH'
            if is_error(crrtl_res):
                return True, None
            return False, 'FAULTY_SIMULATION'
        if is_mask(dyn_result, 'FINISHED_TLM_RANGE'):
            return check_dynamic_as_tlm(set_path, exp_nmb), 'TLM_FAULTY_MISMATCH'
        if is_mask(dyn_result, 'FINISHED_ISS'):
            return check_dynamic_as_iss(set_path, exp_nmb), 'ISS_FAULTY_MISMATCH'
        if is_mask(dyn_result, 'FINISHED_RTL'):
            return check_dynamic_as_rtl(set_path, exp_nmb), 'RTL_FAULTY_MISMATCH'
        if is_mask(dyn_result, 'FINISHED_MASKED'):
            return check_dynamic_as_masked(set_path, exp_nmb), 'MASK_FAULTY_MISMATCH'
        if not is_mask(dyn_result, 'FINISHED_DIFF_MASKED'):
            return False, 'UNKOWN_FAULTY_MISMATCH'
        reference = _diffmask_reference(set_path, exp_nmb, exp_cfg)
        if reference is None:
            logging.error('Experiment %s has missing differential-match metadata or target', exp_nmb)
            return False, 'UNKOWN_FAULTY_MISMATCH'
        exp_nmb = reference


def compare_rtl_results(set_path, exp_nmb):
    def get_res(path, nmb):
        with h5py.File(path, 'r', libver='latest') as h5:
            return get_res_as_dict(h5['exps'][f'EX_%s' % (str(exp_nmb).zfill(3))]['pDAT']['res'][()][0])

    rtl_res = get_res(set_path+"/rtl/campaign.hdf5", exp_nmb)
    crrtl_res = get_res(set_path+"/crrtl/campaign.hdf5", exp_nmb)

    checkflag = True
    # check main result code, these must not differ
    if crrtl_res['main_ret'] != rtl_res['main_ret']:
        logging.error(f"EX_%d checkpoint <main return value> mismatch [%d != %d]" % (exp_nmb, crrtl_res['main_ret'], rtl_res['main_ret']))
        checkflag &=False
    # check simulation flags, these may differ
    #if res_ref['sim_flags'] != chk_ref['sim_flags']:
    # check final clock cycle count, they should not differ, but we give a +-1 tolerance (TODO is this ok? -> no it's not.)
    if crrtl_res['final_cc'] != rtl_res['final_cc']:
        checkflag &= False
        logging.error(f"EX_%d final clock cycle mismatch [%d != %d]" % (exp_nmb, crrtl_res['final_cc'], rtl_res['final_cc']))
    # check final program counter of the faulty cores, these must not differ
    if crrtl_res['final_pc_faulty'] != rtl_res['final_pc_faulty']:
        logging.error(f"EX_%d <final pc faulty mismatch [%d != %d]" % (exp_nmb, crrtl_res['final_pc_faulty'], rtl_res['final_pc_faulty']))
        checkflag &= False
    # check final program counter of the faulty cores, these should differ because we do not converge with reference core
    if crrtl_res['final_pc_shadow'] != rtl_res['final_pc_shadow']:
        logging.error(f"EX_%d checkpoint final pc shadow mismatch [%d != %d]" % (exp_nmb, crrtl_res['final_pc_shadow'], rtl_res['final_pc_shadow']))
        checkflag &= False
    # check final program counter of the ISS cores, these must not differ
    if crrtl_res['final_pc_iss'] != rtl_res['final_pc_iss']:
        logging.error(f"EX_%d checkpoint <final pc iss> mismatch [%d != %d]" % (exp_nmb, crrtl_res['final_pc_iss'], rtl_res['final_pc_iss']))
        checkflag &= False

    return checkflag

def checkmatch_campaign(set_path):
    logging.info('Comparing experiment configs ... ')

    exp_cfgs = {'rtl': None, 'crrtl': None, 'dyn': None}
    # check matching experiments
    for f, c in zip(exp_cfgs.keys(), ['rtl', 'crrtl', 'dyn']):
        exp_cfgs[c] = get_exp_cfgs(set_path+'/' + f + '/campaign.hdf5')

    if len({len(configs) for configs in exp_cfgs.values()}) != 1:
        logging.error('Experiment configuration counts differ between campaigns')
        return False

    config_is_equal = True
    cntr = 0
    mismatching_cfgs = []
    for (r,c,d) in zip(exp_cfgs['rtl'], exp_cfgs['crrtl'], exp_cfgs['dyn']) :
        eq = True if (r == c and r == d and c == d) else False
        config_is_equal &= eq
        if not eq:
            logging.error(f'exp_cfg[%d] not matching' % (cntr))
            mismatching_cfgs.append(cntr)
        cntr += 1

    if config_is_equal:
        logging.info('... OK. Experiment configs matching!')
    else:
        logging.info('... not OK! Experiment configs not matching!')
        return False
    # check RTL <-> CRRTL

    rtl_results_are_equal = True
    rtl_mismatch = []
    logging.info('Comparing CRRTL with RTL simulation results ... ')
    with tqdm(total=len(exp_cfgs['rtl']), desc="Comparing Dynamic Runs...") as pbar:
        with ThreadPoolExecutor(max_workers=multiprocessing.cpu_count()) as executor:
            def f(set_path, exp_iter):
                eq = compare_rtl_results(set_path, exp_iter)
                pbar.update()
                return eq, exp_iter

            futures = [executor.submit(f, set_path, exp_iter) for exp_iter in range(len(exp_cfgs['rtl']))]
            for idx, future in enumerate(concurrent.futures.as_completed(futures)):
                eq, exp_iter = future.result()
                rtl_results_are_equal &= eq
                if not eq:
                    logging.error(f'EX_{exp_iter} results not matching')
                    rtl_mismatch.append(exp_iter)

    logging.info('Comparing DYN with CRRTL simulation results ... ')
    dyn_results_are_equal = True
    dyn_mismatch = {'UNSIM':[],
                    'FAULTY_SIMULATION':[],
                    'TLM_FAULTY_MISMATCH': [],
                    'ISS_FAULTY_MISMATCH': [],
                    'RTL_FAULTY_MISMATCH':[],
                    'MASK_FAULTY_MISMATCH':[],
                    'IMASK_FAULTY_MISMATCH':[],
                    'UNKOWN_FAULTY_MISMATCH':[]}

    with tqdm(total=len(exp_cfgs['crrtl']), desc="Comparing Dynamic Runs...") as pbar:
        with ThreadPoolExecutor(max_workers=multiprocessing.cpu_count()) as executor:
            def f(set_path, exp_iter, exp_cfgs):
                eq, type = compare_dyn_results(set_path, exp_iter, exp_cfgs)
                pbar.update()
                return eq, type, exp_iter

            futures = [executor.submit(f, set_path, exp_iter, exp_cfgs['rtl']) for exp_iter in range(len(exp_cfgs['crrtl']))]
            for idx, future in enumerate(concurrent.futures.as_completed(futures)):
                eq, type, exp_iter = future.result()
                dyn_results_are_equal &= eq
                if not eq:
                    logging.error(f'EX_{exp_iter} results not matching')
                    dyn_mismatch[type].append(exp_iter)

    if rtl_results_are_equal and dyn_results_are_equal:
        logging.info('... OK. Experiment simulation results matching!')
    else:
        logging.info('... not OK! Experiment simulation results not matching!')
        logging.info(f'RTL<->CRRTL fails: {rtl_mismatch}')
        logging.info(f'CRRTL<->DYN fails: {dyn_mismatch}')

    return rtl_mismatch, dyn_mismatch

    # check CRRTL <-> DYN (infers RTL <-> DYN)

def mkdirs(path):
    import os
    if not os.path.exists(path):
        os.makedirs(path)

def replay_log_experiment(set_path, set_type, exp_nmb):
    from hdf_types import get_empty_h5_env_attrs_dict, read_h5_group_attributes, write_h5_group_attributes, get_cfgs_as_dict
    env_cfg = None
    #cr_cfg = None
    #campaign_fpath = set_path+"/"+set_type+"/campaign.hdf5"
    campaign_fpath = set_path+"/campaign.hdf5"

    with h5py.File(campaign_fpath, 'r', libver='latest') as hdf:
        env_cfg = read_h5_group_attributes(hdf['env_config'], get_empty_h5_env_attrs_dict())
    #    cr_cfg = read_h5_group_attributes(hdf['REF'], get_empty_checkpoint_cfg_attrs_dict())

    # In output dir append existing replay.h5 while pointing to old cro [and mro]?
    # add original experiment config to set

    exp_cfg = get_cfgs_as_dict(get_exp_cfgs(campaign_fpath, exp_nmb))

    mkdirs(set_path + "/replay/ini")
    replay_dir = set_path + "/replay"
    replay_fpath = replay_dir + "/r.h5"
    out_group_path = [f'EX_%s' % (str(exp_nmb).zfill(3)), set_type]
    with h5py.File(replay_fpath, 'a', libver='latest') as oh5:
        # 1. Todos read in ini files and activate all traces for them
        with open(env_cfg['etiss_ini_fpath'], 'r') as if_ini:
            env_cfg['etiss_ini_fpath'] = set_path + "/replay/ini/etiss.ini"
            with open(env_cfg['etiss_ini_fpath'], 'w') as of_ini:
                of_ini.write(if_ini.read())

        with open(env_cfg['vp_ini_fpath'], 'r') as if_ini:
            env_cfg['vp_ini_fpath'] = set_path + "/replay/ini/vp.ini"
            with open(env_cfg['vp_ini_fpath'], 'w') as of_ini:
                of_ini.write(if_ini.read())

        with open(env_cfg['vrtl_ini_fpath'], 'r') as if_ini:
            env_cfg['vrtl_ini_fpath'] = set_path + "/replay/ini/vrtl.ini"
            with open(env_cfg['vrtl_ini_fpath'], 'w') as of_ini:
                s = if_ini.read()
                #s += "\npipelinetrace0.trace_ranges=-1:0"
                #s += "\ntlmtrace.trace_ranges=-1:0"
                of_ini.write(s)

        # 2. Create new experiment config (if not existing) for the expirement to repeat
        #exp_str = f'EX_%s' % (str(exp_nmb).zfill(3))
        exp_group  = None
        if out_group_path[0] not in oh5:
            exp_group = oh5.create_group(out_group_path[0])
        else:
            exp_group = oh5[out_group_path[0]]

        write_h5_group_attributes(exp_group, exp_cfg)

        # 3. Create new set type group to host replay data, next set_type that we repeat should add a group here for itself
        # 4. Delete exisiting datasets for res, perf, tlm, rtl, uart for this experiment and set type
        set_group = None
        if out_group_path[1] in exp_group:
            del exp_group[set_type]
        set_group = exp_group.create_group(set_type)


    env_cfg['mro_path'] = replay_dir + "/mro_hdf5"
    with h5py.File(env_cfg['mro_path'], 'a', libver='latest') as oh5:
        logging.info("MRO dummy ok.")

    # 5. Simulate. Pass existing CRO, Do not use MRO. For Diffmask MROs we need to repeat two experiments.
    #    The one that created the MRO refered to by the DIFF mask MRO and the the one that is referring to it.
    print(exp_cfg)
    from simulate import run_replay
    stdout, stderr, rc = run_replay(
                                    env_config_group_dict=env_cfg
                                  , fault_config_group_dict=exp_cfg
                                  , h5_file_path = replay_fpath
                                  , h5_group_path = '/'.join(out_group_path))
    logging.info(stdout)
    return rc

def main(argv=None):
    import argparse

    def experiment_number(value):
        number = int(value)
        if number < 0:
            raise argparse.ArgumentTypeError('experiment number must be nonnegative')
        return number

    parser = argparse.ArgumentParser(description='Compare campaign results or replay selected experiments.')
    commands = parser.add_subparsers(dest='command', required=True)
    check = commands.add_parser('check', help='compare RTL, checkpoint RTL and dynamic campaigns')
    check.add_argument('set_dir', help='directory containing rtl/, crrtl/ and dyn/, each with campaign.hdf5')

    replay = commands.add_parser('replay', help='run selected experiments and write replay outputs')
    replay.add_argument('campaign_dir', help='directory containing campaign.hdf5')
    replay.add_argument('experiments', type=experiment_number, nargs='+', help='zero-based experiment numbers')
    replay.add_argument('--label', default='replay', help='result group label in replay/r.h5 (default: replay)')
    args = parser.parse_args(argv)

    if args.command == 'check':
        result = checkmatch_campaign(args.set_dir)
        if result is False:
            return 1
        rtl_mismatch, dyn_mismatch = result
        return int(bool(rtl_mismatch) or any(dyn_mismatch.values()))

    failed = False
    for number in args.experiments:
        if replay_log_experiment(args.campaign_dir, args.label, number) != 0:
            failed = True
    return int(failed)


if __name__ == '__main__':
    raise SystemExit(main())
