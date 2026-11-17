// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file mask_reference.cpp
/// @date 2023-08-28
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "multilevel/mask_reference.hpp"
#include "util/logging.hpp"
#include <H5Cpp.h>
#include <iostream>
#include <fstream>
#include "util/h5_helper.hpp"

using namespace fivp::util::logging;

std::list<vrtlfi::td::UniqueElementTriplet> fs_read_mask_reference_object(std::filesystem::path const &fpath)
{
    std::list<vrtlfi::td::UniqueElementTriplet> mros{};
    std::ifstream in_mro_file;
    in_mro_file.open(fpath.c_str(), std::ifstream::binary | std::ifstream::in);
    if (__UNLIKELY(in_mro_file.is_open()))
    {
        vrtlfi::td::UniqueElementTriplet e;
        while (in_mro_file.read((char *)&e, sizeof(vrtlfi::td::UniqueElementTriplet)))
        {
            mros.push_back(e);
        }
        in_mro_file.close();
    }
    else
    {
        LOG_ERROR("fs_read_mask_reference_object() could not open existing Mask "
                  "Reference Object file handle for path[",
                  fpath.string(), "]");
    }
    return mros;
}

int fs_write_mask_reference_object(std::list<vrtlfi::td::UniqueElementTriplet> const &mro,
                                   const std::filesystem::path &mro__sim_cycle__path,
                                   const std::filesystem::path &mro__sim_cycle__target__path,
                                   const std::filesystem::path &mro__sim_cycle__target__bit__path,
                                   unsigned long long orig_inj_cycle)
{
    auto mro__sim_cycle__target__bit__inj_cycle__path =
        mro__sim_cycle__target__bit__path / std::to_string(orig_inj_cycle);

    if (__UNLIKELY(!std::filesystem::exists(mro__sim_cycle__path)))
    {
        // no directory for this simulation cycle created in Mask Reference Object Tree
        LOG_DEBUG(
            "CpuMultiplexerBehavior::try_diff_mask() adding simulation cycle path to mask reference object tree [",
            mro__sim_cycle__path.string(), "]");
        if (!std::filesystem::create_directory(mro__sim_cycle__path))
        {
            return -1;
        }
    }

    if (__UNLIKELY(!std::filesystem::exists(mro__sim_cycle__target__path)))
    {
        // no directory for this target's name created in Mask Reference Object Tree
        LOG_DEBUG("CpuMultiplexerBehavior::try_diff_mask() adding target name path to mask reference object tree [",
                  mro__sim_cycle__target__path.string(), "]");
        if (!std::filesystem::create_directory(mro__sim_cycle__target__path))
        {
            return -1;
        }
    }

    if (__UNLIKELY(!std::filesystem::exists(mro__sim_cycle__target__bit__path)))
    {
        // no directory for this target's bit created in Mask Reference Object Tree
        LOG_DEBUG("CpuMultiplexerBehavior::try_diff_mask() adding target field path to mask reference object tree [",
                  mro__sim_cycle__target__bit__path.string(), "]");
        if (!std::filesystem::create_directory(mro__sim_cycle__target__bit__path))
        {
            return -1;
        }
    }

    // there is not yet a mask object for this branch of MRO tree. Let's create one
    std::ofstream out_mro_file;
    out_mro_file.open(mro__sim_cycle__target__bit__inj_cycle__path.c_str(), std::ifstream::binary | std::ifstream::out);
    if (!out_mro_file.is_open())
    {
        LOG_ERROR(
            "CpuMultiplexerBehavior::try_diff_mask() could not open new Mask Reference Object file handle for path[",
            mro__sim_cycle__target__bit__inj_cycle__path.string(), "]");
        return -2;
    }
    else
    {
        LOG_DEBUG("Writing Mask Reference Object MRO [", mro__sim_cycle__target__bit__inj_cycle__path.string(), "]");
        for (const auto &e : mro)
        {
            out_mro_file.write((const char *)(&e), sizeof(vrtlfi::td::UniqueElementTriplet));
        }
        out_mro_file.close();
    }

    return 0;
}

int H5_MaskReferenceObject_Handler::push_triplet_normal(std::vector<vrtlfi::td::UniqueElementTriplet> const &in,
                                                        uint64_t time_stamp)
{
    // in "normal" layout a stride (size of element to be written with on I/O call) is a triplet vector at a timestamp.
    // the maximum (M) of a the largest triplet defines the "Y" axis of the HDF5 matrix. the "X" axis is the timestamp.
    // In t[0], we store the number of active elements "x" (t[0].element_id_) and the timestamp (t[0].val_). This means
    // we have a NxM sized data field in memory which we flush to file with M sized strides in N steps. Elements indi-
    // cated with "/" are in-active, we do not have to store them in `pending_writes_`, but in the File
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    //  Y ------->: 0 | 1 | 2 |...|N-1|
    //  X  t[0]   : o | o | o |...| o |
    //  |  t[1]   : x | x | x |...| x |
    //  |  t[2]   : x | / | x |...| x |
    //  .  t[...] : / | / | x |...| x |
    //  |  t[M-1] : / | / | x |...| x |
    //  -  t[M]   : / | / | x |...| / |
    ///////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // std::lock_guard<std::mutex> lock(mu_);

    uint16_t nmb_active_elements = in.size();
    uint16_t indicator{ 0xdead };

    if (__UNLIKELY(nmb_active_elements > meta_.max_triplet_))
    {
        meta_.max_triplet_ = nmb_active_elements; // we need to update the dimensions on the next write
        LOG_DEBUG("H5_MaskReferenceObject_Handler::write_triplet_vec(): New maximum triplet size [",
                  std::to_string(meta_.max_triplet_), "]");
    }
    //  we add a pseudo Triplet to the beginning of our actual triplet vector. If the whole H5 dataset
    //  triple-list-dimension then exceeds the actual active count of this triplet, we know what elements are active.
    //  additionally, we store the time_stamp in order to have interleaving MROs (e.g., MROs at simulation cycles 12,
    //  15342, 166532)
    vrtlfi::td::UniqueElementTriplet meta_data_element{ .target_id_ = indicator,
                                                        .element_id_ = nmb_active_elements,
                                                        .val_ = time_stamp };

    std::vector<vrtlfi::td::UniqueElementTriplet> to_write = in;
    to_write.insert(to_write.begin(), meta_data_element);
    pending_writes_.push_back(to_write);

    state_ = MaskReferenceObject_Handler_state_t::MRO_H_FLUSH_PENDING;

    return 0;
}

int H5_MaskReferenceObject_Handler::flush_normal(void)
{
    auto h5_element_t = H5::CompType(sizeof(vrtlfi::td::UniqueElementTriplet));
    h5_element_t.insertMember("target_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, target_id_),
                              H5::PredType::NATIVE_UINT16);
    h5_element_t.insertMember("word_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, element_id_),
                              H5::PredType::NATIVE_UINT16);
    h5_element_t.insertMember("value", HOFFSET(vrtlfi::td::UniqueElementTriplet, val_), H5::PredType::NATIVE_UINT64);

    const int RANK = 2;
    size_t existing_stride_size = 0;

    // std::lock_guard<std::mutex> lock(mu_);
    auto state_entry = get_state();
    state_ = MaskReferenceObject_Handler_state_t::MRO_H_IO_BUSY;

    bool ds_exists = false; // to work around not created ds but non-truncated files
    if (true)
    {
        auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);
        if (!_group_exists(file, h5_data_set_path_.parent_path()))
        {
            _generate_path_recursively(file, h5_data_set_path_.parent_path());
        }
        ds_exists = _grouped_dataset_exists(file, h5_data_set_path_);
    }

    if (!meta_.dim_needs_update_ || cfg_trunc_file_ || ds_exists)
    {
        /*
         * Open File
         */
        auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR); // reOpen does not work.

        if (!ds_exists)
        {
            /*
             * Create the data space with unlimited dimensions.
             */
            hsize_t dims[2] = { pending_writes_.size(),
                                static_cast<hsize_t>(meta_.max_triplet_) + 1 }; // dataset dimensions at creation
            hsize_t maxdims[2] = { H5S_UNLIMITED, H5S_UNLIMITED };
            H5::DataSpace initial_ds(RANK, dims, maxdims);
            /*
             * Modify dataset creation properties, i.e. enable chunking.
             */
            H5::DSetCreatPropList cparms;
            hsize_t chunk_dims[2] = { 1024,
                                      static_cast<hsize_t>(meta_.max_triplet_) + 1 }; // set chunk to the stride size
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
            meta_.dim_needs_update_ = false;
        }
        else
        {
            LOG_DEBUG("H5_*::flush() - DataSet [", h5_data_set_path_.string(), "] already exists.");
            meta_.dim_needs_update_ = true;
        }
        file.close();
    }
    /*
     * Open File (opening and closing files does not seem intuitive, but since we flush only at some times this is more
     * stable)
     */
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);

    /*
     * Open the exisiting specified dataset in the file.
     */
    H5::DataSet dataset = file.openDataSet(h5_data_set_path_.c_str());

    /*
     * Get filespace for rank and dimension
     */
    H5::DataSpace filespace = dataset.getSpace();

    /*
     * Get number of dimensions in the file dataspace
     */
    int rank = filespace.getSimpleExtentNdims();

    /*
     * Get and print the dimension sizes of the file dataspace
     */
    hsize_t dims_[2]; // dataset dimensions
    rank = filespace.getSimpleExtentDims(dims_);
    LOG_DEBUG("H5_*::flush_normal() dataset rank = ", std::to_string(rank), ", dimensions ", std::to_string(dims_[0]),
              " x ", std::to_string(dims_[1]));

    /*
     * Extend the dataset. This call assures that dataset is extended by the newly flushed length.
     */
    if (meta_.dim_needs_update_)
    {
        existing_stride_size = dims_[0];
        hsize_t size[2];
        size[0] = existing_stride_size + pending_writes_.size();
        size[1] = static_cast<hsize_t>(meta_.max_triplet_) + 1;
        dataset.extend(size);
        meta_.dim_needs_update_ = false;
    }

    for (int i = 0; i < pending_writes_.size(); ++i)
    {
        auto const &stride = pending_writes_[i];
        /*
         * Select a hyperslab.
         */
        H5::DataSpace fspace = dataset.getSpace();
        hsize_t offset[2];
        offset[0] = existing_stride_size + i;
        offset[1] = 0;                          // strided access but always write full stride
        hsize_t dims[2] = { 1, stride.size() }; /* data1 dimensions */
        fspace.selectHyperslab(H5S_SELECT_SET, dims, offset);
        LOG_DEBUG("H5*::flush() offset[", std::to_string(offset[0]), ",", std::to_string(offset[1]), "]",
                  ", dimensions ", std::to_string(dims[0]), " x ", std::to_string(dims[1]));
        /*
         * Write the data to the hyperslab.
         */
        H5::DataSpace mspace(RANK, dims);

        dataset.write(stride.data(), h5_element_t, mspace, fspace);
    }

    file.close();

    state_ = MaskReferenceObject_Handler_state_t::MRO_H_IDLE;
    state_ = state_entry; // restore state
    return 0;
}

int H5_MaskReferenceObject_Handler::push_triplet_transposed(std::vector<vrtlfi::td::UniqueElementTriplet> const &in,
                                                            uint64_t time_stamp)
{
    // std::lock_guard<std::mutex> lock(mu_);

    uint16_t nmb_active_elements = in.size();
    uint16_t indicator{ 0xdead };

    if (__UNLIKELY(nmb_active_elements > meta_.max_triplet_))
    {
        meta_.max_triplet_ = nmb_active_elements; // we need to update the dimensions on the next write
        LOG_DEBUG("H5_MaskReferenceObject_Handler::write_triplet_vec(): New maximum triplet size [",
                  std::to_string(meta_.max_triplet_), "]");
    }

    // we add a pseudo Triplet to the beginning of our actual triplet vector. If the whole H5 dataset
    // triple-list-dimension then exceeds the actual active count of this triplet, we know what elements are active.
    // additionally, we store the time_stamp in order to have interleaving MROs (e.g., MROs at simulation cycles 12,
    // 15342, 166532)
    vrtlfi::td::UniqueElementTriplet meta_data_element{ .target_id_ = indicator,
                                                        .element_id_ = nmb_active_elements,
                                                        .val_ = time_stamp };

    if (__UNLIKELY(pending_writes_.empty()))
    {
        pending_writes_.push_back({});
    }
    pending_writes_[0].push_back(meta_data_element);
    auto zero_stride_cap = pending_writes_[0].size();

    for (int i = 0; i < nmb_active_elements; ++i)
    {
        // if (__UNLIKELY(i > meta_.max_triplet_))
        auto stride_sel = i + 1;
        auto nmb_strides = pending_writes_.size();

        if (__UNLIKELY(stride_sel >= nmb_strides))
        {
            // we need to add a new stride
            pending_writes_.push_back({}); // add a new empty stride
            pending_writes_.back().resize(zero_stride_cap,
                                          {}); //.reserve(zero_stride_cap); // not sure, should maybe be length instead?
        }
        auto row_sel = pending_writes_[0].size() - 1;
        auto &sel_stride = pending_writes_[stride_sel];

        if (int new_cap = zero_stride_cap - sel_stride.size(); new_cap > 0)
        {
            sel_stride.resize(zero_stride_cap, {}); // reserve(new_cap);
        }
        // sel_stride.emplace(sel_stride.begin()+row_sel, in[i]);
        sel_stride[row_sel] = in[i];
    }

#if defined(DEBUG)
    int k = 0;
    for (auto const &stride : pending_writes_)
    {
        std::stringstream ss;
        ss << "stride[" << std::to_string(k) << "]: len(" << stride.size() << "): { ";
        for (auto const &elem : stride)
        {
            ss << std::hex << "[" << elem.target_id_ << "," << elem.element_id_ << "," << elem.val_ << "]" << std::dec;
        }
        ss << " }" << std::endl;
        LOG_DEBUG(ss.str());
        ++k;
    }
#endif

    state_ = MaskReferenceObject_Handler_state_t::MRO_H_FLUSH_PENDING;

    return 0;
}

int H5_MaskReferenceObject_Handler::flush_transposed(void)
{
    auto h5_element_t = H5::CompType(sizeof(vrtlfi::td::UniqueElementTriplet));
    h5_element_t.insertMember("target_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, target_id_),
                              H5::PredType::NATIVE_UINT16);
    h5_element_t.insertMember("word_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, element_id_),
                              H5::PredType::NATIVE_UINT16);
    h5_element_t.insertMember("value", HOFFSET(vrtlfi::td::UniqueElementTriplet, val_), H5::PredType::NATIVE_UINT64);
    // notes: heavily copied from h5_cpp's examples on "compound, extend_ds, ...". Did not fully understand how chunking
    // data affects I/O performance currently this implementation achieves about 1.6+e6 Bytes/s if h5 file is hosted in
    // /tmp/
    const int RANK = 2;
    size_t existing_stride_size = 0;

    // std::lock_guard<std::mutex> lock(mu_);
    auto state_entry = get_state();
    state_ = MaskReferenceObject_Handler_state_t::MRO_H_IO_BUSY;

    bool ds_exists = false; // to work around not created ds but non-truncated files
    if (true)
    {
        auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);
        if (!_group_exists(file, h5_data_set_path_.parent_path()))
        {
            _generate_path_recursively(file, h5_data_set_path_.parent_path());
        }
        ds_exists = _grouped_dataset_exists(file, h5_data_set_path_);
    }

    if (!meta_.dim_needs_update_ || cfg_trunc_file_ || !ds_exists)
    {
        /*
         * Create and Open File
         */
        auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);

        if (!ds_exists)
        {
            /*
             * Create the data space with unlimited dimensions.
             */
            hsize_t dims[2] = { pending_writes_[0].size(),
                                static_cast<hsize_t>(meta_.max_triplet_) + 1 }; // dataset dimensions at creation
            hsize_t maxdims[2] = { H5S_UNLIMITED, H5S_UNLIMITED };
            H5::DataSpace initial_ds(RANK, dims, maxdims);
            /*
             * Modify dataset creation properties, i.e. enable chunking.
             */
            H5::DSetCreatPropList cparms;
            hsize_t chunk_dims[2] = { 1024, static_cast<hsize_t>(meta_.max_triplet_) +
                                                1 }; // set chunk to the stride size maybe a bad idea?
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
            meta_.dim_needs_update_ = false;
        }
        else
        {
            LOG_DEBUG("H5_*::flush() - DataSet [", h5_data_set_path_.string(), "] already exists.");
            meta_.dim_needs_update_ = true;
        }
        file.close();
    }
    /*
     * Open File
     */
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);

    /*
     * Open the exisiting specified dataset in the file.
     */
    H5::DataSet dataset = file.openDataSet(h5_data_set_path_.c_str());

    /*
     * Get filespace for rank and dimension
     */
    H5::DataSpace filespace = dataset.getSpace();

    /*
     * Get number of dimensions in the file dataspace
     */
    int rank = filespace.getSimpleExtentNdims();

    /*
     * Get and print the dimension sizes of the file dataspace
     */
    hsize_t dims_[2]; // dataset dimensions
    rank = filespace.getSimpleExtentDims(dims_);
    LOG_DEBUG("H5_MaskReferenceObject_Handler::flush_transposed() dataset rank = ", std::to_string(rank),
              ", dimensions ", std::to_string(dims_[0]), " x ", std::to_string(dims_[1]));
    filespace.close();
    /*
     * Extend the dataset. This call assures that dataset is extended by the newly flushed length.
     */
    if (meta_.dim_needs_update_)
    {
        existing_stride_size = dims_[0];
        hsize_t size[2];
        size[0] = existing_stride_size + pending_writes_[0].size();
        size[1] = static_cast<hsize_t>(meta_.max_triplet_) + 1;
        dataset.extend(size);
        meta_.dim_needs_update_ = false;
    }

    for (int i = 0; i < pending_writes_.size(); ++i)
    {
        auto const &stride = pending_writes_[i];
        /*
         * Select a hyperslab. In this case we select once single triplet entry stride, i.e., write one triplet for each
         * simulation cycle
         */
        H5::DataSpace fspace = dataset.getSpace();
        hsize_t offset[2];
        offset[0] = existing_stride_size;
        offset[1] = i;                          // strided access but always write full stride
        hsize_t dims[2] = { stride.size(), 1 }; /* data1 dimensions */
        fspace.selectHyperslab(H5S_SELECT_SET, dims, offset);
        LOG_DEBUG("H5*::flush_transposed() offset[", std::to_string(offset[0]), ",", std::to_string(offset[1]), "]",
                  ", dimensions ", std::to_string(dims[0]), " x ", std::to_string(dims[1]));
        /*
         * Write the data to the hyperslab.
         */
        H5::DataSpace mspace(RANK, dims);

        dataset.write(stride.data(), h5_element_t, mspace, fspace);
    }

    file.close();

    state_ = state_entry; // restore state
    return 0;
}

int H5_MaskReferenceObject_Handler::init(void)
{
    if (cfg_trunc_file_)
    {
        auto tmp_file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_TRUNC);
        tmp_file.close();
        LOG_INFO("H5_MaskReferenceObject_Handler: Created HDF File at [", cfg_fpath_.string(), "]");
    }
    if (H5::H5File::isHdf5(cfg_fpath_.c_str()))
    {
        // test whether we can open the HDF5
        if (!H5::H5File::isAccessible(cfg_fpath_.c_str()))
        {
            LOG_ERROR("(MRO) Specified HDF5 is not accessible.");
            state_ = MaskReferenceObject_Handler_state_t::ERROR;
            return -1;
        }
        auto tmp_file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);
        tmp_file.close();
    }

    state_ = MaskReferenceObject_Handler_state_t::MRO_H_IDLE;

    return 0;
}

uint64_t H5_MaskReferenceObject_Handler::read(std::vector<vrtlfi::td::UniqueElementTriplet> &out, uint64_t time_stamp)
{
    auto h5_element_t = H5::CompType(sizeof(vrtlfi::td::UniqueElementTriplet));
    h5_element_t.insertMember("target_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, target_id_),
                              H5::PredType::NATIVE_UINT16);
    h5_element_t.insertMember("word_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, element_id_),
                              H5::PredType::NATIVE_UINT16);
    h5_element_t.insertMember("value", HOFFSET(vrtlfi::td::UniqueElementTriplet, val_), H5::PredType::NATIVE_UINT64);

    const int RANK = 2;

    // std::lock_guard<std::mutex> lock(mu_);
    auto state_entry = get_state();
    state_ = MaskReferenceObject_Handler_state_t::MRO_H_IO_BUSY;

    /*
     * Open File readonly
     */
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);

    /*
     * Open the exisiting specified dataset in the file.
     */
    H5::DataSet dataset = file.openDataSet(h5_data_set_path_.c_str());

    /*
     * Get filespace for rank and dimension
     */
    H5::DataSpace filespace = dataset.getSpace();

    /*
     * Get number of dimensions in the file dataspace
     */
    int rank = filespace.getSimpleExtentNdims();

    /*
     * Get and print the dimension sizes of the file dataspace
     */
    hsize_t dims[2]; // dataset dimensions
    rank = filespace.getSimpleExtentDims(dims);
    LOG_DEBUG("H5_*::read() dataset rank = ", std::to_string(rank), ", dimensions ", std::to_string(dims[0]), " x ",
              std::to_string(dims[1]));
    filespace.close();

    size_t stride_len = 0;
    size_t stride_offset = 0;

    auto found_cash = read_lookup_cash_.find(h5_data_set_path_.string());
    std::vector<vrtlfi::td::UniqueElementTriplet> *stride;
    std::pair<size_t, std::vector<vrtlfi::td::UniqueElementTriplet>::iterator> *read_lookup_iterator;
    if (found_cash == read_lookup_cash_.end())
    {
        read_lookup_cash_[h5_data_set_path_.string()].push_back({});
        stride = &(read_lookup_cash_.at(h5_data_set_path_.string()));
        read_lookup_iterator_cash_[h5_data_set_path_.string()] =
            std::pair<size_t, std::vector<vrtlfi::td::UniqueElementTriplet>::iterator>{ static_cast<size_t>(-1),
                                                                                        stride->begin() };
        read_lookup_iterator = &(read_lookup_iterator_cash_.at(h5_data_set_path_.string()));

        stride_len = dims[0];
        stride_offset = 0;
    }
    else
    {
        stride = &(found_cash->second);
        read_lookup_iterator = &(read_lookup_iterator_cash_.at(found_cash->first));

        stride_offset = stride->size(); // the offset is its current size (could not be empty)
        stride_len = dims[0] - stride_offset;
    }

    if (stride_len > 0) // we need to fetch the zero-stride new
    {
        stride->resize(dims[0]); // prepare for new stride length
        /*
         * Select a hyperslab. In this case we select once single triplet entry stride, i.e., write one triplet for each
         * simulation cycle
         */
        H5::DataSpace fspace = dataset.getSpace();
        hsize_t offset[2];
        offset[0] = stride_offset;
        offset[1] = 0;                       // strided access but always read full stride
        hsize_t dims[2] = { stride_len, 1 }; /* data1 dimensions */
        fspace.selectHyperslab(H5S_SELECT_SET, dims, offset);
        /*
         * Read the data to the hyperslab.
         */
        H5::DataSpace mspace(RANK, dims);
        dataset.read(stride->data(), h5_element_t, mspace, fspace);

        LOG_INFO("H5_*::read() - new fetched zero stride!");

        // also invalidate the read_lookup_cash_!
        read_lookup_iterator->first = static_cast<size_t>(-1);
        read_lookup_iterator->second = stride->begin();
    }

    if (stride->empty())
    {
        // if the dataset is empty we can leave
        state_ = state_entry;
        return 0;
    }

    auto stride_element = std::find_if(read_lookup_iterator->second, stride->end(),
                                       [time_stamp](const auto &it) -> bool { return it.val_ == time_stamp; });

    // FIXME: This method here is for completeness, however, might reduce performance by a lot in case we simply just
    // don't have this timestamp in the looked up MRO. Can we skip this and hope for the best, i.e., have a fast
    // returning read() that just does not care for anything before a previously found timestamp *strong assumption that
    // the MROs inside the HDF5 are ordered!*
    if (__UNLIKELY(stride_element == stride->end()))
    {
        // try again to search in the bypassed section
        stride_element = std::find_if(stride->begin(), read_lookup_iterator->second,
                                      [time_stamp](const auto &it) -> bool { return it.val_ == time_stamp; });
    }

    if (stride_element != stride->end())
    {
        // found let's keep this iterator for the next read
        read_lookup_iterator->first = time_stamp;
        read_lookup_iterator->second = stride_element;

        // found and MRO to return, so let us read its data
        auto needed_slab = std::distance(stride->begin(), stride_element);
        auto needed_size = stride_element->element_id_; //  the number of active elements for a slab are stored in the
                                                        //  zero-stride elemend_id members
        /*
         * Select a hyperslab. In this case we select once single triplet entry stride, i.e., write one triplet for each
         * simulation cycle
         */
        H5::DataSpace fspace = dataset.getSpace();
        hsize_t offset[2];
        offset[0] = needed_slab;
        offset[1] = 1;                        // no need to fetch the zero-stride element, too
        hsize_t dims[2] = { 1, needed_size }; /* data1 dimensions */
        fspace.selectHyperslab(H5S_SELECT_SET, dims, offset);
        /*
         * Read the data to the hyperslab.
         */
        out.resize(needed_size);

        H5::DataSpace mspace(RANK, dims);
        dataset.read(out.data(), h5_element_t, mspace, fspace);

        state_ = state_entry; // restore state
        return stride_element->val_;
    }

    state_ = state_entry;       // restore state
    return stride->back().val_; // not found so let us return the last zero_stride timestamp so the reader may remove
                                // this Dataset from their lookup strategy
}

H5_MaskReferenceObject_Handler::H5_MaskReferenceObject_Handler(std::filesystem::path const &fpath,
                                                               std::filesystem::path const &h5_data_set_path,
                                                               bool trunc_file, bool write_transposed,
                                                               size_t max_len_before_flush)
    : MaskReferenceObject_Handler_Base(fpath, trunc_file, write_transposed, max_len_before_flush)
    //, h5_element_t(sizeof(vrtlfi::td::UniqueElementTriplet))
    , h5_data_set_path_(h5_data_set_path)
{
    for (const auto &it : h5_data_set_path)
    {
        std::cout << "h5_data_set_path el:" << it << std::endl;
    }

    //    h5_element_t.insertMember("target_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, target_id_),
    //                              H5::PredType::NATIVE_UINT16);
    //    h5_element_t.insertMember("word_id", HOFFSET(vrtlfi::td::UniqueElementTriplet, element_id_),
    //                              H5::PredType::NATIVE_UINT16);
    //    h5_element_t.insertMember("value", HOFFSET(vrtlfi::td::UniqueElementTriplet, val_),
    //    H5::PredType::NATIVE_UINT64);
}

H5_MaskReferenceObject_Handler::~H5_MaskReferenceObject_Handler(void)
{
    if (state_ == +MaskReferenceObject_Handler_state_t::MRO_H_FLUSH_PENDING)
    {
        flush();
    }
}

int MaskReferenceObject_Handler_Base::write(std::vector<vrtlfi::td::UniqueElementTriplet> const &in,
                                            uint64_t time_stamp)
{
    int ret_val = 0;
    if (cfg_write_transposed_) // todo: optimize w/ templates
    {
        ret_val = push_triplet_transposed(in, time_stamp);
    }
    else
    {
        ret_val = push_triplet_normal(in, time_stamp);
    }
    if (ret_val == 0)
    {
        meta_.nmb_triplets_flushed_total_ += in.size() + 1;
        if (meta_.nmb_triplets_flushed_total_ >= cfg_rotate_size_)
        {
            // meta_.latest_flushed_stride_offset_ += pending_writes_.size();
            if (ret_val = flush(); ret_val == 0)
            {
                meta_.nmb_triplets_flushed_total_ = 0;
                meta_.dim_needs_update_ = true;
            }
        }
    }
    return ret_val;
}

int MaskReferenceObject_Handler_Base::flush(void)
{
    switch (state_)
    {
    case MaskReferenceObject_Handler_state_t::MRO_H_IO_BUSY:
        [[fallthrough]];
    case MaskReferenceObject_Handler_state_t::UNDEF:
        [[fallthrough]];
    case MaskReferenceObject_Handler_state_t::ERROR:
        LOG_ERROR("MaskReferenceObject_Handler_Base::flush(): Critical ERROR");
        return -1;
    case MaskReferenceObject_Handler_state_t::MRO_H_IDLE:
        LOG_WARNING("MaskReferenceObject_Handler_Base::flush(): But there is nothing to flush!");
        return 0;
    case MaskReferenceObject_Handler_state_t::MRO_H_FLUSH_PENDING:
        [[fallthrough]];
    default:
        LOG_DEBUG("MaskReferenceObject_Handler_Base(): flushing memory to file.");
    }

    int ret_val = 0;
    if (cfg_write_transposed_) // todo: optimize w/ templates
    {
        ret_val = flush_transposed();
    }
    else
    {
        ret_val = flush_normal();
    }
    if (ret_val == 0)
    {
        state_ = MaskReferenceObject_Handler_state_t::MRO_H_IDLE;
        pending_writes_.clear();
    }
    return ret_val;
}

int H5_MaskReferenceObject_Handler::switch_mro_context(std::filesystem::path const &context_path)
{
    /*
     * Open File
     */
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);

    if (!_grouped_dataset_exists(file, context_path))
    {
        return -1;
    }
    h5_data_set_path_ = context_path;
    return 0;
}

bool H5_MaskReferenceObject_Handler::group_exists(std::filesystem::path const &group_path)
{
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);
    return _group_exists(file, group_path);
}

std::vector<std::filesystem::path> H5_MaskReferenceObject_Handler::list_groups(std::filesystem::path const &group_path)
{
    std::vector<std::filesystem::path> rvec;
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);

    if (_group_exists(file, group_path))
    {
        auto group = file.openGroup(group_path.c_str());
        auto oil = get_list_object_infos(group.getId());
        for (const auto &it : oil)
        {
            if (it.second == H5I_GROUP)
            {
                rvec.push_back(it.first);
            }
        }
    }
    return rvec;
}
