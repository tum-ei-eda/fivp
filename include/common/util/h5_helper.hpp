// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_dataset_helper.hpp
/// @date 2023-09-06
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_UTIL_H5_DATASET_HELPER_HPP__
#define __COMMON_UTIL_H5_DATASET_HELPER_HPP__

#include <H5Cpp.h>

#include <filesystem>
#include "util/logging.hpp"
#include "util/types.hpp"

int _generate_path_recursively(H5::H5File &open_file, std::filesystem::path const &h5_group_path);
bool _group_exists(H5::H5File &open_file, std::filesystem::path const &h5_group_path);
bool _grouped_dataset_exists(H5::H5File &open_file, std::filesystem::path const &h5_dataset_path);
std::list<std::pair<std::string, H5I_type_t>> get_list_object_infos(hid_t hid);

namespace fivp
{
namespace util
{

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class MaskReferenceObject_Handler
template <typename base_type_t>
class H5_DatasetHelper
{
    H5::CompType h5_element_t_{ sizeof(base_type_t) };

    struct meta_data_helper
    {
        bool dim_needs_update_{ true };
    } meta_;

  protected:
    std::vector<base_type_t> pending_writes_;

    const std::filesystem::path cfg_fpath_; ///< h5 file path
    const std::filesystem::path cfg_gpath_; ///< h5 group path
    const std::string cfg_ds_name_;
    const bool cfg_trunc_file_;
    const bool cfg_auto_flush_;
    const size_t cfg_auto_flush_rotate_size_;

    H5_DatasetHelper_state_t state_{ H5_DatasetHelper_state_t::MRO_H_IDLE };

    bool group_exists(std::filesystem::path const &group_path);

  public:
    H5_DatasetHelper_state_t get_state(void) const { return state_; }

    std::vector<hsize_t> get_shape(void);
    int read(base_type_t &out, size_t offset);
    std::vector<base_type_t> read_multiple(size_t offset, size_t len);
    int write(base_type_t const &in);
    int flush(void);

    int init_base_element_type(std::function<int(H5::CompType &)> init) { return init(h5_element_t_); }

    H5_DatasetHelper(std::filesystem::path const &fpath, std::filesystem::path const &gpath, std::string const &ds_name,
                     bool trunc_file = false, bool auto_flush = true, size_t max_len_before_flush = 0x1000000);

    virtual ~H5_DatasetHelper(void);
};

template <typename base_type_t>
bool H5_DatasetHelper<base_type_t>::group_exists(std::filesystem::path const &group_path)
{
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);
    return _group_exists(file, group_path);
}

template <typename base_type_t>
std::vector<hsize_t> H5_DatasetHelper<base_type_t>::get_shape(void)
{
    const int RANK = 1;
    // std::lock_guard<std::mutex> lock(mu_);
    auto state_entry = get_state();
    state_ = H5_DatasetHelper_state_t::MRO_H_IO_BUSY;

    /*
     * Open File readonly
     */
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);
    /*
     * Open the exisiting specified dataset in the file.
     */
    H5::DataSet dataset = file.openDataSet((cfg_gpath_ / cfg_ds_name_).c_str());
    /*
     * Get filespace for rank and dimension
     */
    H5::DataSpace filespace = dataset.getSpace();
    /*
     * Get number of dimensions in the file dataspace
     */
    const int rank = filespace.getSimpleExtentNdims();
    /*
     * Get and print the dimension sizes of the file dataspace
     */
    hsize_t dims[rank]; // dataset dimensions

    auto R = filespace.getSimpleExtentDims(dims);
    std::vector<hsize_t> ret = {};
    for (int i = 0; i < R; ++i)
        ret.push_back(dims[i]);

    return ret;
}

template <typename base_type_t>
std::vector<base_type_t> H5_DatasetHelper<base_type_t>::read_multiple(size_t offset, size_t len)
{
    const int RANK = 1;
    // std::lock_guard<std::mutex> lock(mu_);
    auto state_entry = get_state();
    state_ = H5_DatasetHelper_state_t::MRO_H_IO_BUSY;
    /*
     * Open File readonly
     */
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);
    /*
     * Open the exisiting specified dataset in the file.
     */
    H5::DataSet dataset = file.openDataSet((cfg_gpath_ / cfg_ds_name_).c_str());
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
    hsize_t dims[1]; // dataset dimensions
    rank = filespace.getSimpleExtentDims(dims);
    util::logging::LOG_DEBUG("H5_*::read() dataset rank = ", std::to_string(rank), ", dimensions ",
                             std::to_string(dims[0]));

    // H5::DataSpace fspace = dataset.getSpace();
    hsize_t offset_[1] = { offset }; // strided access but always read full stride
    hsize_t dims_[1] = { len }; // dims[0] - offset };    /* data1 dimensions */ // TODO: not sure if this is correct...
    filespace.selectHyperslab(H5S_SELECT_SET, dims_, offset_);
    /*
     * Read the data to the hyperslab.
     */
    H5::DataSpace mspace(RANK, dims_);

    std::vector<base_type_t> out;
    out.resize(len);
    dataset.read(out.data(), h5_element_t_, mspace, filespace);
    // dataset.read(out.data(), h5_element_t_);//, mspace, filespace);

    state_ = state_entry; // restore state
    return std::move(out);
}

template <typename base_type_t>
int H5_DatasetHelper<base_type_t>::read(base_type_t &out, size_t offset)
{
    const int RANK = 1;
    // std::lock_guard<std::mutex> lock(mu_);
    auto state_entry = get_state();
    state_ = H5_DatasetHelper_state_t::MRO_H_IO_BUSY;

    /*
     * Open File readonly
     */
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDONLY);
    /*
     * Open the exisiting specified dataset in the file.
     */
    H5::DataSet dataset = file.openDataSet((cfg_gpath_ / cfg_ds_name_).c_str());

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
    hsize_t dims[1]; // dataset dimensions
    rank = filespace.getSimpleExtentDims(dims);
    util::logging::LOG_DEBUG("H5_*::read() dataset rank = ", std::to_string(rank), ", dimensions ",
                             std::to_string(dims[0]));

    H5::DataSpace fspace = dataset.getSpace();
    hsize_t offset_[1] = { offset }; // strided access but always read full stride
    hsize_t dims_[1] = { 1 }; // dims[0] - offset };    /* data1 dimensions */ // TODO: not sure if this is correct...
    fspace.selectHyperslab(H5S_SELECT_SET, dims_, offset_);
    /*
     * Read the data to the hyperslab.
     */
    H5::DataSpace mspace(RANK, dims_);
    dataset.read(&out, h5_element_t_, mspace, fspace);

    state_ = state_entry; // restore state
    return 0;
}

template <typename base_type_t>
int H5_DatasetHelper<base_type_t>::write(base_type_t const &in)
{
    pending_writes_.push_back(in);
    state_ = H5_DatasetHelper_state_t::MRO_H_FLUSH_PENDING;
    if (cfg_auto_flush_ && (pending_writes_.size() >= cfg_auto_flush_rotate_size_))
    {
        return flush();
    }
    return 0;
}

template <typename base_type_t>
int H5_DatasetHelper<base_type_t>::flush(void)
{
    if (pending_writes_.empty())
    {
        return 0;
    }

    const int RANK = 1;
    auto state_entry = get_state();
    state_ = H5_DatasetHelper_state_t::MRO_H_IO_BUSY;

    auto dataset_path = cfg_gpath_ / cfg_ds_name_;

    bool ds_exists = false; // to work around not created ds but non-truncated files
    if (true)
    {
        auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);
        if (!_group_exists(file, cfg_gpath_))
        {
            _generate_path_recursively(file, cfg_gpath_);
        }
        ds_exists = _grouped_dataset_exists(file, dataset_path);
    }

    if (cfg_trunc_file_ || !ds_exists)
    {
        auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);

        if (!ds_exists)
        {
            /*
             * Create the data space with unlimited dimensions.
             */
            hsize_t dims[1] = { pending_writes_.size() };
            hsize_t maxdims[1] = { H5S_UNLIMITED };
            H5::DataSpace initial_ds(RANK, dims, maxdims);
            /*
             * Modify dataset creation properties, i.e. enable chunking.
             */
            H5::DSetCreatPropList cparms;
            hsize_t chunk_dims[2] = { 1024 };
            cparms.setChunk(RANK, chunk_dims);
            /*
             * Set fill value for the dataset
             */
            base_type_t fill_val{}; // use default
            cparms.setFillValue(h5_element_t_, &fill_val);
            /*
             * Create a new dataset within the file using cparms creation properties.
             */
            H5::DataSet dataset = file.createDataSet(dataset_path.c_str(), h5_element_t_, initial_ds, cparms);
            util::logging::LOG_DEBUG("H5_*::flush() - DataSet [", dataset_path.c_str(),
                                     "] does not exist. Creating it.");
            meta_.dim_needs_update_ = false;
        }
        else
        {
            util::logging::LOG_DEBUG("H5_*::flush() - DataSet [", dataset_path.string(), "] already exists.");
            meta_.dim_needs_update_ = true;
        }
    }
    /*
     * Open File (opening and closing files does not seem intuitive, but since we flush only at some times this is more
     * stable)
     */
    auto file = H5::H5File(cfg_fpath_.c_str(), H5F_ACC_RDWR);
    /*
     * Open the exisiting specified dataset in the file.
     */
    H5::DataSet dataset = file.openDataSet(dataset_path.c_str());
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
    hsize_t dims_[1]; // dataset dimensions
    rank = filespace.getSimpleExtentDims(dims_);
    util::logging::LOG_DEBUG("H5_*::flush() dataset rank = ", std::to_string(rank), ", dimensions ",
                             std::to_string(dims_[0]));

    /*
     * Extend the dataset. This call assures that dataset is extended by the newly flushed length.
     */
    size_t existing_stride_size = 0;
    if (meta_.dim_needs_update_)
    {
        existing_stride_size = dims_[0];
        hsize_t size[1];
        size[0] = existing_stride_size + pending_writes_.size();
        dataset.extend(size);
        meta_.dim_needs_update_ = false;
    }

    // for (int i = 0; i < pending_writes_.size(); ++i)
    //{
    // auto const &stride = pending_writes_[i];
    /*
     * Select a hyperslab.
     */
    H5::DataSpace fspace = dataset.getSpace();
    hsize_t offset[1];
    offset[0] = existing_stride_size;
    hsize_t dims[1] = { pending_writes_.size() }; /* data1 dimensions */
    fspace.selectHyperslab(H5S_SELECT_SET, dims, offset);
    util::logging::LOG_DEBUG("H5*::flush() offset[", std::to_string(offset[0]), "]", ", dimensions ",
                             std::to_string(dims[0]));
    /*
     * Write the data to the hyperslab.
     */
    H5::DataSpace mspace(RANK, dims);

    dataset.write(pending_writes_.data(), h5_element_t_, mspace, fspace);
    //}
    pending_writes_.clear();

    state_ = H5_DatasetHelper_state_t::MRO_H_IDLE; // restore state
    return 0;
}

template <typename base_type_t>
H5_DatasetHelper<base_type_t>::H5_DatasetHelper(std::filesystem::path const &fpath, std::filesystem::path const &gpath,
                                                std::string const &ds_name, bool trunc_file, bool auto_flush,
                                                size_t max_len_before_flush)
    : cfg_fpath_(fpath)
    , cfg_gpath_(gpath)
    , cfg_ds_name_(ds_name)
    , cfg_trunc_file_(trunc_file)
    , cfg_auto_flush_(auto_flush)
    , cfg_auto_flush_rotate_size_(max_len_before_flush)
{
}

template <typename base_type_t>
H5_DatasetHelper<base_type_t>::~H5_DatasetHelper(void)
{
    if (cfg_auto_flush_ && (state_ == +H5_DatasetHelper_state_t::MRO_H_FLUSH_PENDING))
    {
        if (auto ret = flush())
        {
            util::logging::LOG_ERROR("ERROR: H5 Flush to File!");
        }
    }
}
} // namespace util
} // namespace fivp

#endif //
