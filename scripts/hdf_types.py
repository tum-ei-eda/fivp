import logging

import h5py

def write_h5_group_attributes(h5_group, attr_dict):
    """Store configured values, including zero, False and empty strings."""
    for name, value in attr_dict.items():
        if value is not None:
            h5_group.attrs[name] = value

def read_h5_group_attributes(h5_group, attr_dict):
    for a in attr_dict.keys():
        attr_dict[a] = h5_group.attrs.get(a)

    return attr_dict

def get_empty_h5_env_attrs_dict():
    dict = {
        'FIVP_EXE': None,
        'FIVP_TD_MODULE': None,
        'targetsoftware': None,
        'output_directory': None,
        'vp_ini_fpath': None,
        'etiss_ini_fpath': None,
        'vrtl_ini_fpath': None,
        'clock_start': None,
        'clock_end': None,
        'number_of_experiments': None,
        'cro_path': None,
        'mro_path': None,
        'fargs': None,
        'dhash_path' : None,
        'dhash_host_address' : None,
        'dhash_host_port' : None
    }
    return dict

def get_empty_checkpoint_cfg_attrs_dict():
    dict = {
        'checkpoint_reference_start': None,
        'checkpoint_reference_end': None,
        'checkpoint_reference_interval': None
    }
    return dict

def get_empty_experiment_attrs_dict():
    dict = {
        'ubit': None,
        #'target': None,
        'target_id' : None,
        'bit_offset': None,
        'cycle': None,
        'fault_type': None
    }
    return dict

enum_dt_raw = {  "UNKNOWN": 0, "TIMEOUT": -1, "ERROR_FAULT_INJECTION": -2, "ERROR_DIFF_MASK_CHECK": -3, "ERROR_UNKNOWN": -4, "ERROR_CHECKPOINT" :-5,
                 "FINISHED_ISS": 1, "FINISHED_DIFF_REFERENCE" : 2, "FINISHED_REFERENCE" : 3, "FINISHED_RTL" : 4, "FINISHED_REFERENCE_MASKED_INJECTION": 5, "DUT": 6, "FINISHED_TLM_RANGE": 7
         }
enum_simulation_event_flags = {
    'ERROR' :                                           0x8000000000000000
    ,
    'ERROR_SIMULATION_DATA_CORRUPTED' :                 0x8010000000000000
    ,
    'ERROR_DIFF_MASK_CHECK' :                           0x8001000000000000
    ,
    'ERROR_FAULT_INJECTION' :                           0x8000100000000000
    ,
    'ERROR_FAULT_INJECTION_SETUP' :                     0x8000200000000000
    ,
    'ERROR_FAULT_INJECTION_WARMUP_TIMEOUT' :            0x8000400000000000
    ,
    'ERROR_FAULT_INJECTION_WRONG_UNIQUE_BIT' :          0x8000800000000000
    ,
    'ERROR_TIMEOUT' :                                   0x8000010000000000
    ,
    'ERROR_DHASH_SELF_REFERENCE' :                      0x8000020000000000
    ,
    'ERROR_UNKNOWN_EXIT_MANAGER_EXCEPTION' :            0x8000001000000000
    ,
    'ERROR_DHASH_SERVER_TIMEOUT' :                      0x8000002000000000
    ,
    'ERROR_DHASH_RESPONSE_VERIFICATION' :               0x8000004000000000
    ,
    'ERROR_DHASH_REQUEST_INVALID' :                     0x8000008000000000
    ,
    'ERROR_UNKNOWN_CPU_MUX_ERROR' :                     0x8000000100000000
    ,
    'ERROR_CHECKPOINT_RESTORE_UNKNOWN' :                0x8000000200000000
    ,
    'ERROR_CHECKPOINT_CREATE' :                         0x8000000400000000
    ,
    'ERROR_CHECKPOINT_RESTORE_MISALIGN' :               0x8000000800000000
    ,
    'UNKNOWN' :                                                          0
    ,
    'FINISHED_ISS' :                                    0x0000000000000001
    ,
    'FINISHED_DIFF_MASKED' :                            0x0000000000000002
    ,
    'FINISHED_MASKED' :                                 0x0000000000000004
    ,
    'FINISHED_RTL' :                                    0x0000000000000008
    ,
    'FAULT_INJECTION_SUCCESSFUL' :                      0x0000000000000010
    ,
    'FAULT_INJECTION_MASKED_INJECTION' :                0x0000000000000020
    ,
    'FINISHED_DHASH_HIT' :                              0x0000000000000040
    ,
    'FINISHED_TLM_RANGE' :                              0x0000000000000080
    ,
    'CHECKPOINT_RESTORE_SUCCESSFUL' :                   0x0000000000000100
    ,
    'CHECKPOINT_CREATE_SUCCESSFUL' :                    0x0000000000000200
    ,
    'ENTERED_FIRST_STAGE_COOLDOWN' :                    0x0000000000001000
    ,
    'ENTERED_SECOND_STAGE_COOLDOWN' :                   0x0000000000002000
    ,
    'RUNTIME_EXIT_MANAGER_INSTRUCTION_DATA_DECODE' :    0x0000000000010000
    ,
    'RUNTIME_EXIT_MANAGER_PROGRAM_COUNTER_DECODE' :     0x0000000000020000
    ,
    'RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT' :            0x0000000000040000
    ,
    'RUNTIME_EXIT_MANAGER_ISS_SIGNALED_FINISHED' :      0x0000000000080000
    ,
    'RUNTIME_EXIT_MANAGER_ISS_SIGNALED_TERMINATION' :   0x0000000000100000
    ,
    'RUNTIME_EXIT_DETECTABLE_UNRECOVERABLE_ERROR' :     0x0000000000200000
}
enum_dt_raw_fault_type = {  "BITFLIP": 0, "SET": 1, "RESET": 2
         }

def get_res_as_dict(res):
    ret = { 'main_ret': res[0]
          , 'sim_flags': res[1]
          , 'final_cc': res[2]
          , 'final_pc_faulty': res[3]
          , 'final_pc_shadow': res[4]
          , 'final_pc_iss': res[5]
          , 'final_pc_iss_valid': bool(res[6]) if len(res) > 6 else True
    }
    return ret

PERF_DICT_KEY = ['launch_us', 'setup_us', 'simulation_us', 'epilogue_us', 'fastforward_us', 'warmup_us', 'test_us', 'converge_us']
def get_perf_as_dict(res):
    ret = { 'launch_us': res[0]
          , 'setup_us': res[1]
          , 'simulation_us': res[2]
          , 'epilogue_us': res[3]
          , 'fastforward_us': res[4]
          , 'warmup_us': res[5]
          , 'test_us': res[6]
          , 'converge_us': res[7]
    }
    return ret

TLM_DICT_KEY = ['clock_cycle', 'command', 'address', 'data', 'byte_enable', 'data_length', 'byte_enable_len', 'response']
#TLM_DSET_KEYVAL = [('clock_cycle', 'uint32'), ('command', 'uint8'), ('address', 'uint32'), ('data', 'uint32'), 'byte_enable', 'data_length', 'byte_enable_len', 'response']
def get_tlm_as_dict(res):
    ret = { 'clock_cycle': res[0]
          , 'command': res[1]
          , 'address': res[2]
          , 'data': res[3]
          , 'byte_enable': res[4]
          , 'data_length': res[5]
          , 'byte_enable_len': res[6]
          , 'response': res[7]
    }
    return ret

def get_cfgs_as_dict(res):
    ret = { 'ubit': res[0]
          , 'target_id': res[1]
          , 'bit_offset': res[2]
          , 'cycle': res[3]
          , 'fault_type': res[4]
    }
    return ret

def get_exp_nmb_from_triple_data(t,b,c, data_copy):
    n = 0
    for enmb, target_id, bit_offset, cycle, _ in data_copy:
        if t == target_id and b == bit_offset and c == cycle:
            return enmb, n
        n +=1
    #e_nmb = next( value[0] for index,value in enumerate(data_copy) if value[2]==t and value[3]==b and value[4] ==c)
    return -1, -1

def get_exp_nmb_from_triple(t,b,c,h5):
    #n = 0
    #for ubit, target_id, bit_offset, cycle, fault_type in h5['exps_cfgs']:
    #    if t == target_id and b == bit_offset and c == cycle: break
    #    n += 1
    return get_exp_nmb_from_triple_data(t,b,c,h5['exps_cfgs'][()])

def h5_get_exp_nmb(t, b, c, h5_fpath):
    with h5py.File(h5_fpath, 'r', libver='latest') as h5: return get_exp_nmb_from_triple(t,b,c,h5)

def h5_get_exp_triplet(e_nmb, h5_fpath):
    dict = get_empty_experiment_attrs_dict()
    with h5py.File(h5_fpath, 'r', libver='latest') as h5:
        exp_cfg_raw = h5['exps_cfgs'][e_nmb,]
        dict['ubit'] = exp_cfg_raw[0]
        dict['target_id'] = exp_cfg_raw[1]
        dict['bit_offset'] = exp_cfg_raw[2]
        dict['cycle'] = exp_cfg_raw[3]
        dict['fault_type'] = exp_cfg_raw[4]
    return dict['target_id'], dict['bit_offset'], dict['cycle']


# Completion reasons describe the simulator path, not application correctness.
def is_mask(res, mask):
    try:
        flag = enum_simulation_event_flags[mask]
        return (int(res['sim_flags']) & flag) == flag
    except (KeyError, TypeError, ValueError):
        logging.info("Cannot read simulation flag %s from %r", mask, res)
        return False


def is_error(res):
    return is_mask(res, 'ERROR')


def classify_result_from_compound(result):
    if is_error(result):
        if is_mask(result, 'FAULT_INJECTION_MASKED_INJECTION'):
            return 'injmask'
        known_errors = (
            'ERROR_SIMULATION_DATA_CORRUPTED', 'ERROR_DIFF_MASK_CHECK',
            'ERROR_FAULT_INJECTION', 'ERROR_FAULT_INJECTION_SETUP',
            'ERROR_FAULT_INJECTION_WARMUP_TIMEOUT', 'ERROR_FAULT_INJECTION_WRONG_UNIQUE_BIT',
            'ERROR_UNKNOWN_EXIT_MANAGER_EXCEPTION', 'ERROR_UNKNOWN_CPU_MUX_ERROR',
            'ERROR_CHECKPOINT_RESTORE_UNKNOWN', 'ERROR_CHECKPOINT_CREATE',
            'ERROR_CHECKPOINT_RESTORE_MISALIGN', 'ERROR_DHASH_SERVER_TIMEOUT',
            'ERROR_DHASH_RESPONSE_VERIFICATION', 'ERROR_DHASH_REQUEST_INVALID',
        )
        return 'errors' if any(is_mask(result, flag) for flag in known_errors) else 'unknown_errors'
    for flag, category in (
            ('FINISHED_TLM_RANGE', 'tlm'), ('FINISHED_ISS', 'iss'),
            ('FINISHED_RTL', 'rtl'), ('FINISHED_MASKED', 'msk'),
            ('FINISHED_DIFF_MASKED', 'dif'), ('FINISHED_DHASH_HIT', 'dhash')):
        if is_mask(result, flag):
            return category
    return 'unknown_result'


def classify_result(data):
    if 'res' not in data or len(data['res']) == 0:
        return 'unsim'
    return classify_result_from_compound(get_res_as_dict(data['res'][0]))
