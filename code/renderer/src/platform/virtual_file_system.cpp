#include <platform/virtual_file_system.h>

#include <core/material_package.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#if defined(_WIN32)
#include <windows.h>
#elif defined(PLATFORM_ANDROID)
#include <android/asset_manager.h>
#endif

namespace zr {
namespace platform {

namespace {

std::atomic<uint64_t> g_next_vfs_id{1};

bool looks_absolute(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    if (path[0] == '/' || path[0] == '\\') {
        return true;
    }
    return path.size() >= 2 && path[1] == ':';
}

std::string join_root_path(const std::string& root, const std::string& path) {
    if (root.empty()) {
        return path;
    }
    if (looks_absolute(path)) {
        return path;
    }
    std::string result = root;
    if (result.back() != '/' && result.back() != '\\') {
        result += '/';
    }
    if (!path.empty() && (path[0] == '/' || path[0] == '\\')) {
        result += path.substr(1);
    } else {
        result += path;
    }
    return result;
}

#if defined(_WIN32)
std::filesystem::path from_utf8(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    const int wide_length = MultiByteToWideChar(
        CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
    if (wide_length <= 0) {
        return std::filesystem::path(value);
    }
    std::wstring wide(static_cast<size_t>(wide_length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, wide.data(), wide_length);
    wide.resize(static_cast<size_t>(wide_length - 1));
    return std::filesystem::path(wide);
}
#else
std::filesystem::path from_utf8(const std::string& value) {
    return std::filesystem::path(value);
}
#endif

// Thread-local active VFS + process-wide compatibility default VFS. Production
// contexts use VirtualFileSystem::Scope to install their own VFS.
thread_local std::shared_ptr<VirtualFileSystem> t_active_vfs;
std::mutex g_default_vfs_mutex;
std::shared_ptr<VirtualFileSystem> g_default_vfs;

}  // namespace

DirectoryFS::DirectoryFS(std::string root) : _root(std::move(root)) {}

std::string DirectoryFS::resolve_path(const std::string& path) const {
    return join_root_path(_root, path);
}

bool DirectoryFS::is_directory(const std::string& path) const {
    std::error_code ec;
    const auto fs_path = from_utf8(resolve_path(path));
    return std::filesystem::is_directory(fs_path, ec) && !ec;
}

bool DirectoryFS::create_directory(const std::string& path) {
    std::error_code ec;
    const auto fs_path = from_utf8(resolve_path(path));
    if (std::filesystem::create_directory(fs_path, ec)) {
        return true;
    }
    // Match the legacy FileHelper behavior: an existing directory is success.
    return std::filesystem::is_directory(fs_path, ec) && !ec;
}

std::vector<std::string> DirectoryFS::list_files(const std::string& dir) const {
    std::vector<std::string> files;
    std::error_code ec;
    const auto fs_path = from_utf8(resolve_path(dir));
    if (!std::filesystem::is_directory(fs_path, ec) || ec) {
        return files;
    }
    for (std::filesystem::directory_iterator it(fs_path, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || ec) {
            continue;
        }
        const auto name = it->path().filename();
#if defined(_WIN32)
        const std::u8string utf8_name = name.u8string();
        files.emplace_back(reinterpret_cast<const char*>(utf8_name.data()),
                           utf8_name.size());
#else
        files.emplace_back(name.string());
#endif
    }
    std::sort(files.begin(), files.end());
    return files;
}

bool DirectoryFS::read_file(const std::string& path, std::string& out) const {
    out.clear();
    const auto full_path = from_utf8(resolve_path(path));
    std::ifstream file(full_path, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size < 0) {
        return false;
    }
    file.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(size));
    if (size > 0) {
        file.read(out.data(), size);
        if (!file) {
            out.clear();
            return false;
        }
    }
    return true;
}

bool DirectoryFS::write_file(const std::string& path, const std::string& content) const {
    const auto full_path = from_utf8(resolve_path(path));
    std::ofstream file(full_path, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        return false;
    }
    if (!content.empty()) {
        file.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    return file.good();
}

AndroidAssetFS::AndroidAssetFS(void* asset_manager, std::string root)
    : _asset_manager(asset_manager), _root(std::move(root)) {}

std::string AndroidAssetFS::resolve_path(const std::string& path) const {
    std::string resolved = join_root_path(_root, path);
    std::replace(resolved.begin(), resolved.end(), '\\', '/');
    while (!resolved.empty() && resolved.front() == '/') {
        resolved.erase(resolved.begin());
    }
    return resolved;
}

bool AndroidAssetFS::is_directory(const std::string& path) const {
#if defined(PLATFORM_ANDROID)
    if (!_asset_manager) {
        return false;
    }
    const std::string full_path = resolve_path(path);
    AAssetDir* dir = AAssetManager_openDir(
        static_cast<AAssetManager*>(_asset_manager), full_path.c_str());
    if (!dir) {
        return false;
    }
    AAssetDir_close(dir);
    return true;
#else
    (void)path;
    return false;
#endif
}

bool AndroidAssetFS::create_directory(const std::string& path) {
    (void)path;
    return false;
}

std::vector<std::string> AndroidAssetFS::list_files(const std::string& dir) const {
    std::vector<std::string> files;
#if defined(PLATFORM_ANDROID)
    if (!_asset_manager) {
        return files;
    }
    const std::string full_path = resolve_path(dir);
    AAssetDir* asset_dir = AAssetManager_openDir(
        static_cast<AAssetManager*>(_asset_manager), full_path.c_str());
    if (!asset_dir) {
        return files;
    }
    const char* name = nullptr;
    while ((name = AAssetDir_getNextFileName(asset_dir)) != nullptr) {
        files.emplace_back(name);
    }
    AAssetDir_close(asset_dir);
#else
    (void)dir;
#endif
    std::sort(files.begin(), files.end());
    return files;
}

bool AndroidAssetFS::read_file(const std::string& path, std::string& out) const {
    out.clear();
#if defined(PLATFORM_ANDROID)
    if (!_asset_manager) {
        return false;
    }
    const std::string full_path = resolve_path(path);
    AAsset* asset = AAssetManager_open(
        static_cast<AAssetManager*>(_asset_manager), full_path.c_str(),
        AASSET_MODE_BUFFER);
    if (!asset) {
        return false;
    }
    const off_t buf_len = AAsset_getLength(asset);
    if (buf_len < 0) {
        AAsset_close(asset);
        return false;
    }
    out.resize(static_cast<size_t>(buf_len));
    if (buf_len > 0) {
        const int read = AAsset_read(asset, out.data(), buf_len);
        if (read < 0) {
            AAsset_close(asset);
            out.clear();
            return false;
        }
    }
    AAsset_close(asset);
    return true;
#else
    (void)path;
    return false;
#endif
}

bool AndroidAssetFS::write_file(const std::string& path,
                                const std::string& content) const {
    (void)path;
    (void)content;
    return false;
}

VirtualFileSystem::VirtualFileSystem(std::shared_ptr<FileSystem> backend)
    : _backend(std::move(backend)), _id(g_next_vfs_id.fetch_add(1)) {
    if (!_backend) {
        _backend = std::make_shared<DirectoryFS>(std::string());
    }
}

VirtualFileSystem::~VirtualFileSystem() = default;

bool VirtualFileSystem::is_directory(const std::string& path) const {
    return _backend && _backend->is_directory(path);
}

bool VirtualFileSystem::create_directory(const std::string& path) {
    return _backend && _backend->create_directory(path);
}

std::vector<std::string> VirtualFileSystem::list_files(const std::string& dir) const {
    return _backend ? _backend->list_files(dir) : std::vector<std::string>{};
}

bool VirtualFileSystem::try_load_content(const std::string& path,
                                         std::string& out) const {
    return _backend && _backend->read_file(path, out);
}

std::string VirtualFileSystem::load_content(const char* path) const {
    std::string out;
    if (!path) {
        return out;
    }
    try_load_content(path, out);
    return out;
}

std::vector<std::string> VirtualFileSystem::get_lines_from_file(const char* file_path) const {
    std::vector<std::string> lines;
    if (!file_path) {
        return lines;
    }
    std::string content = load_content(file_path);
    std::stringbuf string_buf(content);
    std::istream is(&string_buf);
    while (is.peek() != -1) {
        std::string line;
        std::istream::sentry se(is, true);
        std::streambuf* sb = is.rdbuf();
        if (se) {
            bool terminal = false;
            while (!terminal) {
                int c = sb->sbumpc();
                switch (c) {
                    case '\n':
                        terminal = true;
                        break;
                    case '\r':
                        if (sb->sgetc() == '\n') {
                            sb->sbumpc();
                        }
                        terminal = true;
                        break;
                    case EOF:
                        if (line.empty()) {
                            is.setstate(std::ios::eofbit);
                        }
                        terminal = true;
                        break;
                    default:
                        line += static_cast<char>(c);
                }
            }
        }
        if (!line.empty()) {
            lines.emplace_back(line);
        }
    }
    return lines;
}

bool VirtualFileSystem::write_file(const std::string& path,
                                   const std::string& content) const {
    return _backend && _backend->write_file(path, content);
}

std::string VirtualFileSystem::resolve_path(const std::string& path) const {
    return _backend ? _backend->resolve_path(path) : path;
}

core::MaterialPackageCache& VirtualFileSystem::material_package_cache() {
    if (!_package_cache) {
        _package_cache = std::make_shared<core::MaterialPackageCache>();
    }
    return *_package_cache;
}

core::MaterialPackageCache& VirtualFileSystem::material_package_cache() const {
    return const_cast<VirtualFileSystem*>(this)->material_package_cache();
}

std::string VirtualFileSystem::get_dir_name_from_path(const std::string& path) {
    size_t pos = path.find_last_of("/");
    pos = (pos == std::string::npos) ? path.find_last_of("\\") : pos;
    if (pos == std::string::npos) {
        return std::string();
    }
    return path.substr(0, pos + 1);
}

std::shared_ptr<VirtualFileSystem> VirtualFileSystem::create(
    void* asset_manager, const std::string& asset_root) {
#if defined(PLATFORM_ANDROID)
    if (asset_manager) {
        return std::make_shared<VirtualFileSystem>(
            std::make_shared<AndroidAssetFS>(asset_manager, asset_root));
    }
#endif
    (void)asset_manager;
    return std::make_shared<VirtualFileSystem>(
        std::make_shared<DirectoryFS>(asset_root));
}

std::shared_ptr<VirtualFileSystem> VirtualFileSystem::active() {
    if (t_active_vfs) {
        return t_active_vfs;
    }
    return default_vfs();
}

std::shared_ptr<VirtualFileSystem> VirtualFileSystem::default_vfs() {
    std::lock_guard<std::mutex> lock(g_default_vfs_mutex);
    if (!g_default_vfs) {
        g_default_vfs = std::make_shared<VirtualFileSystem>(
            std::make_shared<DirectoryFS>(std::string()));
    }
    return g_default_vfs;
}

void VirtualFileSystem::set_default_vfs(std::shared_ptr<VirtualFileSystem> vfs) {
    std::lock_guard<std::mutex> lock(g_default_vfs_mutex);
    g_default_vfs = std::move(vfs);
}

void VirtualFileSystem::reset_default_vfs() {
    std::lock_guard<std::mutex> lock(g_default_vfs_mutex);
    g_default_vfs.reset();
}

VirtualFileSystem::Scope::Scope(std::shared_ptr<VirtualFileSystem> vfs)
    : _previous(t_active_vfs) {
    t_active_vfs = std::move(vfs);
}

VirtualFileSystem::Scope::~Scope() {
    t_active_vfs = std::move(_previous);
}

}  // namespace platform
}  // namespace zr
