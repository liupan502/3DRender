#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace zr {
namespace core {
class MaterialPackageCache;
}

namespace platform {

/// Backend file system used by the VirtualFileSystem. Paths passed to these
/// methods are relative to the backend root (or absolute where the backend
/// supports it).
class FileSystem {
public:
    virtual ~FileSystem() = default;

    virtual bool is_directory(const std::string& path) const = 0;
    virtual bool create_directory(const std::string& path) = 0;
    virtual std::vector<std::string> list_files(const std::string& dir) const = 0;
    virtual bool read_file(const std::string& path, std::string& out) const = 0;
    virtual bool write_file(const std::string& path, const std::string& content) const = 0;
    virtual std::string resolve_path(const std::string& path) const = 0;
};

/// Desktop file system rooted at a directory.
class DirectoryFS final : public FileSystem {
public:
    explicit DirectoryFS(std::string root);

    bool is_directory(const std::string& path) const override;
    bool create_directory(const std::string& path) override;
    std::vector<std::string> list_files(const std::string& dir) const override;
    bool read_file(const std::string& path, std::string& out) const override;
    bool write_file(const std::string& path, const std::string& content) const override;
    std::string resolve_path(const std::string& path) const override;

    const std::string& root() const { return _root; }

private:
    std::string _root;
};

/// Android asset-manager file system. On non-Android builds the backend is
/// compiled as a safe read-only stub so shared code paths stay consistent.
class AndroidAssetFS final : public FileSystem {
public:
    AndroidAssetFS(void* asset_manager, std::string root = {});

    bool is_directory(const std::string& path) const override;
    bool create_directory(const std::string& path) override;
    std::vector<std::string> list_files(const std::string& dir) const override;
    bool read_file(const std::string& path, std::string& out) const override;
    bool write_file(const std::string& path, const std::string& content) const override;
    std::string resolve_path(const std::string& path) const override;

    void* asset_manager() const { return _asset_manager; }
    const std::string& root() const { return _root; }

private:
    void* _asset_manager{nullptr};
    std::string _root;
};

/// Per-context virtual file system. Owns its backend and a material package
/// cache scoped to this VFS instance. Production paths resolve through a VFS
/// owned by the renderer/asset runtime; the static helpers exist only as a
/// compatibility facade for legacy FileHelper callers.
class VirtualFileSystem {
public:
    explicit VirtualFileSystem(std::shared_ptr<FileSystem> backend);
    ~VirtualFileSystem();

    VirtualFileSystem(const VirtualFileSystem&) = delete;
    VirtualFileSystem& operator=(const VirtualFileSystem&) = delete;

    uint64_t id() const { return _id; }
    const std::shared_ptr<FileSystem>& backend() const { return _backend; }

    bool is_directory(const std::string& path) const;
    bool create_directory(const std::string& path);
    std::vector<std::string> list_files(const std::string& dir) const;
    bool try_load_content(const std::string& path, std::string& out) const;
    std::string load_content(const char* path) const;
    std::vector<std::string> get_lines_from_file(const char* path) const;
    bool write_file(const std::string& path, const std::string& content) const;
    std::string resolve_path(const std::string& path) const;

    core::MaterialPackageCache& material_package_cache();
    core::MaterialPackageCache& material_package_cache() const;

    static std::string get_dir_name_from_path(const std::string& path);

    /// Create the platform-appropriate VFS. On Android a non-null asset
    /// manager selects AndroidAssetFS; otherwise DirectoryFS is used.
    static std::shared_ptr<VirtualFileSystem> create(void* asset_manager,
                                                     const std::string& asset_root);

    /// Active VFS for legacy path-based loaders on this thread. Falls back to
    /// the default VFS configured through the compatibility facade.
    static std::shared_ptr<VirtualFileSystem> active();
    static std::shared_ptr<VirtualFileSystem> default_vfs();
    static void set_default_vfs(std::shared_ptr<VirtualFileSystem> vfs);
    static void reset_default_vfs();

    /// RAII scope that installs a VFS as the active VFS for this thread.
    class Scope {
    public:
        explicit Scope(std::shared_ptr<VirtualFileSystem> vfs);
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        std::shared_ptr<VirtualFileSystem> _previous;
    };

private:
    std::shared_ptr<FileSystem> _backend;
    std::shared_ptr<core::MaterialPackageCache> _package_cache;
    uint64_t _id{0};
};

}  // namespace platform
}  // namespace zr
