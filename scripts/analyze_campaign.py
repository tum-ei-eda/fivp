#!/usr/bin/env python3
"""Summarize HDF5 campaigns, classify application outcomes, and plot timings."""

import concurrent.futures
import json
import logging
from concurrent.futures import ThreadPoolExecutor
from functools import partial
from pathlib import Path

import click
import h5py
import numpy as np
from tqdm import tqdm

import hdf_types
from hdf_types import (
    classify_result,
    classify_result_from_compound,
    get_cfgs_as_dict,
    get_perf_as_dict,
    get_res_as_dict,
    is_mask,
)
from plot_hist import filled_hist, stack_hist

data_str = 'simulation_us'


RESULT_CATEGORIES = (
    'unsim', 'injmask', 'errors', 'unknown_errors', 'unknown_result',
    'iss', 'tlm', 'rtl', 'msk', 'dif', 'dhash',
)

BUILD_PROFILES = ('rtl', 'crb', 'crb_cmsk', 'crb_mls', 'crb_cdif_feec')


def _campaign_build_profile(campaign_fpath):
    """Recognize MODE/campaign.hdf5 without relabeling historical ancestors."""
    profile = Path(campaign_fpath).parent.name
    return profile if profile in BUILD_PROFILES else None


def _experiment_data(hdf, name, *, prefer_consolidated=False,
                     fields=('res', 'perf', 'tlm', 'dhash', 'ddif')):
    """Prefer live worker data; use snapshots when links are unavailable.

    A resumed campaign may update pDAT while leaving an older RES snapshot.
    Explicit snapshot analysis keeps that source when following match chains.
    """
    current = hdf.get(f'exps/{name}/pDAT')
    if current is not None and not prefer_consolidated:
        return current
    if hdf.get('RES/DRES') is not None:
        index = int(name[3:])
        results = hdf['RES']
        data = {'_experiment_id': index}
        for source, target in [('DRES', 'res'), ('DPERF', 'perf'), ('DTLM', 'tlm'),
                               ('DHASH', 'dhash'), ('DDIF', 'ddif')]:
            present = results.get(source + '_PRESENT') if target in fields else None
            if present is not None and (index >= len(present) or not present[index]):
                continue
            dataset = results.get(source) if target in fields else None
            if dataset is not None and 0 <= index < len(dataset):
                row = dataset[index]
                if target == 'tlm':
                    lengths = results.get('DTLM_LENGTHS')
                    if lengths is not None:
                        row = row[:int(lengths[index]) if index < len(lengths) else 0]
                data[target] = row if target == 'tlm' else [row]
        return data
    return current if current is not None else {}


def _experiment_names(hdf):
    names = set(hdf['exps']) if 'exps' in hdf else set()
    # A newly prepared campaign may not have result groups for every trial yet.
    for source in ('exps_cfgs', 'RES/DRES'):
        dataset = hdf.get(source)
        if dataset is not None:
            names.update(f'EX_{index:03d}' for index in range(len(dataset)))
    return sorted(names)


def _print_result_groups(groups):
    click.echo(f'total[{sum(map(len, groups.values()))}]')
    for category, experiments in groups.items():
        detail = f' {experiments}' if category in RESULT_CATEGORIES[:5] else ''
        click.echo(f'{category}[{len(experiments)}]{detail}')


def summarize_campaign(campaign_fpath):
    """Print completion counts without requiring timing or reference datasets."""
    groups = {name: [] for name in RESULT_CATEGORIES}
    with h5py.File(campaign_fpath, 'r', libver='latest') as hdf:
        for name in tqdm(_experiment_names(hdf), desc='Analyzed experiments'):
            groups[classify_result(_experiment_data(hdf, name, fields=('res',)))].append(name)
    _print_result_groups(groups)
    return groups


def _extract_data(name, entries, include_ubit):
    data = {'cycle': [], 'ubit': [], name: []}
    for cfg, perf in sorted(entries, key=lambda entry: entry[0]['cycle']):
        data['cycle'].append(cfg['cycle'])
        if include_ubit:
            data['ubit'].append(cfg['ubit'])
        data[name].append(float(perf[name]) * 1e-6)
    values = data[name]
    return data, min(values, default=0.0), max(values, default=0.0), (sum(values) / len(values) if values else 0.0)


def extract_data(name, entries):
    return _extract_data(name, entries, include_ubit=True)


def extract_data2(name, entries):
    return _extract_data(name, entries, include_ubit=False)


def get_dmr_as_dict(res):
    return {
        'tid': res[0], 'ibit': res[1], 'icc': res[2], 'scc': res[3],
    }


def get_dhash_as_dict(res):
    return {
        'match_exp_id': res[0], 'match_exp_cycle': res[1], 'sim_cycle': res[2],
    }


def get_campaign_cfg(campaign_fpath):
    env = hdf_types.get_empty_h5_env_attrs_dict()
    cr = hdf_types.get_empty_checkpoint_cfg_attrs_dict()
    with h5py.File(campaign_fpath, 'r', libver='latest') as hdf:
        print("reading configuration from", campaign_fpath)

        env = hdf_types.read_h5_group_attributes(hdf['env_config'], env)
        cr = hdf_types.read_h5_group_attributes(hdf['REF'], cr)
        print(env)
        print(cr)

    return env, cr


def classify_output(pDAT, h5, has_dif, pREF, workers=False, _seen=None):
    """Classify recorded outcomes using the first TLM result as the oracle.

    has_dif remains accepted for compatibility; paths do not select an oracle.
    """
    if _seen is None:
        _seen = set()
    # Follow matches iteratively: valid campaigns can exceed Python's recursion
    # limit, while corrupt cycles must terminate without losing other results.
    while True:
        if pDAT is None or 'res' not in pDAT or len(pDAT['res']) == 0:
            return 'o_help'
        identity = ((pDAT.file.filename, pDAT.name) if hasattr(pDAT, 'name')
                    else pDAT.get('_experiment_id', id(pDAT)))
        if identity in _seen:
            return 'o_invalid'
        _seen.add(identity)
        simtyp = classify_result(pDAT)
        res = get_res_as_dict(pDAT['res'][0])
        if simtyp in ['msk', 'injmask']:
            return 'o_msk'

        def classify_output_data():
            if 'tlm' not in pDAT or len(pDAT['tlm']) == 0 or pREF is None or pREF[0] is None or len(pREF[0]) == 0:
                return 'o_help'
            data = pDAT['tlm'][0][3]
            reference = pREF[0][0][3]
            return 'o_sdc' if int(data) != reference else 'o_plat'

        max_cycle_cnt = is_mask(res, 'RUNTIME_EXIT_MANAGER_MAX_CYCLE_COUNT')
        sys_except_terminate = is_mask(res, 'RUNTIME_EXIT_MANAGER_PROGRAM_COUNTER_DECODE')
        ebreak_terminate = is_mask(res, 'RUNTIME_EXIT_MANAGER_INSTRUCTION_DATA_DECODE')

        if max_cycle_cnt == True:
            return 'o_due'
        elif sys_except_terminate == True:
            return 'o_det'
        elif ebreak_terminate == True:
            return classify_output_data()
        elif simtyp in ['dif']:
            if 'dmr' not in pDAT or len(pDAT['dmr']) == 0:
                return 'o_help'
            dmr = get_dmr_as_dict(pDAT['dmr'][0])
            if workers == True:
                ref_pDAT = h5.get(f"exps/T_{dmr['tid']}/B_{dmr['ibit']}/C_{dmr['icc']}")
            else:
                ref_e_nmb = next((index for index, row in enumerate(h5.get('exps_cfgs', []))
                                 if tuple(row[field] for field in (1, 2, 3)) == (dmr['tid'], dmr['ibit'], dmr['icc'])), None)
                if ref_e_nmb is None:
                    return 'o_help'
                ref_pDAT = _experiment_data(h5, f'EX_{ref_e_nmb:03d}',
                                            prefer_consolidated=isinstance(pDAT, dict) and '_experiment_id' in pDAT)
            pDAT = ref_pDAT
        elif simtyp in ['dhash']:
            if 'dhash' not in pDAT or len(pDAT['dhash']) == 0:
                return 'o_help'
            dhash = get_dhash_as_dict(pDAT['dhash'][0])
            ref_e_nmb = dhash['match_exp_id']
            if(ref_e_nmb == 0xFFFFFFFFFFFFFFFF):
                return 'o_msk'
            if workers:
                return 'o_invalid'
            pDAT = _experiment_data(h5, f'EX_{ref_e_nmb:03d}',
                                    prefer_consolidated=isinstance(pDAT, dict) and '_experiment_id' in pDAT)
        elif simtyp == 'tlm':
            # The stop condition alone says nothing about application correctness.
            return classify_output_data()
        elif simtyp in ['iss'] and is_mask(res, 'RUNTIME_EXIT_MANAGER_ISS_SIGNALED_FINISHED'):
            return classify_output_data()
        else:
            return 'o_invalid'

def analyze_campaign_workers(campaign_fpath, out='./', parallel_n=1, do_classify_output=True):
    """Return timings and generic outcomes, preferring a consolidated snapshot."""
    campaign_fpath = str(campaign_fpath)
    logging.info('Starting Analyze Campaign [%s]', campaign_fpath)
    EOUT = []

    # Preserve category keys for consumers of existing analysis caches.
    analyzed_experiment_oc_ids = {category: [] for category in (
        'o_msk', 'o_sdc', 'o_help', 'o_sdc_det', 'o_sdc_undet', 'o_nosdc_det',
        'o_due', 'o_det', 'o_plat', 'o_lat', 'o_tim', 'o_invalid', 'o_unknown',
    )}

    perf_list = []
    cfg, cr_cfg = get_campaign_cfg(campaign_fpath)

    sumofbits = 0
    with h5py.File(campaign_fpath, 'r', libver='latest') as hdf:
        tbits = hdf['target_dictionary']
        for tbit in tbits:
            sumofbits += tbit['size']

        ref_res = get_res_as_dict(hdf['REF']['DAT']['res'][0])
        run_cycles = ref_res['final_cc']
        configurations = hdf['exps_cfgs'][:]
        nmb_exps = len(hdf['exps_cfgs'])
        pREF = (
            hdf['REF']['DAT']['tlm'][()] if 'tlm' in hdf['REF']['DAT'] else None,
            hdf['REF']['DAT']['mem_hash'][()] if 'mem_hash' in hdf['REF']['DAT'] else None
        )
        is_consolidated = hdf.get('RES/DRES') is not None

    elist = range(nmb_exps)

    def analyze_h5(h5_fpath, elist):
        data = []
        with tqdm(total=nmb_exps, desc="Analyzed Experiments", unit='exps', unit_scale=True, unit_divisor=1000, mininterval=0.1) as pbar:
            with h5py.File(h5_fpath, 'r', libver='latest') as hdf:
                for e_nmb in elist:
                    e = f"EX_{str(e_nmb).zfill(3)}"
                    E = _experiment_data(hdf, e, prefer_consolidated=is_consolidated,
                                         fields=('res', 'perf', 'tlm', 'dhash') if do_classify_output else ('res', 'perf'))
                    simtyp = classify_result(E)
                    _res = E['res'][0] if 'res' in E and len(E['res']) else None
                    _perf = E['perf'][0] if 'perf' in E and len(E['perf']) else None
                    if _res is None: dec_res = None
                    else: dec_res = get_res_as_dict(_res)
                    if _perf is None: dec_perf = None
                    else: dec_perf = get_perf_as_dict(_perf)
                    dec_oc = classify_output(E, hdf, False, pREF, workers=False) if do_classify_output else 'o_unknown'
                    target_id, bitoffset_id, cycle = (configurations[e_nmb][index] for index in (1, 2, 3))
                    if dec_oc == 'o_help':
                        print(f"help experiment[{e_nmb}]: tid: {target_id}, bid{bitoffset_id}, cc{cycle}")
                    data.append( ((target_id, bitoffset_id, cycle), (simtyp, dec_res, dec_perf, dec_oc)) )
                    pbar.update(1)
        return h5_fpath, data

    # pDAT links resolve live workers unless the study API has a snapshot.
    _, results = analyze_h5(campaign_fpath, elist)
    for enmb, ((target_id, bitoffset_id, cycle), (simtyp, result, perf, outcome)) in enumerate(results):
        analyzed_experiment_oc_ids[outcome].append((target_id, bitoffset_id, cycle, simtyp, enmb))
        if perf is not None:
            perf_list.append(({'cycle': cycle}, perf))
        EOUT.append(enmb)

    data, minimum, maximum, average = extract_data2(data_str , perf_list)
    print("total ESOLL[", nmb_exps, "] OUTLIST[", len(EOUT),"]")
    ESOLL = range(nmb_exps)
    EMISS = list(set(ESOLL) - set(EOUT))
    print("total EMISS[", len(EMISS), "]:", EMISS)

    N = cfg['number_of_experiments']
    D = run_cycles
    I = cr_cfg['checkpoint_reference_interval']
    label = f'N{N}_D{D}_I{I}'

    profile = _campaign_build_profile(campaign_fpath)
    if profile is not None:
        label = profile + '_' + label
    elif (campaign_fpath.find('/dyn/') >= 0) or (campaign_fpath.find('/rtl_crb_msk_dif_iss/') >= 0):
        label = 'rtl_crb_msk_dif_iss_' + label
    elif (campaign_fpath.find('/crrtl/') >= 0) or (campaign_fpath.find('/rtl_crb_xxx_xxx_xxx/') >= 0):
        label = 'rtl_crb_xxx_xxx_xxx' + label
    elif (campaign_fpath.find('/dyn_diff/') >= 0) or (campaign_fpath.find('/rtl_crb_msk_dif_xxx/') >= 0):
        label = 'rtl_crb_msk_dif_xxx' + label
    elif (campaign_fpath.find('/rtl_crb_msk_xxx_iss/') >= 0):
        label = 'rtl_crb_msk_xxx_iss' + label
    else:
        label = 'rtl_' + label

    return label, cfg, cr_cfg, data, minimum, maximum, average, run_cycles, sumofbits, analyzed_experiment_oc_ids

def analyze_campaign(campaign_fpath, out='./', parallel_n=1):
    """Return campaign timings and print every experiment's completion category."""
    campaign_fpath = str(campaign_fpath)
    logging.info('Starting Analyze Campaign [%s]', campaign_fpath)
    cfg, cr_cfg = get_campaign_cfg(campaign_fpath)
    groups = {name: [] for name in RESULT_CATEGORIES}
    timings = []
    with h5py.File(campaign_fpath, 'r', libver='latest') as hdf:
        sumofbits = sum(int(bit['size']) for bit in hdf['target_dictionary'])
        run_cycles = get_res_as_dict(hdf['REF']['DAT']['res'][0])['final_cc']
        configurations = hdf['exps_cfgs']
        for name in tqdm(_experiment_names(hdf), desc='Analyzed experiments'):
            data = _experiment_data(hdf, name, fields=('res', 'perf'))
            groups[classify_result(data)].append(name)
            if 'perf' in data and len(data['perf']):
                timings.append((get_cfgs_as_dict(configurations[int(name[3:])]),
                                get_perf_as_dict(data['perf'][0])))
    _print_result_groups(groups)
    data, minimum, maximum, average = extract_data(data_str, timings)
    label = f"N{cfg['number_of_experiments']}_D{run_cycles}_I{cr_cfg['checkpoint_reference_interval']}"
    mode = _campaign_build_profile(campaign_fpath) or next(
        (label for path, label in [('/dyn/', 'dyn'), ('/crrtl/', 'crrtl'),
                                  ('/dyn_diff/', 'diff')] if path in campaign_fpath), 'rtl')
    return f'{mode}_{label}', cfg, cr_cfg, data, minimum, maximum, average, run_cycles, sumofbits


def plot_campaign(campaign_fpath, out='./', log_level='INFO'):
    """Plot simulation times from CAMPAIGN_FPATH (join with ;, | or @)."""
    import matplotlib.pyplot as plt
    from cycler import cycler

    logging.getLogger().setLevel(log_level.upper())
    click.echo(campaign_fpath)

    supersets = campaign_fpath.split('@')
    print("supersets:", supersets)

    set_min = {}
    set_max = {}
    res = {}
    n_bins = {}

    for sset in supersets:
        set_min[sset] = 0xFFFFFFFFFFFFFFFF
        set_max[sset] = 0
        n_bins[sset] = 150
        res[sset] = {}
        sets = sset.split('|')
        print (sets)
        for set in sets:
            fpaths = set.split(';')
            res[sset][set] = {}
            with ThreadPoolExecutor(max_workers=1) as executor:
                futures = [executor.submit(analyze_campaign, fpath, out) for fpath in fpaths]

                print("Executing total", len(futures), "get config jobs")

                for idx, future in enumerate(concurrent.futures.as_completed(futures)):
                    label, cfg, cr_cfg, data, minimum, maximum, average, run_cycles, sumofbits = future.result()
                    key = label
                    suffix = 2
                    while key in res[sset][set]:
                        key = f'{label} ({suffix})'
                        suffix += 1
                    res[sset][set][key] = {'cfg': cfg, 'cr_cfg': cr_cfg, 'data': data, 'min': minimum, 'max': maximum, 'avg': average, 'run_cycles': run_cycles, 'sumofbits': sumofbits}

            for rkey in res[sset][set]:
                if not res[sset][set][rkey]['data'][data_str]:
                    continue
                _m_ = res[sset][set][rkey]['min']
                _M_ = res[sset][set][rkey]['max']
                if _m_ < set_min[sset]: set_min[sset] = _m_
                if _M_ > set_max[sset]: set_max[sset] = _M_
                print("has data for:", rkey)

    hist_func = {}
    edges = {}
    for sset in supersets:
        if not any(result['data'][data_str] for group in res[sset].values() for result in group.values()):
            raise click.ClickException(f'No timing samples in {sset}')
        lower, upper = set_min[sset], set_max[sset]
        if lower == upper:
            padding = max(abs(lower) * 0.01, 1e-6)
            lower, upper = lower - padding, upper + padding
        edges[sset] = np.linspace(lower, upper, n_bins[sset], endpoint=True)
        hist_func[sset] = partial(np.histogram, density=True, bins=edges[sset])

    max_len_sets = 0
    for sset in supersets:
        sets = sset.split('|')
        if len(sets) > max_len_sets:
            max_len_sets = len(sets)

    print("Plot Rows:", max_len_sets)
    print("Plot Cols:", len(supersets))
    fig, axs = plt.subplots(max_len_sets, len(supersets), figsize=(9, 4.5), tight_layout=True)

    for ssi in range(len(supersets)):
        sset = supersets[ssi]
        sets = sset.split('|')
        for i in range(len(sets)):
            set = sets[i]

            stack_data = []

            for rkey in res[sset][set]:
                stack_data.append(res[sset][set][rkey]['data'][data_str])

            curve_count = len(res[sset][set])
            colors = plt.rcParams['axes.prop_cycle'].by_key()['color']
            hatches = ['', '/', '*', '+', '|', '.', 'o', 'x']
            color_cycle = cycler(facecolor=[colors[index % len(colors)] for index in range(curve_count)])
            label_cycle = cycler(label=[f'set {rkey}' for rkey in res[sset][set]])
            hatch_cycle = cycler(hatch=[hatches[index % len(hatches)] for index in range(curve_count)])
            if len(supersets) == 1:
                if max_len_sets == 1:
                    arts = stack_hist(axs, stack_data, color_cycle + label_cycle + hatch_cycle,
                                      hist_func=hist_func[sset])
                else:
                    arts = stack_hist(axs[i], stack_data, color_cycle + label_cycle + hatch_cycle,
                                      hist_func=hist_func[sset])
            else:
                if max_len_sets == 1:
                    arts = stack_hist(axs[ssi], stack_data, color_cycle + label_cycle + hatch_cycle,
                                      hist_func=hist_func[sset])
                else:
                    arts = stack_hist(axs[i][ssi], stack_data, color_cycle + label_cycle + hatch_cycle,
                                      hist_func=hist_func[sset])

            r = 0
            alternate = 0.025
            for rkey in res[sset][set]:
                if not res[sset][set][rkey]['data'][data_str]:
                    r += 1
                    continue
                alternate *= -1
                c = None
                for j, c_ in zip(range(len(res[sset][set])), cycler(color_cycle)):
                    c = c_
                    if j == r: break

                def label_average(ax, alternate):
                    average = res[sset][set][rkey]['avg']
                    rate = res[sset][set][rkey]['run_cycles'] / average / 1000 if average else 0
                    text = 'avg: %.2fs %.0f [kCPS]' % (average, rate)
                    ax.axvline(x=res[sset][set][rkey]['avg'], color=c['facecolor'])
                    xmin, xmax = ax.get_xlim()
                    ax.text(((res[sset][set][rkey]['avg'] - xmin)/(xmax - xmin) + alternate),
                        0.99, text, transform=ax.transAxes, fontsize='medium',
                        verticalalignment='top',
                        fontfamily='serif',
                        rotation=90,
                        bbox=dict(facecolor=c['facecolor'], edgecolor='none', pad=2.0))

                def label_population_density(ax):
                    import matplotlib.transforms as mtransforms
                    trans = mtransforms.ScaledTranslation(10/72, -5/72, fig.dpi_scale_trans)
                    population = res[sset][set][rkey]['run_cycles'] * res[sset][set][rkey]['sumofbits']
                    density = res[sset][set][rkey]['cfg']['number_of_experiments'] * 1000000 / population if population else 0
                    text = 'Pop. density:\n%.1f[ppm]' % density
                    ax.text(0.0, 1.0, text, transform=ax.transAxes + trans, fontsize='medium', verticalalignment='top', fontfamily='serif', bbox=dict(facecolor='0.7', edgecolor='none', pad=3.0))

                if len(supersets) == 1:
                    if max_len_sets == 1:
                        label_average(axs, alternate)
                        label_population_density(axs)
                    else:
                        label_average(axs[i], alternate)
                        label_population_density(axs[i])
                else:
                    if max_len_sets == 1:
                        label_average(axs[ssi], alternate)
                        label_population_density(axs[ssi])
                    else:
                        label_average(axs[i][ssi], alternate)
                        label_population_density(axs[i][ssi])

                r+=1

    axes = np.asarray(axs, dtype=object).reshape(max_len_sets, len(supersets))
    for column, sset in enumerate(supersets):
        row_count = len(sset.split('|'))
        for row in range(row_count):
            axes[row, column].set_ylabel('density [1/N]')
        axes[row_count - 1, column].set_xlabel('experiment sim. time [s]')
        for row in range(row_count, max_len_sets):
            axes[row, column].set_visible(False)

    plt.savefig(Path(out) / "hist.png")
    plt.show()
    plt.close(fig)

def analyze_missing(res, supersets, n_workers=12):
    print("supersets:", supersets)
    set_min = {}
    set_max = {}
    n_bins = {}
    for sset in supersets:
        set_min[sset] = 0xFFFFFFFFFFFFFFFF
        set_max[sset] = 0
        n_bins[sset] = 150
        if sset not in res: res[sset] = {}
        for set in supersets[sset]:
            print(set)
            fpaths = supersets[sset][set]
            print(fpaths)
            if set not in res[sset]: res[sset][set] = {}

            for fpath in fpaths:
                if fpath not in res[sset][set]:
                    label, cfg, cr_cfg, data, minimum, maximum, average, run_cycles, sumofbits, analyzed_experiment_oc_ids, = analyze_campaign_workers(fpath, parallel_n=n_workers)
                    res[sset][set][fpath] = { 'cfg': cfg,
                                              'cr_cfg': cr_cfg,
                                              'data': data,
                                              'min': minimum,
                                              'max': maximum,
                                              'avg': average,
                                              'run_cycles': run_cycles,
                                              'sumofbits': sumofbits,
                                              'exp_oc': analyzed_experiment_oc_ids }

            for rkey in res[sset][set]:
                _m_ = res[sset][set][rkey]['min']
                _M_ = res[sset][set][rkey]['max']
                if _m_ < set_min[sset]: set_min[sset] = _m_
                if _M_ > set_max[sset]: set_max[sset] = _M_
                print("has data for:", rkey)

    return res, set_min, set_max, n_bins

class NpEncoder(json.JSONEncoder):
    """Serialize NumPy scalars and arrays in campaign analysis caches."""

    def default(self, obj):
        if isinstance(obj, np.bool_):
            return bool(obj)
        if isinstance(obj, np.integer):
            return int(obj)
        if isinstance(obj, np.floating):
            return float(obj)
        if isinstance(obj, np.ndarray):
            return obj.tolist()
        return super().default(obj)


def run_json(out_json_file, campaign_root, in_json_file=None, n_workers=4):
    """Cache campaigns discovered under BENCHMARK/**/MODE/campaign.hdf5.

    The first directory below campaign_root names the benchmark; the directory
    containing campaign.hdf5 names the mode. Any intervening directories are
    allowed. For other layouts, pass an explicit mapping to analyze_missing.
    """
    campaign_root = Path(campaign_root)
    if not campaign_root.is_dir():
        raise NotADirectoryError(campaign_root)
    if in_json_file is not None and Path(in_json_file).resolve() == Path(out_json_file).resolve():
        raise ValueError("Input and output JSON paths must be different")

    res = {}
    if in_json_file is not None:
        with open(in_json_file, 'r') as f:
            res = json.load(f)

    supersets = {}
    for path in sorted(campaign_root.rglob('campaign.hdf5')):
        parts = path.relative_to(campaign_root).parts
        if len(parts) < 3 or not path.is_file():
            continue
        benchmark, mode = parts[0], parts[-2]
        supersets.setdefault(mode, {}).setdefault(benchmark, []).append(str(path))

    result = analyze_missing(res, supersets, n_workers=n_workers)
    with open(out_json_file, 'w') as f:
        json.dump(result[0], f, cls=NpEncoder)
    return result


@click.command()
@click.argument('campaign_fpath')
@click.option('--plot', is_flag=True, help='Plot timing histograms; combine files with ;, | or @.')
@click.option('--out', '-o', default='./', type=click.Path(exists=True, file_okay=False), metavar='OUTPUT_DIR')
@click.option('--log-level', '-log', default='INFO', metavar='LOGLEVEL')
def run(campaign_fpath, plot, out, log_level):
    """Summarize results in CAMPAIGN_FPATH without changing the database."""
    logging.basicConfig(level=log_level.upper(), format='%(asctime)s: %(message)s')
    if plot:
        plot_campaign(campaign_fpath, out, log_level)
    else:
        path = click.Path(exists=True, dir_okay=False).convert(campaign_fpath, None, None)
        summarize_campaign(path)


if __name__ == "__main__":
    run()
