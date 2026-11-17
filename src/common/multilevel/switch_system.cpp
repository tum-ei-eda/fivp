// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file switch_system.cpp
/// @date 2023-04-12
////////////////////////////////////////////////////////////////////////////////////////////////////

#include "multilevel/switch_system.hpp"
#include "multilevel/cpu_mux_behavior.hpp"
#include "multilevel/fault_injector.hpp"
#include <systemc>
#include "fivpcore.hpp"

#include "etiss/jit/ReturnCode.h"
#include "etiss/CPUCore.h"
#include "etiss/Instruction.h"

#include <boost/regex.hpp>
#include <boost/iostreams/stream.hpp>
#include <boost/iostreams/device/file_descriptor.hpp>
#include <iostream>
#include <fstream>

#include <stdio.h>
#include <stdlib.h>
#include <filesystem>
namespace fivp
{

int SwitchSystemAddressCallback::parse_sro(std::string const &sro_fpath, unsigned long fault_pc,
                                           unsigned long long fault_pc_occurence, unsigned int warmup_penalty)
{
    if (sro_fpath.find(".csv") != std::string::npos)
    {
        return parse_sro_csv(sro_fpath, fault_pc, fault_pc_occurence, warmup_penalty);
    }
    else // assume it's binary format
    {
        return parse_sro_bin(sro_fpath, fault_pc, fault_pc_occurence, warmup_penalty);
    }
}

int SwitchSystemAddressCallback::parse_sro_csv(std::string const &sro_fpath, unsigned long long fault_uid,
                                               unsigned int warmup_penalty)
{
    const auto STREAM_MAX = std::numeric_limits<std::streamsize>::max();
    const boost::regex fieldsregx(",(?=(?:[^\"]*\"[^\"]*\")*(?![^\"]*\"))");
    std::ifstream infile;

    auto parse_for_uid = [&](unsigned long long uid, uid_entry_t &uid_obj) -> int
    {
        // get fault injeciton uid
        infile.open(sro_fpath);
        if (!infile.is_open())
        {
            util::logging::LOG_ERROR(
                "SwitchSystemAddressCallback::parse_sro() could not open Switch Reference Object (SRO) file [",
                sro_fpath, "]!");
            return -1;
        }

        for (int i = 0; i < uid + 1; ++i)
            infile.ignore(STREAM_MAX, '\n');

        std::string csv_line;
        std::getline(infile, csv_line);
        infile.close();

        std::vector<std::string> v;
        boost::sregex_token_iterator ti(csv_line.begin(), csv_line.end(), fieldsregx, -1);
        boost::sregex_token_iterator end2; // empty constr. constructs an end of sequence iterator.

        while (ti != end2)
        {
            std::string token = ti->str();
            ++ti;
            v.push_back(token);
        }
        if (csv_line.back() == ',')
        {
            // last character was a separator
            v.push_back("");
        }

        uid_obj = uid_entry_t::_from_str_vector(v);

        return 0;
    };

    if (parse_for_uid(fault_uid, fault_uid_) != 0)
    {
        return -2;
    }
    std::cout << ">> New Fault Unique Identifier from SRO: " << fault_uid_ << std::endl;

    int word_align_penalty = 0;
    do
    {
        unsigned long long switch_uid = (fault_uid <= (warmup_penalty + word_align_penalty))
                                            ? 0
                                            : fault_uid - (warmup_penalty + word_align_penalty);

        if (parse_for_uid(switch_uid, switch_uid_) != 0)
        {
            return -2;
        }
        ++word_align_penalty; // increment penalty to look one uid before minimal switch to find a word aligned
                              // position.

    } while (switch_uid_.pc_ & 0x3); /* most cpus can only boot from a word (4-byte) aligned address */

    addCallbackAddress(switch_uid_.pc_);
    occurence_ = switch_uid_.occurence_;
    std::cout << ">> New Switch Configuration: " << switch_uid_ << std::endl;

    auto uid_it = switch_uid_.uid_;

    infile.open(sro_fpath);
    if (!infile.is_open())
    {
        util::logging::LOG_ERROR(
            "SwitchSystemAddressCallback::parse_sro() could not open Switch Reference Object (SRO) file [", sro_fpath,
            "]!");
        return -1;
    }

    for (int i = 0; i < uid_it + 1; ++i)
        infile.ignore(STREAM_MAX, '\n');

    fault_uid_.occurence_ = 0; // reset, because we need to count relative from the switch reference to give the RTL
                               // fault injection a correct count
    while (uid_it != fault_uid_.uid_)
    {
        std::string csv_line;
        std::getline(infile, csv_line);

        std::vector<std::string> v;
        boost::sregex_token_iterator ti(csv_line.begin(), csv_line.end(), fieldsregx, -1);
        boost::sregex_token_iterator end2; // empty constr. constructs an end of sequence iterator.

        while (ti != end2)
        {
            std::string token = ti->str();
            ++ti;
            v.push_back(token);
        }
        if (csv_line.back() == ',')
        {
            // last character was a separator
            v.push_back("");
        }
        auto uid_obj = uid_entry_t::_from_str_vector(v);
        uid_it = uid_obj.uid_;
        if (uid_obj.pc_ == fault_uid_.pc_)
        {
            ++fault_uid_.occurence_;
        }
    }
    infile.close();

    std::cout << ">> New Fault's PC will be visited [" << fault_uid_.occurence_ << "] time(s) before injection."
              << std::endl;

    return 0;
}

int SwitchSystemAddressCallback::parse_sro_csv(std::string const &sro_fpath, unsigned long fault_pc,
                                               unsigned long long fault_pc_occurence, unsigned int warmup_penalty)
{
    std::string regex_str = R"([[:digit:]]*,)";
    regex_str += std::to_string(fault_pc);
    regex_str += ",";
    regex_str += std::to_string(fault_pc_occurence);
    regex_str += R"(,[[:digit:]]*,[[:digit:]]*)"; // should look like this
                                                  // "[[:digit:]]*,<pc>,<occurence>,[[:digit:]]*,[[:digit:]]*"

    const boost::regex fieldsregx(regex_str.c_str());
    const auto STREAM_MAX = std::numeric_limits<std::streamsize>::max();
    std::ifstream infile;
    infile.open(sro_fpath);
    std::stringstream x;
    x << infile.rdbuf();
    auto x_ = x.str();
    infile.close();

    std::vector<std::string> v;
    boost::sregex_token_iterator ti(x_.begin(), x_.end(), fieldsregx, 0);
    boost::sregex_token_iterator end2; // empty constr. constructs an end of sequence iterator.
    while (ti != end2)
    {
        std::string token = ti->str();
        ++ti;
        v.push_back(token);
    }
    if (v.size() != 1)
    {
        util::logging::LOG_ERROR("SwitchSystemAddressCallback::parse_sro() found more than one or none [",
                                 std::to_string(v.size()), "] matching UID in Switch Reference [", sro_fpath, "]!");
        return 1;
    }
    else
    {
        std::vector<std::string> csv;
        const boost::regex fieldsregx(",(?=(?:[^\"]*\"[^\"]*\")*(?![^\"]*\"))");
        boost::sregex_token_iterator end2; // empty constr. constructs an end of sequence iterator.
        boost::sregex_token_iterator ti(v[0].begin(), v[0].end(), fieldsregx, -1);
        while (ti != end2)
        {
            std::string token = ti->str();
            ++ti;
            csv.push_back(token);
        }
        if (v[0].back() == ',')
        {
            // last character was a separator
            v.push_back("");
        }

        uid_entry_t temp_fault_uid = uid_entry_t::_from_str_vector(csv);

        if (auto ret = parse_sro_csv(sro_fpath, temp_fault_uid.uid_, warmup_penalty))
        {
            return ret;
        }
        fault_uid_ = temp_fault_uid; // restore real fault uid
        fault_uid_.occurence_ = 0;   // reset, we need to count relative occurences since switch.

        infile.open(sro_fpath);
        if (!infile.is_open())
        {
            util::logging::LOG_ERROR(
                "SwitchSystemAddressCallback::parse_sro() could not open Switch Reference Object (SRO) file[",
                sro_fpath, "]!");
            return -1;
        }
        for (int i = 0; i < switch_uid_.uid_ + 1; ++i)
            infile.ignore(STREAM_MAX, '\n');

        std::string csv_line;
        while (std::getline(infile, csv_line))
        {
            std::vector<std::string> v;
            boost::sregex_token_iterator ti(csv_line.begin(), csv_line.end(), fieldsregx, -1);
            boost::sregex_token_iterator end2; // empty constr. constructs an end of sequence iterator.

            while (ti != end2)
            {
                std::string token = ti->str();
                ++ti;
                v.push_back(token);
            }
            if (csv_line.back() == ',')
            {
                // last character was a separator
                v.push_back("");
            }

            uid_entry_t temp = uid_entry_t::_from_str_vector(v);

            if (temp.pc_ == fault_uid_.pc_)
            {
                ++fault_uid_.occurence_;
            }
            if (temp.uid_ == fault_uid_.uid_)
            {
                break;
            }
        }
        infile.close();
        std::cout << "SwitchSystemAddressCallback::parse_sro(): New corrected fault injection uid: " << fault_uid_
                  << std::endl;

        return 0;
    }
    return -1;
}

int SwitchSystemAddressCallback::parse_binSRO_forUID(std::string const &sro_fpath, unsigned long long fault_uid,
                                                     uid_entry_t &out)
{
    std::ifstream infile;

    bool found = false;
    uid_data_t temp;

    infile.open(sro_fpath, ios::binary);
    if (!infile.is_open())
    {
        util::logging::LOG_ERROR(
            "SwitchSystemAddressCallback::parse_sro() could not open Switch Reference Object (SRO) file[", sro_fpath,
            "]!");
        return -1;
    }

    while (infile.read((char *)&temp, sizeof(uid_entry_t)))
    {
        if (temp.uid_ == fault_uid)
        {
            found = true;
            break;
        }
    }
    infile.close();
    if (!found)
    {
        util::logging::LOG_ERROR("SwitchSystemAddressCallback::parse_sro() could not find unique ID (UID)[",
                                 std::to_string(fault_uid), "] in Switch Reference Object (SRO) file[", sro_fpath,
                                 "]!");
        return -1;
    }
    out = temp;

    return 0;
}

int SwitchSystemAddressCallback::parse_sro_bin(std::string const &sro_fpath, unsigned long fault_pc,
                                               unsigned long long fault_pc_occurence, unsigned int warmup_penalty)
{
    std::ifstream infile;

    bool found = false;
    uid_data_t temp;

    infile.open(sro_fpath, ios::binary);
    if (!infile.is_open())
    {
        util::logging::LOG_ERROR(
            "SwitchSystemAddressCallback::parse_sro() could not open Switch Reference Object (SRO) file[", sro_fpath,
            "]!");
        return -1;
    }
    while (infile.read((char *)&temp, sizeof(uid_data_t)))
    {
        if (temp.pc_ == fault_pc && temp.occurence_ == fault_pc_occurence)
        {
            found = true;
            break;
        }
    }
    infile.close();
    if (!found)
    {
        util::logging::LOG_ERROR("SwitchSystemAddressCallback::parse_sro() could not find unique ID (UID) in Switch "
                                 "Reference Object (SRO) file[",
                                 sro_fpath, "] corresponding to PC[", TO_HEXSTR_0x64(fault_pc), "] and CNT[",
                                 std::to_string(fault_pc_occurence), "]!");
        return -1;
    }
    fault_uid_ = temp;
    util::logging::LOG_INFO("SwitchSystemAddressCallback::parse_sro(): New fault injection UID[",
                            TO_HEXSTR_0x64(fault_pc), "]");

    int word_align_penalty = 0;
    do
    {

        unsigned long long switch_uid = (fault_uid_.uid_ <= (warmup_penalty + word_align_penalty))
                                            ? 0
                                            : fault_uid_.uid_ - (warmup_penalty + word_align_penalty);

        if (parse_binSRO_forUID(sro_fpath, switch_uid, switch_uid_))
        {
            return -2;
        }

        ++word_align_penalty; // increment penalty to look one uid before minimal switch to find a word aligned
                              // position.

    } while (switch_uid_.pc_ & 0x3); /* most cpus can only boot from a word (4-byte) aligned address */

    util::logging::LOG_DEBUG("SwitchSystemAddressCallback::parse_sro(): New fault injection UID[", switch_uid_._self(),
                             "]");

    addCallbackAddress(switch_uid_.pc_);
    occurence_ = switch_uid_.occurence_;

    fault_uid_.occurence_ = 0; // reset, we need to count relative occurences since switch.

    infile.open(sro_fpath, ios::binary);
    if (!infile.is_open())
    {
        util::logging::LOG_ERROR("SwitchSystemAddressCallback::parse_sro() could not find unique ID (UID) in Switch "
                                 "ReferenceObject (SRO) file[",
                                 sro_fpath, "] corresponding to PC[", TO_HEXSTR_0x64(fault_pc), "and CNT[",
                                 std::to_string(fault_pc_occurence), "]!");
        return -1;
    }
    else
    {
        while (infile.read((char *)&temp, sizeof(uid_data_t)))
        {
            if (temp.uid_ >= switch_uid_.uid_)
            {
                fault_uid_.occurence_ += temp.pc_ == fault_uid_.pc_ ? 1 : 0;
            }
            if (temp.uid_ == fault_uid_.uid_)
            {
                break;
            }
        }
    }
    infile.close();
    util::logging::LOG_INFO("SwitchSystemAddressCallback::parse_sro(): Switch-down UID[", switch_uid_._self(), "]");
    util::logging::LOG_INFO("SwitchSystemAddressCallback::parse_sro(): New corrected fault injection UID[",
                            fault_uid_._self(), "]");
    return 0;
}

int SwitchSystemAddressCallback::retrieve_checkpoint_id(std::filesystem::path cro_dirpath,
                                                        long long &checkpoint_id) const
{
    bool cros_ok = true;

    if (checkpoint_id < 0) // find checkpoint_id it from existing checkpoint subdirectories in cro_dirpath
    {
        // auto& cro_dir_ids = fivpcore.get_legal_cro_ids(); // would be nicer, but we need a fivpcore here
        std::list<long long> cro_dir_ids;
        for (auto const &dir_entry : std::filesystem::directory_iterator{ cro_dirpath })
        {
            auto checkpoint_id_str = dir_entry.path().filename().string();
            long long id = -1;
            try
            {
                id = boost::lexical_cast<long long>(checkpoint_id_str);
            }
            catch (boost::bad_lexical_cast &e)
            {
                util::logging::LOG_WARNING(
                    "SwitchSystemAddressCallback::retrieve_checkpoint_id() Checkpoint Reference Object (CRO) "
                    "id iterator [",
                    dir_entry.path().string(), "] not a checkpoint directory! Will be ignored.");
                continue;
            }
            cro_dir_ids.emplace_back(id);
        }

        for (auto const &id : cro_dir_ids)
        {
            if ((id < fault_uid_.uid_) &&
                (checkpoint_id < id)) // find an ID that is smaller than the fault UID but as close as possible to it
            {
                checkpoint_id = id;
            }
        }
        if (checkpoint_id < 0)
        {
            std::stringstream ss;
            // for (auto const &[id , dir_path] : cro_dir_ids)
            for (auto const &id : cro_dir_ids)
            {
                ss << " * " << id << std::endl;
            }
            util::logging::LOG_WARNING(
                "SwitchSystemAddressCallback::retrieve_checkpoint_id() could not retrieve a checkpoint for Fault UID [",
                std::to_string(fault_uid_.uid_), "]. Available checkpoints IDs are: \n\t", ss.str());
            checkpoint_id = 0;
            cros_ok &= false;
        }
        cro_dirpath = cro_dirpath / std::to_string(checkpoint_id).c_str();
    }
    // Check if given or found checkpoint ID via specific ID subdirectory as cro path. Just make sure the checkpoint is
    // earlier than the fault
    if (checkpoint_id >= fault_uid_.uid_)
    {
        util::logging::LOG_ERROR("SwitchSystemAddressCallback::retrieve_checkpoint_id() Fault UID [",
                                 std::to_string(fault_uid_.uid_), "] is earlier or the same as the checkpoint ID [",
                                 std::to_string(checkpoint_id), "]!");
        return -7;
    }

    std::vector<std::string> cros = { "referenceRTL_cpu.bin", "referenceRTL_if.bin", "memory.bin" };
    for (auto const &it : cros)
    {
        auto file_path = cro_dirpath / it.c_str();
        if (!std::filesystem::exists(file_path.string().c_str()))
        {
            util::logging::LOG_WARNING("SwitchSystemAddressCallback::retrieve_checkpoint_id() could not open "
                                       "Checkpoint Reference Object (CRO) file[",
                                       file_path.string(), "]!");
            cros_ok &= false;
            break;
        }
        else
        {
            util::logging::LOG_INFO(
                "SwitchSystemAddressCallback::retrieve_checkpoint_id() found Checkpoint Reference Object (CRO) file[",
                file_path.string(), "]!");
        }
    }
    if (!cros_ok)
    {
        util::logging::LOG_INFO(
            "SwitchSystemAddressCallback::retrieve_checkpoint_id() could not find usable Checkpoint Reference "
            "Object (CRO) files in --cro <path> [",
            cro_dirpath.string(), "].\n-> Falling back to non CRO boot from 0-cycle.");
        checkpoint_id = 0;
    }
    return 0;
}

int SwitchSystemAddressCallback::parse_cro_bin(std::string const &cro_fpath, unsigned long fault_pc,
                                               unsigned long long fault_pc_occurence, uint64_t boot_address)
{
    // first check whether this is an absolute path to a checkpoint id in the form of: "<cro_fpath>/{*.bin}" or to a
    // checkpoint collection in the form of "<cro_fpath>/<checkpoint_id>/{*.bin}"

    std::ifstream infile;
    // retrieve the checkpoint ID from the directory name
    std::filesystem::path cro_dirpath{ cro_fpath.c_str() };
    // auto pc_bin_fpath = cro_fpath + std::string("/pc.bin");
    auto pc_bin_fpath = cro_dirpath / "pc.bin";
    long long checkpoint_id = -1; // init with invalid value

    fault_uid_.occurence_ = fault_pc_occurence; // reset, then count occurence by read pc.bin file
    fault_uid_.pc_ = fault_pc;

    if (!std::filesystem::exists(pc_bin_fpath)) // pc.bin does not exist so let's assume we are given a specific
    // set of CRO try to find it in the parent directory
    {
        pc_bin_fpath = pc_bin_fpath.parent_path().parent_path() / "pc.bin"; // := <cro_fpath>/../pc.bin
        if (!std::filesystem::exists(pc_bin_fpath))
        {
            util::logging::LOG_ERROR(
                "SwitchSystemAddressCallback::parse_cro_bin() could not find a Program Counter Reference Object "
                "[pc.bin] in [",
                pc_bin_fpath.string(), "]!");
            return -1;
        }

        auto checkpoint_id_str = cro_dirpath.filename().string();
        try
        {
            checkpoint_id = boost::lexical_cast<unsigned long>(checkpoint_id_str);
        }
        catch (boost::bad_lexical_cast &e)
        {
            util::logging::LOG_ERROR(
                "SwitchSystemAddressCallback::parse_cro_bin() could not retrieve checkpoint id from "
                "Checkpoint Reference Object (CRO) path [pc.bin] in [",
                cro_fpath, "]!");
            return -2;
        }
    }

    // Retrieve Fault's UID from pc.bin
    infile.open(pc_bin_fpath.c_str(), ios::binary | ios::in); // open the pc.bin file
    if (!infile.is_open())
    {
        util::logging::LOG_ERROR(
            "SwitchSystemAddressCallback::parse_cro_bin() could not open Program Counter Reference Object [", cro_fpath,
            "]!");
        return -3;
    }
    else
    {
        // Find the Fault UID in the Program Counter Checkpoint Reference Object
        long long occ = 0;
        uid_data_t temp;
        while (infile.read((char *)&temp, sizeof(uid_data_t)))
        {
            bool occured = (temp.pc_ == fault_uid_.pc_) ? 1 : 0;
            occ += occured;
            if (occ >= fault_pc_occurence)
            {
                fault_uid_ = temp;
                util::logging::LOG_INFO("SwitchSystemAddressCallback::parse_cro_bin() retrieved Fault UID [",
                                        std::to_string(fault_uid_.uid_), "] from PC [", TO_HEXSTR_0x64(fault_uid_.pc_),
                                        "] and CNT [", std::to_string(fault_uid_.occurence_), "]!");
                break;
            }
        }
    }
    infile.close();

    // udpate checkpoint id based on
    if (auto ret = retrieve_checkpoint_id(cro_dirpath, checkpoint_id))
    {
        return ret; //!= 0 return type indicates error.
    }

    addCallbackAddress(boot_address);
    occurence_ = 1; // the switch from ISS must happen immediately, so set occurence to 1 such that
                    // SwitchSystemAddressCallback::callback() immediately fires a satisfied count of occurence

    fault_uid_.occurence_ = 0; // reset fault occurence. We are counting it now.

    // Retrieve relative PC occurence for checkpointed FI from pc.bin
    infile.open(pc_bin_fpath.c_str(), ios::binary | ios::in); // open the pc.bin file
    if (!infile.is_open())
    {
        util::logging::LOG_ERROR(
            "SwitchSystemAddressCallback::parse_cro_bin() could not open Program Counter Reference Object [",
            pc_bin_fpath.string(), "]!");
        return -5;
    }
    else
    {
        // we need to find the fault injection PC occurence relative to the checkpoint reference UID.
        unsigned long occ = 0;
        uid_data_t temp;
        while (infile.read((char *)&temp, sizeof(uid_data_t)))
        {
            if (temp.uid_ < checkpoint_id)
            {
                continue;
            }
            else if (temp.uid_ == checkpoint_id)
            {
                switch_uid_ = temp; // found the real reference point
            }
            else
            {
                fault_uid_.occurence_ += (temp.pc_ == fault_uid_.pc_) ? 1 : 0;

                if (temp.uid_ >= fault_uid_.uid_)
                {
                    util::logging::LOG_INFO("SwitchSystemAddressCallback::parse_cro_bin() retrieved Fault UID [",
                                            std::to_string(fault_uid_.uid_), "] from PC [",
                                            TO_HEXSTR_0x64(fault_uid_.pc_), "] and CNT [",
                                            std::to_string(fault_uid_.occurence_), "]!");
                    break;
                }
            }
        }
    }
    infile.close();

    return 0;
}

int SwitchSystemAddressCallback::parse_cro_bin(std::string const &cro_fpath, unsigned long long inj_clock_cycle)
{
    // first check whether this is an absolute path to a checkpoint id in the form of: "<cro_fpath>/{*.bin}" or to a
    // checkpoint collection in the form of "<cro_fpath>/<checkpoint_id>/{*.bin}"

    std::ifstream infile;
    // retrieve the checkpoint ID from the directory name
    std::filesystem::path cro_dirpath{ cro_fpath.c_str() };
    auto pc_bin_fpath = cro_dirpath / "pc.bin";
    long long checkpoint_id = -1; // init with invalid value

    fault_uid_.uid_ = inj_clock_cycle; // if we arbitrate from clock cycles, the uid is the clock cycle

    if (!std::filesystem::exists(pc_bin_fpath)) // pc.bin does not exist so let's assume we are given a specific
    // set of CRO try to find it in the parent directory
    {
        pc_bin_fpath = pc_bin_fpath.parent_path().parent_path() / "pc.bin"; // := <cro_fpath>/../pc.bin
        if (!std::filesystem::exists(pc_bin_fpath))
        {
            util::logging::LOG_ERROR(
                "SwitchSystemAddressCallback::parse_cro_bin() could not find a Program Counter Reference Object "
                "[pc.bin] in [",
                pc_bin_fpath.string(), "]!");
            return -1;
        }

        auto checkpoint_id_str = cro_dirpath.filename().string();
        try
        {
            checkpoint_id = boost::lexical_cast<unsigned long>(checkpoint_id_str);
        }
        catch (boost::bad_lexical_cast &e)
        {
            util::logging::LOG_ERROR(
                "SwitchSystemAddressCallback::parse_cro_bin() could not retrieve checkpoint id from "
                "Checkpoint Reference Object (CRO) path [pc.bin] in [",
                cro_fpath, "]!");
            return -2;
        }
    }
    else // directory contains a pc.bin which means this is a base directory for a set of subdirectories each containing
         // the set of checkpoint restore objects
    {
        // do nothing
    }

    if (auto ret = retrieve_checkpoint_id(cro_dirpath, checkpoint_id))
    {
        return ret; //!= 0 return type indicates error.
    }

    bool first_file_object = true;
    unsigned long boot_address = 0;
    unsigned long boot_address_occurence = 0;

    infile.open(pc_bin_fpath.c_str(), ios::binary | ios::in); // open the pc.bin file
    if (!infile.is_open())
    {
        util::logging::LOG_ERROR(
            "SwitchSystemAddressCallback::parse_cro_bin() could not open Program Counter Reference Object [",
            pc_bin_fpath.string(), "]!");
        return -5;
    }
    else
    {
        // we need to find the fault injection PC occurence relative to the checkpoint reference UID.
        unsigned long occ = 0;
        uid_data_t temp;
        while (infile.read((char *)&temp, sizeof(uid_data_t)))
        {
            if (first_file_object && temp.pc_ != 0)
            {
                first_file_object = false;
                boot_address = temp.pc_;
                boot_address_occurence = temp.occurence_;
            }
            if (temp.uid_ < checkpoint_id)
            {
                continue;
            }
            else if (temp.uid_ == checkpoint_id)
            {
                switch_uid_ = temp; // found the real reference point
                continue;           // no need to continue here
            }
            else
            {
                if (temp.uid_ >= fault_uid_.uid_)
                {
                    fault_uid_ = temp;
                    std::cout << "SwitchSystemAddressCallback::parse_cro_bin() retrieved Fault UID [" << fault_uid_.uid_
                              << "] from PC [" << fault_uid_.pc_ << "] and CNT [" << fault_uid_.occurence_ << "]!"
                              << std::endl;
                    break;
                }
            }
        }
    }
    infile.close();

    addCallbackAddress(boot_address);
    occurence_ = boot_address_occurence;

    fault_uid_.occurence_ = 1; // reset fault occurence. We are triggering on uid_ (clock cycle count)!

    return 0;
}

int SwitchSystemAddressCallback::init_cro_refrun(uint64_t boot_address)
{

    // need to construct the list of cro ids here that will be passed to mux for CROs construction during the reference
    // run

    addCallbackAddress(boot_address);
    occurence_ = 1; // the switch from ISS must happen immediately, so set occurence to 1 such that
                    // SwitchSystemAddressCallback::callback() immediately fires a satisfied count of occurence
    return 0;
}

bool SwitchSystemAddressCallback::callback(void)
{
    --occurence_;
    if (occurence_satisfied())
    {
        std::cout << "> SwitchDown - trigger fired!" << std::endl;
        return true; // this forces ETISS out of the current block which will trigger syncs and co-routines
    }
    return false;
}

SwitchSystemRoutine::SwitchSystemRoutine(CpuMultiplexerBehavior &mux,
                                         std::shared_ptr<SwitchSystemAddressCallback const> sws,
                                         fivp::FIVPCore const &fivpcore)
    : sws_(sws)
    , fivpcore_(fivpcore)
    , mux_(mux)
{
}

etiss::int32 SwitchSystemRoutine::execute(void)
{
    static bool switched = false;
    if (switched)
    {
        // FIXME: b.c. of mutex ETISS architecture we need to signal ETISS to stop through co-routine...
        // otherwise we can not make FIVP stop the simulation if ETISS is actively locking its mutex that is also used
        // to destroy plugins... Yes. This. Is. Annoying. Who. Uses. ETISS. Multithreaded. Anyway.
        // -> ISS_CPU_TERMINATE plugin now handles this. We should remove SwitchSystemRoutine though. dunno how.
        // return fivpcore_.done() ? etiss::RETURNCODE::NOERROR : etiss::RETURNCODE::CPUFINISHED;//CPUTERMINATED;
        return etiss::RETURNCODE::NOERROR;
    }
    else
    {
        if (sws_->occurence_ == 0)
        {
            switched = true;
            int ret;

            util::logging::LOG_INFO("> Entered SwitchSystemRoutine execute()");

            if (!fivpcore_.frontend().get_reference_run_active() ||
                (fivpcore_.frontend().get_reference_run_active() &&
                 fivpcore_.frontend().get_boot_mode() == +Boot_type::FAST_FORWARD_ISS))
            {
                // Here goes the switch down warm up activation, which means change the mux state then wait forever, or
                // until the main system calls us back to
                // TODO: we need to inform state machine such that clock cycles can be stimulated next, e.g., message
                // event fast_forward done

                auto switch_down_ret = MuxEvent_type::NONE;
                if (fivpcore_.frontend().get_boot_mode() == +Boot_type::FAST_FORWARD_ISS)
                {
                    fivpcore_.mux_event_notify(MuxEvent_type::CPU_FASTFORWARD_DONE);
                    switch_down_ret = mux_.do_switch_down();
                    switch (switch_down_ret)
                    {
                    case MuxEvent_type::MUX_SWITCH_DOWN_DONE:
                        fivpcore_.mux_event_notify(switch_down_ret);
                        break;
                    default:
                        fivpcore_.mux_event_notify(MuxEvent_type::MUX_SWITCH_ERROR);
                        return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                    }
                    auto warm_up_ret = mux_.do_warm_up_issforward(fivpcore_.get_fault_injector());
                    switch (warm_up_ret)
                    {
                    case MuxEvent_type::WARMUP_DONE:
                        fivpcore_.mux_event_notify(warm_up_ret);
                        break;
                    default:
                        fivpcore_.mux_event_notify(MuxEvent_type::WARMUP_TIMEOUT_ERROR);
                        return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                    }
                }
                else // if (fivpcore_.frontend().get_boot_mode() == +Boot_type::CHECKPOINT)
                {
                    switch_down_ret = mux_.do_switch_down_checkpoint(sws_->switch_uid_);
                    switch (switch_down_ret)
                    {
                    case MuxEvent_type::MUX_SWITCH_SKIP:
                        [[fallthrough]];
                    case MuxEvent_type::MUX_SWITCH_DOWN_DONE:
                        fivpcore_.mux_event_notify(MuxEvent_type::CPU_FASTFORWARD_DONE);
                        break;
                    default:
                        fivpcore_.mux_event_notify(MuxEvent_type::MUX_SWITCH_ERROR);
                        return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                    }
#if defined(FORCE_RTL) || defined(DISABLE_DYNAMIC_COOLDOWN_STAGE)
                    mux_.prepare_finish_rtl();
#else  /*defined(FORCE_RTL)*/
                    // if(fivpcore_.frontend().force_converge_rtl())
                    //{
                    //     mux_.prepare_finish_rtl();
                    // } -> this would deactivate verify injection with Reference Core completely. We should keep it
                    // though
#endif /*defined(FORCE_RTL)*/
                    auto warm_up_ret =
                        mux_.do_warm_up_checkpoint(sws_->switch_uid_, sws_->fault_uid_, fivpcore_.get_fault_injector());
                    switch (warm_up_ret)
                    {
                    case MuxEvent_type::WARMUP_DONE:
                        fivpcore_.mux_event_notify(warm_up_ret);
                        break;
                    default:
                        fivpcore_.mux_event_notify(MuxEvent_type::WARMUP_TIMEOUT_ERROR);
                        return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                    }
                }

                auto inject_fault_ret = mux_.do_verify_inject_fault(fivpcore_.get_fault_injector());
                switch (inject_fault_ret)
                {
                case MuxEvent_type::FAULT_INJECT_DONE:
                    fivpcore_.mux_event_notify(MuxEvent_type::FAULT_INJECT_DONE);
                    break;
                case MuxEvent_type::FAULT_INJECT_TIMEOUT_ERROR:
                    [[fallthrough]];
                case MuxEvent_type::FAULT_INJECT_ERROR:
                    fivpcore_.mux_event_notify(inject_fault_ret);
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                    break;
                default:
                    fivpcore_.mux_event_notify(inject_fault_ret);
                }

#if !defined(DISABLE_DYNAMIC_COOLDOWN_STAGE)
                MuxEvent_type converge_ret = mux_.do_test_converge();
#else
                MuxEvent_type converge_ret = MuxEvent_type::CONVERGE_RTL;
#endif

#if !defined(DISABLE_STATIC_COOLDOWN_STAGE)
                if (converge_ret == +MuxEvent_type::CONVERGE_RTL)
                {
                    // the behavior of the "static" CRO mask checks is somewhat identical to the `do_test_converge`.
                    // This means if "do_test_converge" acting as a first stage convergence test returns a RTL finish,
                    // we can try to eliminate some of these costly experiments with the second stage checks against the
                    // "offline" reference objects. NOTE: When "FORCE_RTL" is defined `do_test_converge` immediately
                    // returns with "CONVERGE_RTL" such that we skip the
                    //       first stage converge tests.
                    converge_ret =
                        mux_.do_checkpoint_restore_object_maskcheck_converge(); // overwrite first stage return value
                }
#endif /*!defined(DISABLE_STATIC_COOLDOWN_STAGE)*/

                switch (converge_ret)
                {
                case MuxEvent_type::CONVERGE_ISS:
                {
                    fivp::util::logging::LOG_OBLIGAT("Finishing at ISS level!");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_ISS);
                    // sws_->occurence_ = -1; // avoid re-entrance to the switch down. Plugin can not be removed from
                    // within the plugin.
                    auto prep_ret = mux_.prepare_finish_iss();
                    if (prep_ret != +MuxEvent_type::PREPARE_SWITCHUP_OK)
                    {
                        fivpcore_.mux_event_notify(prep_ret);
                        return etiss::RETURNCODE::CPUFINISHED;
                    }
                    fivpcore_.mux_event_notify(converge_ret);
                    return etiss::RETURNCODE::RELOADBLOCKS; // this will force the sleeping ETISS to unload all blocks
                                                            // which will force re-translation of possibly messed up
                                                            // instruction code due to fault injection.
                }
                case MuxEvent_type::CONVERGE_RTL:
                {
                    fivp::util::logging::LOG_OBLIGAT("Finishing at RTL level! Single DUT.");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
                    mux_.prepare_finish_rtl();
                    fivpcore_.mux_event_notify(converge_ret);
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                }
                case MuxEvent_type::CONVERGE_REFERENCE:
                {
                    fivp::util::logging::LOG_OBLIGAT("MASK. Succesfully the fault went away. Use reference!");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_MASKED);
                    mux_.prepare_finish_ref();
                    fivpcore_.mux_event_notify(converge_ret);
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                }
                case MuxEvent_type::CONVERGE_MASK_REFERENCE:
                {
                    fivp::util::logging::LOG_OBLIGAT("DIFF-MASK. Succesful lookup. Use diff reference!");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_DIFF_MASKED);
                    mux_.prepare_finish_mask_ref();
                    fivpcore_.mux_event_notify(converge_ret);
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                }
#if defined(DHASH_ENABLED)
                case MuxEvent_type::CONVERGE_DHASH_HIT:
                {
                    fivp::util::logging::LOG_OBLIGAT("DHASH-HIT. Succesful DasheCache hit. Use referenced experiment!");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_DHASH_HIT);
                    mux_.prepare_finish_dhash_hit();
                    fivpcore_.mux_event_notify(converge_ret);
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                }
#endif
                case MuxEvent_type::CONVERGE_TERMINATE_EXIT:
                {
                    fivp::util::logging::LOG_OBLIGAT("Has finished at RTL level!");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
                    fivpcore_.mux_event_notify(converge_ret);
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                }
                case MuxEvent_type::CONVERGE_TERMINATE_TIMEOUT:
                {
                    fivp::util::logging::LOG_OBLIGAT("Has finished at RTL level!");
                    fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
                    fivpcore_.mux_event_notify(converge_ret);
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                }
                default:
                {
                    switch (fivpcore_.check_runtime_exit())
                    {
                    case RuntimeExitManager_type::BREAK_TIME_OUT:
                        fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
                        fivpcore_.mux_event_notify(MuxEvent_type::CONVERGE_TERMINATE_TIMEOUT);
                        break;
                    case RuntimeExitManager_type::BREAK_EXIT_CONDITION_MET:
                        fivpcore_.set_simulation_event_flag(SimulationEventFlags::FINISHED_RTL);
                        fivpcore_.mux_event_notify(MuxEvent_type::CONVERGE_TERMINATE_EXIT);
                        break;
                    default:
                        fivpcore_.mux_event_notify(MuxEvent_type::CONVERGE_ERROR);
                    }
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                }
                }
                return etiss::RETURNCODE::NOERROR;
            }
            else // only for CHECKPOINT reference runs:
            {
                fivpcore_.mux_event_notify(MuxEvent_type::CHECKPOINT_REFERENCE_RUN_START);

                auto construct_cros_ret = mux_.do_construct_cros(sws_->cro_ids_);
                switch (construct_cros_ret)
                {
                case MuxEvent_type::CHECKPOINT_REFERENCE_RUN_DONE:
                    fivpcore_.mux_event_notify(MuxEvent_type::CHECKPOINT_REFERENCE_RUN_DONE);
                    return etiss::RETURNCODE::CPUFINISHED; // CPUTERMINATED;
                    break;
                case MuxEvent_type::CHECKPOINT_REFERENCE_RUN_TIMEOUT_ERROR:
                    [[fallthrough]];
                case MuxEvent_type::CHECKPOINT_REFERENCE_RUN_ERROR:
                    [[fallthrough]];
                default:
                    fivpcore_.mux_event_notify(construct_cros_ret);
                    return etiss::RETURNCODE::GENERALERROR;
                    break;
                }
            }
            // should not reach here!
            return etiss::RETURNCODE::GENERALERROR;
        }
    }

    return etiss::RETURNCODE::NOERROR;
}

} // namespace fivp

extern "C"
{
    etiss_int32 etiss_plugin_fivp_SwitchSystemReferenceCallback_OnEntry(void *ptr)
    {
        fivp::SwitchSystemReferenceCallback &vvl = *(fivp::SwitchSystemReferenceCallback *)ptr;
        return vvl.call_on_entry();
    }
}

namespace fivp
{
void SwitchSystemReferenceCallback::initCodeBlock(etiss::CodeBlock &block) const
{
    block.fileglobalCode().insert(
        "extern etiss_int32 etiss_plugin_fivp_SwitchSystemReferenceCallback_OnEntry(void *); ");
}

void SwitchSystemReferenceCallback::finalizeInstrSet(etiss::instr::ModedInstructionSet &mis) const
{
    mis.foreach (
        [this](etiss::instr::VariableInstructionSet &vis)
        {
            vis.foreach (
                [this](etiss::instr::InstructionSet &is)
                {
                    is.foreach (
                        [this](etiss::instr::Instruction &i)
                        {
                            i.addCallback(
                                [this](etiss::instr::BitArray &, etiss::CodeSet &cs, etiss::instr::InstructionContext &)
                                {
                                    etiss::CodePart &pp = cs.prepend(etiss::CodePart::INITIALREQUIRED);
                                    pp.code() =
                                        std::string("\tetiss_int32 ret_iac = "
                                                    "etiss_plugin_fivp_SwitchSystemReferenceCallback_OnEntry(") +
                                        getPointerCode() + ");";
                                    return true;
                                },
                                0);
                        });
                });
        });
}

etiss_int32 SwitchSystemReferenceCallback::call_on_entry()
{
    static unsigned long long uid = 0;
    static std::map<unsigned long long, unsigned long> uid_ctr_map{};
    static bool first = true;

    auto e = uid_data_t{
        uid++, plugin_cpu_->instructionPointer, 0, plugin_cpu_->cpuTime_ps //, sc_core::sc_time_stamp()
    };

    auto mapentry = uid_ctr_map.find(e.pc_);
    if (mapentry == uid_ctr_map.end())
    {
        uid_ctr_map[e.pc_] = 0;
    }
    e.occurence_ = ++uid_ctr_map[e.pc_];

    if (!out_.is_open())
    {
        if (write_binary_)
        {
            out_.open(out_fpath_.c_str(), ios::binary | ios::out);
        }
        else
        {
            out_.open(out_fpath_.c_str(), ios::out);
        }
        if (!out_.is_open())
            util::logging::LOG_ERROR("Failed to write Switch-Down Reference data! File [", out_fpath_,
                                     "] not open anymore!");
    }
    if (write_binary_)
    {
        out_.write((const char *)(&e), sizeof(uid_data_t));
    }
    else
    {
        if (first)
        {
            out_ << "uid,pc,occurence,time[ps]" << std::endl;
            first = false;
        }
        out_ << uid_entry_t{ e } << std::endl;
    }

    return etiss::RETURNCODE::NOERROR;
}

} // namespace fivp

// some compiler Warnings:
#if defined(FORCE_RTL)
#pragma GCC warning "FORCE_RTL defined!"
#endif
#if defined(FORCE_REFERENCE)
#pragma GCC warning "FORCE_REFERENCE defined!"
#endif
#if defined(FORCE_ISS)
#pragma GCC warning "FORCE_ISS defined!"
#endif
#if defined(DISABLE_STATIC_COOLDOWN_STAGE)
#pragma GCC warning "DISABLE_STATIC_COOLDOWN_STAGE defined!"
#endif
#if defined(STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
#pragma GCC warning "STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE defined!"
#endif
#if defined(STATIC_COOLDOWN_DISABLE_ISS_CONVERGE)
#pragma GCC warning "STATIC_COOLDOWN_DISABLE_ISS_CONVERGE defined!"
#endif
#if defined(DISABLE_DYNAMIC_COOLDOWN_STAGE)
#pragma GCC warning "DISABLE_DYNAMIC_COOLDOWN_STAGE defined!"
#endif
#if defined(DYNAMIC_COOLDOWN_DISABLE_DIFF_CONVERGE)
#pragma GCC warning "STATIC_COOLDOWN_DISABLE_DIFF_CONVERGE defined!"
#endif
#if defined(DYNAMIC_COOLDOWN_DISABLE_ISS_CONVERGE)
#pragma GCC warning "STATIC_COOLDOWN_DISABLE_ISS_CONVERGE defined!"
#endif
#if defined(ENABLE_STATIC_COOLDOWN_ISS_CONVERGE)
#pragma GCC warning "ENABLE_STATIC_COOLDOWN_ISS_CONVERGE defined!"
#endif
#if defined(DHASH_ENABLED)
#pragma GCC warning "DHASH_ENABLED defined!"
#endif
#if defined(DYNAMIC_SYSHASH_ENABLED)
#pragma GCC warning "DYNAMIC_SYSHASH_ENABLED defined!"
#endif
#if defined(SERIALIZED_DUT_HASH_ENABLED)
#pragma GCC warning "SERIALIZED_DUT_HASH_ENABLED defined!"
#endif
#if defined(SYS_DIFF)
#pragma GCC warning "SYS_DIFF defined!"
#endif
#if defined(NOSTORE_DATABASE_OF_DIFFS)
#pragma GCC warning "NOSTORE_DATABASE_OF_DIFFS defined!"
#endif

//  some macro sanity checks:
#if defined(ENABLE_STATIC_COOLDOWN_ISS_CONVERGE) && defined(STATIC_COOLDOWN_DISABLE_ISS_CONVERGE)
#pragma GCC error "ENABLE_STATIC_COOLDOWN_ISS_CONVERGE and STATIC_COOLDOWN_DISABLE_ISS_CONVERGE defined?!"
#endif
#if defined(SERIALIZED_DUT_HASH_ENABLED) && !defined(DHASH_ENABLED)
#pragma GCC error "SERIALIZED_DUT_HASH_ENABLED defined but no DHASH_ENABLED"
#endif
