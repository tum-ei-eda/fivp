// SPDX-License-Identifier: Apache-2.0
// Copyright 2024 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file diff_io.hpp
/// @date 2024-07-25
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_DIFF_DIFF_IO_HPP__
#define __COMMON_DIFF_DIFF_IO_HPP__

#include "targetdictionary.hpp"
#include "util/types.hpp"

#include <mutex>
#include <vector>
#include <list>
#include <filesystem>

#include <H5Cpp.h>

BETTER_ENUM(Diff_IO_Handler_state_t, int,
            ERROR = -1 ///< The Handler is in unrecoverable error state. Don't use!
            ,
            UNDEF = 0 ///< This is a generic and should be treated as a Generic error
            ,
            IDLE = 1 ///< The Diff-IO handler is ready for any action
            ,
            FLUSH_PENDING ///< The Diff-IO handler is not busy but there is data pending to be written to the database
            ,
            IO_BUSY ///< The Diff-IO handler is currently busy accessing the Diff data base
)

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class Diff_IO_Handler_Base
class Diff_IO_Handler_Base
{
  protected:
    typedef struct vardiff_t
    {
        std::size_t time_;
        std::size_t dhash_;
        std::vector<vrtlfi::td::UniqueElementTriplet> vec_;
        hvl_t h5_vec_handle_;
        vardiff_t(std::size_t time, std::size_t dhash, std::vector<vrtlfi::td::UniqueElementTriplet> &&vec)
            : time_{ time }
            , dhash_{ dhash }
            , vec_{ std::move(vec) }
            , h5_vec_handle_{ vec_.size(), vec_.data() }
        {
        }
    } vardiff_t;
    // std::list<std::vector<vrtlfi::td::UniqueElementTriplet>> data_{};
    // std::list<std::array<std::size_t, 3>> dict_{};
    // std::vector<hvl_t> varlen_spec_{};
    std::vector<vardiff_t> data_{};

    const std::filesystem::path cfg_fpath_;

    std::mutex mu_;
    struct meta_data_helper
    {
        std::size_t max_triplet_{ 0 };
        bool dim_needs_update_{ true };
        std::size_t nmb_triplets_flushed_total_{ 0 };
    } meta_;

    Diff_IO_Handler_state_t state_{ Diff_IO_Handler_state_t::IDLE };
    // MaskReferenceObject_type type_;
    virtual int push(std::size_t diff_hash, std::vector<vrtlfi::td::UniqueElementTriplet> &&inm, uint64_t time_stamp)
    {
        return -1;
    }
    virtual int flush(void) = 0;

  public:
    virtual bool group_exists(std::filesystem::path const &group_path) = 0;

    Diff_IO_Handler_state_t get_state(void) const { return state_; }

    int write(std::size_t diff_hash, std::vector<vrtlfi::td::UniqueElementTriplet> &&in, uint64_t time_stamp);

    Diff_IO_Handler_Base(std::filesystem::path const &fpath)
        : cfg_fpath_(fpath)
    {
    }

    virtual ~Diff_IO_Handler_Base(void) = default;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class Diff_IO_Handler
class Diff_IO_Handler final : public Diff_IO_Handler_Base
{
    std::filesystem::path group_path_;
    std::string const dataset_name_;

  protected:
    int push(std::size_t diff_hash, std::vector<vrtlfi::td::UniqueElementTriplet> &&inm, uint64_t time_stamp) override;
    int flush(void) override;

  public:
    bool group_exists(std::filesystem::path const &group_path) override;

    int init(void);
    Diff_IO_Handler(std::filesystem::path const &fpath, std::filesystem::path const group_path,
                    std::string const &dataset_name);
    virtual ~Diff_IO_Handler(void);
};

#endif // __COMMON_DIFF_DIFF_IO_HPP__
