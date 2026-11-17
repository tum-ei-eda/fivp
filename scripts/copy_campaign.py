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
                        default=None,
                        help="FI start clock cycle",
                        required=False,
                        dest='scc'
    )
    parser.add_argument('--end_clock_cycle',
                        '-ecc',
                        type=int,
                        default=None,
                        help="FI end/stop clock cycle",
                        required=False,
                        dest='ecc'
    )
    parser.add_argument('--fivp_exe',
                        '-fivp',
                        type=check_file,
                        default=None,
                        help='FIVP executable (e.g., within fivp build dir)',
                        required=False,
                        dest='fivp'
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
                        default=None,
                        help="Checkpoint Reference start clock cycle",
                        required=False,
                        dest='cro_scc'
    )
    parser.add_argument('--cro_end_clock_cycle',
                        '-cro_ecc',
                        type=int,
                        default=None,
                        help="Checkpoint Reference start clock cycle",
                        required=False,
                        dest='cro_ecc'
    )
    parser.add_argument('--cro_interval',
                        '-cro_int',
                        type=int,
                        default=None,
                        help="Checkpoint Reference clock cycle interval (res:[cro_scc, cro_scc+cro_int, cro_scc+2*cro_int, ..., cro_ecc])",
                        required=False,
                        dest='cro_int'
    )
    parser.add_argument('--elf',
                        '-elf',
                        type=check_file,
                        default=None,
                        help='Target software to be evaluated on FIVP (e.g., built with FIVP-SDK)',
                        required=False,
                        dest='elf'
    )
    parser.add_argument('--ini',
                        '-ini',
                        type=check_dir,
                        default=None,
                        help='Target software to be evaluated on FIVP (e.g., built with FIVP-SDK)',
                        required=False,
                        dest='ini_dir'
    )
    parser.add_argument('--copy_from',
                        '-cpy',
                        type=check_file,
                        default=None,
                        help='Copy experiments from existing hdf5',
                        required=True,
                        dest='copy_from_h5'
    )
    parser.add_argument('--append_fargs',
                        '-afargs',
                        type=str,
                        default=None,
                        help='Append existing -fargs from original campaign',
                        required=False,
                        dest='append_fargs'
    )
    parser.add_argument('-no-dhash', '--disable_dhash',
                    action='store_true',
                    dest='dhash_disabled')

    args = parser.parse_args()

    args.out_dir = os.path.abspath(args.out_dir)
    output_path = os.path.join(args.out_dir, 'campaign.hdf5')
    if (Path(args.copy_from_h5).resolve() == Path(output_path).resolve()
            or (os.path.exists(output_path) and os.path.samefile(args.copy_from_h5, output_path))):
        parser.error("source and destination campaign must differ")
    if args.ini_dir is not None:
        for name in ('vp.ini', 'etiss.ini', 'vrtl.ini'):
            check_file(os.path.join(args.ini_dir, name))
    mkdirs(args.out_dir)
    mkdirs(args.out_dir+"/cro")
    mkdirs(args.out_dir+"/mro")

    #################################### creating HDF5 file##########################################
    import h5py
    from td import get_target_id_map

    enum_dt = h5py.enum_dtype(hdf_types.enum_dt_raw, basetype='i')
    logging.debug("new enumeration type: " + str(h5py.check_enum_dtype(enum_dt)))
    enum_fault_type_dt = h5py.enum_dtype(hdf_types.enum_dt_raw_fault_type, basetype='i')
    logging.debug("new enumeration type: " + str(h5py.check_enum_dtype(enum_fault_type_dt)))

    env_cfg = hdf_types.get_empty_h5_env_attrs_dict()
    cr_cfg = hdf_types.get_empty_checkpoint_cfg_attrs_dict()

    with h5py.File(args.copy_from_h5, 'r', libver='latest') as hdf_in:
        env_cfg = hdf_types.read_h5_group_attributes(hdf_in['env_config'], env_cfg)
        cr_cfg = hdf_types.read_h5_group_attributes(hdf_in['REF'], cr_cfg)
        env_cfg['number_of_experiments'] = len(hdf_in['exps_cfgs'])
        # Older writers omitted zero-valued attributes, including these starts.
        if env_cfg['clock_start'] is None:
            env_cfg['clock_start'] = 0
        if cr_cfg['checkpoint_reference_start'] is None:
            cr_cfg['checkpoint_reference_start'] = 0

        # Preserve whether the source uses Dhash; a missing attribute reads as
        # None because the configuration template includes optional keys.
        if args.dhash_disabled:
            for key in ('dhash_path', 'dhash_host_address', 'dhash_host_port'):
                env_cfg.pop(key, None)
        elif env_cfg.get('dhash_path'):
            env_cfg['dhash_path'] = os.path.join(args.out_dir, 'dhash.h5')

    for arg, key in ((args.cro_scc, 'checkpoint_reference_start'),
                     (args.cro_ecc, 'checkpoint_reference_end'),
                     (args.cro_int, 'checkpoint_reference_interval')):
        if arg is not None:
            cr_cfg[key] = arg
    if (cr_cfg['checkpoint_reference_start'] is None
            or cr_cfg['checkpoint_reference_end'] is None
            or cr_cfg['checkpoint_reference_interval'] is None
            or cr_cfg['checkpoint_reference_start'] < 0
            or cr_cfg['checkpoint_reference_end'] < cr_cfg['checkpoint_reference_start']
            or cr_cfg['checkpoint_reference_interval'] <= 0):
        parser.error("checkpoint cycles require 0 <= start <= end and a positive interval")

    with h5py.File(args.out_dir + '/campaign.hdf5', 'w', libver='latest') as hdf:
        # create configuration for the entire environment ##########################
        G0 = hdf.create_group('env_config')
        if args.fivp != None:
            env_cfg['FIVP_EXE'] = args.fivp
            fivp_tools = os.path.dirname(args.fivp) + "/vrtl/td_module.so"
            env_cfg['FIVP_TD_MODULE'] = fivp_tools #args.fivp_tools
        if args.elf != None:
            env_cfg['targetsoftware'] = args.elf
        env_cfg['output_directory'] = check_dir(args.out_dir)
        if args.ini_dir != None:
            env_cfg['vp_ini_fpath'] = check_file(args.ini_dir+"/vp.ini")
            env_cfg['etiss_ini_fpath'] = check_file(args.ini_dir+"/etiss.ini")
            env_cfg['vrtl_ini_fpath'] = check_file(args.ini_dir+"/vrtl.ini")
        if args.scc != None:
            env_cfg['clock_start'] = args.scc
        if args.ecc != None:
            env_cfg['clock_end'] = args.ecc
        # The reference run regenerates checkpoints, so never point it at the
        # source campaign's checkpoint directory.
        env_cfg['cro_path'] = args.out_dir+"/cro"
        if args.append_fargs not in [None, '']:
            env_cfg['fargs'] = ((env_cfg['fargs'] + ' ') if env_cfg['fargs'] not in [None, ''] else '') + f"{args.append_fargs}"

        print(f"env_cfg['fargs']: {env_cfg['fargs']}")

        env_cfg['mro_path'] = args.out_dir+"/mro"
        hdf_types.write_h5_group_attributes(G0, env_cfg)
        ############################################################################
        # create the experiment groups and specify the configuration for each expriment.
        G1 = hdf.create_group('exps')
        experiments = []
        experiments_names = []
        #logging.debug(os.path.dirname(fivp_tools))
        #td_ubit_map = get_target_ubit_map(os.path.dirname(fivp_tools))
        #nmb_ubits = len(td_ubit_map)

        ############################################################################
        # create the campaign target dictionary
        #G3 = hdf.create_group('target_dictionary')
        #   1) test whether current this FIVP has the same TD than the one we are copying from
        #   2) if so simply copy it. We can also copy the exps_cfgs 1:1
        #   3) if not, we need to get the TD from the current FIVP, but also map exps_cfg manually
        logging.info("Checking target dictionaries of source campaign and target FIVP.")
        fivp_tools = env_cfg['FIVP_TD_MODULE']
        td_src = []
        with h5py.File(args.copy_from_h5, 'r', libver='latest') as hdf_in:
            td_src = hdf_in['target_dictionary'][()]

        dt = np.dtype([ ('name', h5py.string_dtype(encoding='utf-8')), ('size', 'uint64'), ('ubit_start', 'uint64'), ('ubit_end', 'uint64')])
        target_id_map = get_target_id_map(os.path.dirname(fivp_tools))
        td_dst = [ (v['name'], v['size'], v['ubit_start'], v['ubit_end']) for v in target_id_map]
        td_ds = hdf.create_dataset('target_dictionary', dtype=dt, shape=(len(target_id_map),), data=td_dst)
        td_dst = hdf['target_dictionary'][()]

        if np.array_equal(td_src, td_dst):
            logging.info("Target Dictionaries of SRC and DST equal... Copying campaign experiment configs.")
            with h5py.File(args.copy_from_h5, 'r', libver='latest') as hdf_in:
                hdf_in.copy(hdf_in['exps_cfgs'], hdf, 'exps_cfgs')
        else:
            destinations = {entry['name']: index for index, entry in enumerate(td_dst)}
            def translate_to_targetdict(exp):
                source_id = int(exp['target_id'])
                if source_id >= len(td_src):
                    raise ValueError(f"source target ID {source_id} is outside its dictionary")
                bit_offset = int(exp['bit_offset'])
                name = td_src[source_id]['name']
                if name not in destinations:
                    raise ValueError(f"destination target dictionary is missing target {name!r}")
                destination_id = destinations[name]
                destination = td_dst[destination_id]
                if bit_offset >= int(destination['size']):
                    raise ValueError(f"bit offset {bit_offset} is outside destination target {name!r}")
                unique_bit = int(destination['ubit_start']) + bit_offset
                for field, value in (('target_id', destination_id), ('ubit', unique_bit)):
                    if value > np.iinfo(exp.dtype.fields[field][0]).max:
                        raise ValueError(f"translated {field} {value} exceeds campaign field width")
                    exp[field] = value
            exps_src = None
            with h5py.File(args.copy_from_h5, 'r', libver='latest') as hdf_in:
                exps_src = hdf_in['exps_cfgs'][()]
            
            logging.info("Target Dictionaries of SRC and DST NOT equal... Translating experiment configs from SRC to DST")
            for exp in exps_src: translate_to_targetdict(exp)
            exp_cfgs_ds = hdf.create_dataset('exps_cfgs', dtype=exps_src.dtype, shape=(len(exps_src),), data=exps_src)
        
        #with h5py.File(args.copy_from_h5, 'r', libver='latest') as hdf_in:
        #    logging.info("Copying Campaign Target Dictionary.")
        #    hdf_in.copy(hdf_in['target_dictionary'], hdf, 'target_dictionary')
        #    logging.info("Copying Campaign Experiment configs.")
        #    hdf_in.copy(hdf_in['exps_cfgs'], hdf, 'exps_cfgs')
        ############################################################################

        logging.info("Generating Checkpoint Restore Objects (CRO):")

        G2 = hdf.create_group('REF')
        #ex_num = "EX_REF"
        #G2_1 = G2.create_group(ex_num)

        #G2_1 = G2.create_group('CFG') # group for configuration

        if args.cro_scc != None:
            cr_cfg['checkpoint_reference_start'] = args.cro_scc
        if args.cro_ecc != None:
            cr_cfg['checkpoint_reference_end'] = args.cro_ecc
        if args.cro_int != None:
            cr_cfg['checkpoint_reference_interval'] = args.cro_int
        hdf_types.write_h5_group_attributes(G2, cr_cfg)

        G2_1 = G2.create_group('DAT')

    from simulate import get_tcp_port, run_reference, running_dhash_server
    rcfg = env_cfg
    dhash_cmd = None
    if env_cfg.get('dhash_path'):
        rcfg = copy.deepcopy(env_cfg)
        port = get_tcp_port()
        rcfg['dhash_host_address'] = '127.0.0.1'
        rcfg['dhash_host_port'] = port
        dhash_server_exe = os.path.dirname(rcfg['FIVP_EXE']) + "/src/common/dhash_server"
        dhash_cmd = [dhash_server_exe, str(port), rcfg['dhash_path']]
    with running_dhash_server(dhash_cmd, shutdown_timeout=1):
        stdout, stderr, rc = run_reference(rcfg, cr_cfg, h5_file_path=output_path, h5_group_path='REF/DAT')

    if rc != 0:
        logging.error("Reference simulation failed with return code %s", rc)
        return 1
    logging.info("Prepare Campaign Done.")
    return 0

if __name__ == "__main__":
    sys.exit(main())
