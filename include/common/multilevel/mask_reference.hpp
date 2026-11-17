// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file mask_reference.hpp
/// @date 2023-08-28
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __COMMON_MULTILEVEL_MASK_REFERENCE_HPP__
#define __COMMON_MULTILEVEL_MASK_REFERENCE_HPP__

#include "targetdictionary.hpp"
#include "util/types.hpp"

#include <mutex>
#include <vector>
#include <list>
#include <filesystem>

// #include <H5Cpp.h>

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \brief write mask reference object (MRO) to file system tree
int fs_write_mask_reference_object(std::list<vrtlfi::td::UniqueElementTriplet> const &mro,
                                   const std::filesystem::path &mro__sim_cycle__path,
                                   const std::filesystem::path &mro__sim_cycle__target__path,
                                   const std::filesystem::path &mro__sim_cycle__target__bit__path,
                                   unsigned long long orig_inj_cycle);
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \brief write mask reference object (MRO) to File System binary object
std::list<vrtlfi::td::UniqueElementTriplet> fs_read_mask_reference_object(std::filesystem::path const &fpath);
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \brief compare two mask reference objects (takes unsorted lists)
/// \param A first MRO
/// \param B second MRO
/// \return 1 if A=B for all their elements, 0 if A\B!={} and B\A!={} (A not in B and B not in A), -1 if A\B={} but
/// B\A!={} (A in B but B not in A), -2 if B\A={} but A\B!={} (B in A but A not in B)
template <typename a_std_container_t, typename b_std_container_t>
int compare_mros(a_std_container_t const &A, b_std_container_t const &B)
{
    {
        bool a_in_b = true, b_in_a = true;
        for (const auto &a : A)
        {
            auto found = std::find_if(
                B.begin(), B.end(), [&a](auto const &b)
                { return (a.target_id_ == b.target_id_) && (a.element_id_ == b.element_id_) && (a.val_ == b.val_); });
            if (found == B.end())
            {
                a_in_b = false;
                break;
            }
        }
        for (const auto &b : B)
        {
            auto found = std::find_if(
                A.begin(), A.end(), [&b](auto const &a)
                { return (b.target_id_ == a.target_id_) && (b.element_id_ == a.element_id_) && (b.val_ == a.val_); });
            if (found == A.end())
            {
                b_in_a = false;
                break;
            }
        }
        if (a_in_b && b_in_a)
        {
            return 1;
        }
        else if (a_in_b)
        {
            return -1;
        }
        else if (b_in_a)
        {
            return -2;
        }
        return 0;
    }
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class MaskReferenceObject_Handler
class MaskReferenceObject_Handler_Base
{
  protected:
    std::vector<std::vector<vrtlfi::td::UniqueElementTriplet>> pending_writes_;
    std::map<std::string, std::vector<vrtlfi::td::UniqueElementTriplet>> read_lookup_cash_;
    std::map<std::string, std::pair<size_t, std::vector<vrtlfi::td::UniqueElementTriplet>::iterator>>
        read_lookup_iterator_cash_{}; ///< timestamps, the value type within the zero stride, mostly is a growing
                                      ///< number. For very large MRO lists inside the HDF5 we will have bad performance
                                      ///< when iterating for a needed timestamp through the from start until found
                                      ///< timestamp. If we store the last looked up iterator for cash_read, we can
                                      ///< reduce the complexity by a lot in case the next lookup is a positive
                                      ///< increment from the last

    const std::filesystem::path cfg_fpath_;
    const bool cfg_trunc_file_;
    const bool cfg_write_transposed_;
    const size_t cfg_rotate_size_;

    std::mutex mu_;
    struct meta_data_helper
    {
        uint16_t max_triplet_{ 0 };
        bool dim_needs_update_{ true };
        size_t nmb_triplets_flushed_total_{ 0 };
    } meta_;

    MaskReferenceObject_Handler_state_t state_{ MaskReferenceObject_Handler_state_t::MRO_H_IDLE };
    // MaskReferenceObject_type type_;
    virtual int push_triplet_transposed(std::vector<vrtlfi::td::UniqueElementTriplet> const &in, uint64_t time_stamp)
    {
        return -1;
    }
    virtual int flush_transposed(void) { return -1; }
    virtual int push_triplet_normal(std::vector<vrtlfi::td::UniqueElementTriplet> const &in, uint64_t time_stamp)
    {
        return -1;
    }
    virtual int flush_normal(void) { return -1; };

  public:
    virtual bool group_exists(std::filesystem::path const &group_path) = 0;
    virtual std::vector<std::filesystem::path> list_groups(std::filesystem::path const &group_path) = 0;

    virtual int switch_mro_context(std::filesystem::path const &context_path) = 0;

    MaskReferenceObject_Handler_state_t get_state(void) const { return state_; }

    int write(std::vector<vrtlfi::td::UniqueElementTriplet> const &in, uint64_t time_stamp);
    int flush(void);

    virtual uint64_t read(std::vector<vrtlfi::td::UniqueElementTriplet> &out, uint64_t time_stamp) = 0;

    MaskReferenceObject_Handler_Base(std::filesystem::path const &fpath, bool trunc_file = false,
                                     bool write_transposed = true, size_t max_len_before_flush = 0x1000)
        : cfg_fpath_(fpath)
        , cfg_trunc_file_(trunc_file)
        , cfg_write_transposed_(write_transposed)
        , cfg_rotate_size_(max_len_before_flush)
    {
    }

    virtual ~MaskReferenceObject_Handler_Base(void) = default;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// \class H5_MaskReferenceObject_Handler
class H5_MaskReferenceObject_Handler final : public MaskReferenceObject_Handler_Base
{
    // H5::CompType h5_element_t;
    // H5::H5File h5_file_;
    std::filesystem::path h5_data_set_path_;

  protected:
    int push_triplet_transposed(std::vector<vrtlfi::td::UniqueElementTriplet> const &in, uint64_t time_stamp) override;
    int flush_transposed(void) override;
    int push_triplet_normal(std::vector<vrtlfi::td::UniqueElementTriplet> const &in, uint64_t time_stamp) override;
    int flush_normal(void) override;

  public:
    bool group_exists(std::filesystem::path const &group_path) override;
    std::vector<std::filesystem::path> list_groups(std::filesystem::path const &group_path) override;

    int switch_mro_context(std::filesystem::path const &context_path);

    uint64_t read(std::vector<vrtlfi::td::UniqueElementTriplet> &out, uint64_t time_stamp) override;

    int init(void);
    H5_MaskReferenceObject_Handler(std::filesystem::path const &fpath, std::filesystem::path const &h5_data_set_path,
                                   bool trunc_file = true, bool write_transposed = true,
                                   size_t max_len_before_flush = 10000);
    virtual ~H5_MaskReferenceObject_Handler(void);
};

#endif // __COMMON_MULTILEVEL_MASK_REFERENCE_HPP__
