// SPDX-License-Identifier: Apache-2.0
// Copyright 2023 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file h5_helper.hpp
/// @date 2023-09-06
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "util/h5_helper.hpp"

std::string get_linear_path(std::filesystem::path::iterator const &from, std::filesystem::path::const_iterator &until)
{
    std::string linear_path = "";
    std::filesystem::path::iterator iter = from;
    do
    {
        linear_path += "/";
        linear_path += *iter;
    } while (iter++ != until);

    return linear_path;
}

std::list<std::pair<std::string, H5I_type_t>> get_list_object_infos(hid_t hid)
{
    std::list<std::pair<std::string, H5I_type_t>> entries{};
    auto file_info = [](hid_t loc_id, const char *name, const H5L_info2_t *linfo, void *opdata) -> int
    {
        auto entries_p = reinterpret_cast<std::list<std::pair<std::string, H5I_type_t>> *>(opdata);
        entries_p->push_back({ name, H5Iget_type(loc_id) });
        return 0;
    };
    herr_t idx = H5Literate(hid, H5_INDEX_NAME, H5_ITER_INC, NULL, file_info, &entries);
    return entries;
}

int _generate_path_recursively(H5::H5File &open_file, std::filesystem::path const &h5_group_path)
{
    auto path_iter = h5_group_path.begin();
    auto path_iter_max = h5_group_path.end();
    hid_t hid = open_file.getId();
    std::unique_ptr<H5::Group> group_ptr{ nullptr }; // smart to make sure it gets deleted
    while (path_iter != path_iter_max)
    {
        auto linear_path = get_linear_path(h5_group_path.begin(), path_iter);
        auto entries = get_list_object_infos(hid);
        bool found_group = false;
        for (const auto &it : entries)
        {
            fivp::util::logging::LOG_DEBUG("object_name[", it.first, "] H5I_type_t[", std::to_string(it.second), "]");
            if (it.first == *path_iter)
            {
                found_group = true;
                break;
            }
        }
        if (!found_group)
        {
            fivp::util::logging::LOG_DEBUG("H5_*::flush() - create new group[", linear_path, "]");
            group_ptr.reset(new H5::Group(open_file.createGroup(linear_path.c_str())));
            hid = group_ptr->getId();
        }
        else
        {
            group_ptr.reset(new H5::Group(open_file.openGroup(linear_path.c_str())));
            hid = group_ptr->getId();
        }
        ++path_iter;
    }

    return 0;
}

bool _group_exists(H5::H5File &open_file, std::filesystem::path const &h5_group_path)
{
    auto path_iter = h5_group_path.begin();
    auto path_iter_max = h5_group_path.end();
    hid_t hid = open_file.getId();
    std::unique_ptr<H5::Group> group_ptr{ nullptr }; // smart to make sure it gets deleted
    while (path_iter != path_iter_max)
    {
        auto linear_path = get_linear_path(h5_group_path.begin(), path_iter);
        auto entries = get_list_object_infos(hid);
        bool found_group = false;
        for (const auto &it : entries)
        {
            fivp::util::logging::LOG_DEBUG("object_name[", it.first, "] H5I_type_t[", std::to_string(it.second), "]");
            if (it.first == *path_iter)
            {
                found_group = true;
                break;
            }
        }
        if (found_group)
        {
            group_ptr.reset(new H5::Group(open_file.openGroup(linear_path.c_str())));
            hid = group_ptr->getId();
        }
        else
        {
            return false;
        }
        ++path_iter;
    }
    return true;
}

bool _grouped_dataset_exists(H5::H5File &open_file, std::filesystem::path const &h5_dataset_path)
{
    auto data_set_iter = h5_dataset_path.end(); // now points to the EOL
    --data_set_iter;                            // now points to the DATASET
    auto last_group_iter = data_set_iter;
    --last_group_iter; // now points to the GROUP containing DATASET
    auto linear_path = get_linear_path(h5_dataset_path.begin(), last_group_iter);
    auto group = open_file.openGroup(linear_path.c_str());
    auto hid = group.getId();

    auto entries = get_list_object_infos(hid);
    bool found_dataset = false;
    for (const auto &it : entries)
    {
        fivp::util::logging::LOG_DEBUG("object_name[", it.first, "] H5I_type_t[", std::to_string(it.second), "]");
        if ((it.first == *data_set_iter) && ((it.second == H5I_DATASET) || (it.second == H5I_GROUP /* I have no idea why, but for whatever reason datasets constructed by this class are identified as "GROUPS" by the hdf5 library*/)))
        {
            found_dataset = true;
            break;
        }
    }
    return found_dataset;
}
