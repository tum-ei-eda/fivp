import sys
import os
from pathlib import Path

def get_td(fivp_tools_path, is_structual=False):
    from pathlib import Path
    sys.path.append(str(fivp_tools_path))
    import td_module

    print ("FIVP-TOOLS Module Path:", fivp_tools_path)

    targets = list(td_module.get_targets())
    bits = 0

    for t in targets:
        if td_module.is_target_injectable(t) == True:
            target_bits = td_module.get_target_map()[t]
            bits += target_bits

    return bits

# ubid -> target_name and the offset bit in this target.

# name bits ubid
# "t1", 1 [0]
# "t2", 4 [1,2,3,4]
# "t3", 1 [5]
#print("Threading away.. to cache configs for total bits: ", bits)
def get_target_ubit_config(ubit, target_ubit_map=dict()):
    return target_ubit_map[ubit]

def get_target_ubit_map(fivp_tools_path):
    bits = get_td(fivp_tools_path)
    from pathlib import Path
    sys.path.append(str(fivp_tools_path))
    import td_module
    import concurrent
    from concurrent.futures import ThreadPoolExecutor
    target_ubit_map = dict()

    num_cpus = os.cpu_count()

    with ThreadPoolExecutor(max_workers=num_cpus) as executor:
        def get_target_config(ubit):
            #print("Get Config ubit", str(ubit))
            targets = list(td_module.get_targets())
            target_map = td_module.get_target_map()
            sumbit = 0

            faulty_target = ""
            faulty_target_bitoffset = 0

            id = 0
            for t in targets:
                target_bits = target_map[t]
                if (ubit <= (sumbit + target_bits - 1)):
                    faulty_target = t
                    faulty_target_bitoffset = ubit-sumbit
                    break
                id+=1

                sumbit += target_bits

            return ubit, id, faulty_target, faulty_target_bitoffset

        print("Hosting total", num_cpus, "workers")

        futures = [executor.submit(get_target_config, ubit) for ubit in range(bits)]

        print("Executing total", len(futures), "get config jobs")

        for idx, future in enumerate(concurrent.futures.as_completed(futures, timeout=30.0)):
            ubit, id, faulty_target, faulty_target_bitoffset = future.result()
            target_ubit_map[ubit] = (id, faulty_target, faulty_target_bitoffset)

    return target_ubit_map

def get_target_id_map(fivp_tools_path):
    from pathlib import Path
    sys.path.append(str(fivp_tools_path))
    import td_module

    target_id_map = []

    targets = list(td_module.get_targets())
    bits = 0

    id = 0
    for t in targets:
        target_bits = td_module.get_target_map()[t]
        target_id_map.append({'id': id, 'name': t, 'size': target_bits, 'ubit_start': bits, 'ubit_end': bits+target_bits-1})
        bits += target_bits
        id+=1

    return target_id_map

"""
def get_target_id_map(ubit_map):
    target_id_map = []
    ubit = 0
    id = 0
    previous = None
    print(ubit_map)
    for (name, bit_offset) in ubit_map:
        if name != prv_name:
            target_id_map.append({'id': id, 'name': name, 'size': -1, 'ubit_start': ubit, 'ubit_end': -1})
            target_id_map[id-1]['size'] = prv_bit_offset+1
            target_id_map[id-1]['ubit_end'] = ubit-1
            id+=1

        prv_name = name
        prv_bit_offset = bit_offset
        ubit+=1

    target_id_map[id-1]['size'] = prv_bit_offset+1
    target_id_map[id-1]['ubit_end'] = ubit-1

    return target_id_map
"""
