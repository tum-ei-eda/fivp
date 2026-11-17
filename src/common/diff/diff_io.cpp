// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file diff_io.cpp
/// @date 2024-07-25
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "diff/diff_io.hpp"
#include "util/logging.hpp"
#include <H5Cpp.h>
#include <iostream>
#include <hdf5_hl.h>
#include "util/h5_helper.hpp"

using namespace fivp::util::logging;

int Diff_IO_Handler::push(std::size_t diff_hash, std::vector<vrtlfi::td::UniqueElementTriplet> &&inm,
                          uint64_t time_stamp)
{
    if (inm.empty())
        return 0;
    static std::size_t diff_count = 0;
    // std::lock_guard<std::mutex> lock(mu_);

    std::size_t nmb_active_elements = inm.size();
    if (__UNLIKELY(nmb_active_elements > meta_.max_triplet_))
    {
        meta_.max_triplet_ = nmb_active_elements; // we need to update the dimensions on the next write
        LOG_DEBUG("Diff_IO_Handler::write_triplet_vec(): New maximum triplet size [",
                  std::to_string(meta_.max_triplet_), "]");
    }
    data_.push_back({ time_stamp, diff_hash, std::move(inm) });

    // data_.emplace_back(std::move(inm));
    // dict_.emplace_back(std::array<std::size_t, 3>{ diff_count++, diff_hash, time_stamp });

    // auto &new_vec = data_.back();

    // hvl_t new_spec;
    // new_spec.len = nmb_active_elements;
    // new_spec.p = (void *)&data_.back().front(); //(void *)(new_vec.data());
    // varlen_spec_.push_back(new_spec);

    state_ = Diff_IO_Handler_state_t::FLUSH_PENDING;

    return 0;
}

int Diff_IO_Handler::flush(void)
{
    if (data_.empty())
        return 0;
    // std::lock_guard<std::mutex> lock(mu_);
    auto state_entry = get_state();
    state_ = Diff_IO_Handler_state_t::IO_BUSY;

    auto h5_element_t = H5::CompType(sizeof(vrtlfi::td::UniqueElementTriplet));
    h5_element_t.insertMember("target_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, target_id_),
                              H5::PredType::NATIVE_UINT16);
    h5_element_t.insertMember("word_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, element_id_),
                              H5::PredType::NATIVE_UINT16);
    h5_element_t.insertMember("value", HOFFSET(vrtlfi::td::UniqueElementTriplet, val_), H5::PredType::NATIVE_UINT64);

    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);
    if (group_path_ != "")
        if (!_group_exists(file, group_path_))
        {
            _generate_path_recursively(file, group_path_);
        }

#if !defined(H5SHENANIGANGS)
    H5::CompType h5_vardiff_t(sizeof(vardiff_t));
    // auto h5_varlen_triplet_t = ;
    h5_vardiff_t.insertMember("time", HOFFSET(vardiff_t, time_), H5::PredType::NATIVE_UINT64);
    h5_vardiff_t.insertMember("dhash", HOFFSET(vardiff_t, dhash_), H5::PredType::NATIVE_UINT64);
    h5_vardiff_t.insertMember("diff", HOFFSET(vardiff_t, h5_vec_handle_), H5::VarLenType(&h5_element_t));

    hid_t fid = file.getId();

    hid_t tid =
        H5PTcreate(group_path_ == "" ? file.getId() : file.openGroup(group_path_.c_str()).getId() /*hid_t loc_id*/,
                   dataset_name_.c_str(), // h5_data_set_path_.end()->c_str() /*const char *  	dset_name*/,
                   h5_vardiff_t.getId() /*hid_t dtype_id*/, 1 /*hsize_t chunk_size*/, 0 /*hid_t plist_id*/);
    if (tid == H5I_INVALID_HID)
    {
        LOG_ERROR("H5PTcreate failed to create empty packet table.");
        return 0;
    }

#if !defined(NOSTORE_DATABASE_OF_DIFFS) // TODO: document this somehow...
    for (const auto &it : data_)
#else
    const auto &it = data_.back(); // only store the last element. This is enough to determine latent faults
#endif
    {
        herr_t aret = H5PTappend(tid /*hid_t  	table_id*/,
                                 1,  // varlen_spec_[i].len /*size_t  	nrecords*/,
                                 &it //(data_vector[i])//varlen_spec_[i].p /*const void * data*/
        );
        if (aret < 0)
        {
            LOG_ERROR("H5PTappend failed to create empy packet table.");
            return 0;
        }
    }
    if (herr_t err = H5PTclose(tid); err < 0)
    {
        LOG_ERROR("H5PTclose failed to close packet table.");
        return 0;
    }
#else
    // H5::DataSpace dataspace(n_dims, &n_rows);

    if (!_group_exists(file, h5_data_set_path_.parent_path()))
    {
        _generate_path_recursively(file, h5_data_set_path_.parent_path());
    }
    // notes: heavily copied from h5_cpp's examples on "compound, extend_ds, ...". Did not fully understand how chunking
    // data affects I/O performance currently this implementation achieves about 1.6+e6 Bytes/s if h5 file is hosted in
    // /tmp/

    const hsize_t n_dims = 1;
    const hsize_t n_rows = data_.size();

    // target dtype for the file
    // auto item_type = H5::PredType::NATIVE_DOUBLE;
    auto file_type = H5::VarLenType(&h5_element_t);

    // dtype of the generated data
    auto mem_type = H5::VarLenType(&h5_element_t);
    /*
     * Create the data space with unlimited dimensions.
     */
    const int RANK = 2;
    hsize_t dims[2] = { data_.size(), 1 }; // dataset dimensions at creation
    hsize_t maxdims[2] = { data_.size(), H5S_UNLIMITED };
    H5::DataSpace initial_ds(RANK, dims, maxdims);
    /*
     * Modify dataset creation properties, i.e. enable chunking.
     */
    H5::DSetCreatPropList cparms;
    hsize_t chunk_dims[2] = { 1, 1 }; // set chunk to the stride size maybe a bad idea?
    cparms.setChunk(RANK, chunk_dims);
    /*
     * Set fill value for the dataset
     */
    vrtlfi::td::UniqueElementTriplet fill_val{};
    cparms.setFillValue(h5_element_t, &fill_val);
    /*
     * Create a new dataset within the file using cparms creation properties.
     */
    H5::DataSet dataset = file.createDataSet(h5_data_set_path_.c_str(), h5_element_t, initial_ds, cparms);
    LOG_DEBUG("H5_*::flush() - DataSet [", h5_data_set_path_.string(), "] does not exist. Creating it.");

    // bool ds_exists = false; // to work around not created ds but non-truncated files

    // ds_exists = _grouped_dataset_exists(file, h5_data_set_path_);

    // H5::DataSet dataset = file.createDataSet(h5_data_set_path_.c_str(), file_type, dataspace);

    // this structure stores length of each varlen row and a pointer to
    // the actual data
    // std::vector<hvl_t> varlen_spec(n_rows);

    for (const auto &it : varlen_spec_)
    {
        LOG_DEBUG("var: p[0x", TO_HEXSTR_064(it.p), "] len[", std::to_string(it.len), "]");
    }

    // dataset.write(&varlen_spec_.front(), mem_type);

    for (int i = 0; i < varlen_spec_.size(); ++i)
    {
        // auto const &stride = *varlen_spec_[i].p;
        /*
         * Select a hyperslab. In this case we select once single triplet entry stride, i.e., write one triplet for each
         * simulation cycle
         */
        H5::DataSpace fspace = dataset.getSpace();
        hsize_t offset[2];
        offset[0] = i;
        offset[1] = 0;                                // strided access but always write full stride
        hsize_t dims[2] = { 1, varlen_spec_[i].len }; /* data1 dimensions */
        fspace.selectHyperslab(H5S_SELECT_SET, dims, offset);
        LOG_DEBUG("H5*::flush_transposed() offset[", std::to_string(offset[0]), ",", std::to_string(offset[1]), "]",
                  ", dimensions ", std::to_string(dims[0]), " x ", std::to_string(dims[1]));
        /*
         * Write the data to the hyperslab.
         */
        H5::DataSpace mspace(RANK, dims);

        dataset.write(varlen_spec_[i].p, h5_element_t, mspace, fspace);
    }

#endif
    file.close();

    state_ = state_entry; // restore state
    return 0;
}

int Diff_IO_Handler::init(void)
{
    if (H5::H5File::isHdf5(cfg_fpath_.c_str()))
    {
        // test whether we can open the HDF5
        if (!H5::H5File::isAccessible(cfg_fpath_.c_str()))
        {
            LOG_ERROR("(Diff_IO_Handler) Specified HDF5 is not accessible.");
            state_ = Diff_IO_Handler_state_t::ERROR;
            return -1;
        }
        auto tmp_file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);
        tmp_file.close();
    }

    state_ = Diff_IO_Handler_state_t::IDLE;

    return 0;
}

Diff_IO_Handler::Diff_IO_Handler(std::filesystem::path const &fpath, std::filesystem::path const group_path,
                                 std::string const &dataset_name)
    : Diff_IO_Handler_Base(fpath)
    //, h5_element_t(sizeof(vrtlfi::td::UniqueElementTriplet))
    , group_path_(group_path)
    , dataset_name_(dataset_name)
{
}

Diff_IO_Handler::~Diff_IO_Handler(void)
{
    if (state_ == +Diff_IO_Handler_state_t::FLUSH_PENDING)
    {
        flush();
    }
}

int Diff_IO_Handler_Base::write(std::size_t dhash, std::vector<vrtlfi::td::UniqueElementTriplet> &&in,
                                uint64_t time_stamp)
{
    int ret_val = 0;

    ret_val = push(dhash, std::move(in), time_stamp);

    if (ret_val == 0)
    {
    }
    return ret_val;
}

bool Diff_IO_Handler::group_exists(std::filesystem::path const &group_path)
{
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);
    return _group_exists(file, group_path);
}