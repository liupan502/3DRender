//
// Created by zhida.ji1 on 2022/8/23.
//
#include <utils/file_helper.h>
#include <platform/virtual_file_system.h>

#include <string>
#include <vector>

using namespace zr::utils;

#ifdef PLATFORM_ANDROID
AAssetManager* FileHelper::asset_mgr = nullptr;
#endif
std::string FileHelper::assert_base_dir = "";

namespace {

void rebuild_default_vfs() {
    void* asset_manager = nullptr;
#ifdef PLATFORM_ANDROID
    asset_manager = FileHelper::asset_mgr;
#endif
    zr::platform::VirtualFileSystem::set_default_vfs(
        zr::platform::VirtualFileSystem::create(asset_manager,
                                                FileHelper::assert_base_dir));
}

}  // namespace

void FileHelper::set_assert_base_dir(const std::string& dir) {
    FileHelper::assert_base_dir = dir;
    rebuild_default_vfs();
}

void FileHelper::set_asset_manager(void* asset_manager) {
#ifdef PLATFORM_ANDROID
    FileHelper::asset_mgr = static_cast<AAssetManager*>(asset_manager);
#else
    (void)asset_manager;
#endif
    rebuild_default_vfs();
}

std::shared_ptr<zr::platform::VirtualFileSystem> FileHelper::vfs() {
    return zr::platform::VirtualFileSystem::active();
}

bool FileHelper::is_directory(const std::string& path) {
    auto fs = vfs();
    return fs && fs->is_directory(path);
}

bool FileHelper::create_directory(const std::string& path) {
    auto fs = vfs();
    return fs && fs->create_directory(path);
}

std::vector<std::string> FileHelper::list_files(const std::string& dir) {
    auto fs = vfs();
    return fs ? fs->list_files(dir) : std::vector<std::string>{};
}

bool FileHelper::try_load_content(const std::string& path, std::string& out) {
    auto fs = vfs();
    if (!fs) {
        out.clear();
        return false;
    }
    return fs->try_load_content(path, out);
}

std::string FileHelper::load_content(const char* path) {
    auto fs = vfs();
    return fs ? fs->load_content(path) : std::string();
}

std::vector<std::string> FileHelper::get_lines_from_file(const char* file_path) {
    auto fs = vfs();
    return fs ? fs->get_lines_from_file(file_path)
              : std::vector<std::string>{};
}

std::string FileHelper::get_dir_name_from_path(const std::string& path) {
    return zr::platform::VirtualFileSystem::get_dir_name_from_path(path);
}
