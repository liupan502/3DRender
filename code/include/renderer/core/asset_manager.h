#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace rhi {
class RHI;
}

namespace zr {
namespace platform {
class VirtualFileSystem;
}
namespace core {

using AssetId = uint64_t;
inline constexpr AssetId kInvalidAssetId = 0;

/// Stable asset identity. Handles remain comparable after reloads; releasing
/// the last reference drops the underlying record deterministically.
struct AssetHandle {
    AssetId id{kInvalidAssetId};

    bool valid() const { return id != kInvalidAssetId; }
    bool operator==(const AssetHandle& rhs) const { return id == rhs.id; }
    bool operator!=(const AssetHandle& rhs) const { return id != rhs.id; }
};

enum class AssetState {
    Unloaded,
    Loading,
    Ready,
    Failed,
    Cancelled,
};

struct AssetInfo {
    AssetId id{kInvalidAssetId};
    std::string type;
    std::string path;
    AssetState state{AssetState::Unloaded};
    uint32_t version{0};
    uint64_t revision{0};
    size_t byte_size{0};
    std::string error;
    uint32_t external_refs{0};
    uint32_t dependency_refs{0};
    size_t dependency_count{0};
    bool gpu_uploaded{false};
};

/// CPU-side loaded asset payload. `dependency_paths` lets loaders declare
/// implicit dependencies which are materialized as reference-tracked entries
/// after a successful load.
struct AssetBlob {
    std::vector<uint8_t> bytes;
    std::vector<std::string> dependency_paths;
};

/// Asset runtime: owns a VirtualFileSystem, registers typed CPU loaders and
/// GPU uploaders, executes loads asynchronously on a worker task queue (with
/// synchronous fallback, cancellation and explicit reload), tracks references
/// and dependencies, and pumps GPU uploads through the RHI upload path.
class AssetManager {
public:
    using AssetLoader = std::function<std::shared_ptr<const AssetBlob>(
        const platform::VirtualFileSystem& vfs,
        const std::string& path,
        std::string* error)>;

    using AssetUploader = std::function<bool(
        ::rhi::RHI& rhi,
        AssetId id,
        uint32_t version,
        const AssetBlob& blob,
        std::shared_ptr<void>& gpu_state,
        std::string* error)>;

    using GpuReleaser = std::function<void(std::shared_ptr<void>& gpu_state)>;

    explicit AssetManager(std::shared_ptr<platform::VirtualFileSystem> vfs);
    ~AssetManager();

    AssetManager(const AssetManager&) = delete;
    AssetManager& operator=(const AssetManager&) = delete;

    void register_loader(const std::string& type, AssetLoader loader);
    bool has_loader(const std::string& type) const;
    void register_uploader(const std::string& type, AssetUploader uploader,
                           GpuReleaser releaser = {});

    /// Queue an asynchronous load. The returned handle owns one external
    /// reference; call release() when finished with it.
    AssetHandle load_async(const std::string& path,
                           const std::string& type = "binary");
    /// Synchronous compatibility path. Runs the loader on the calling thread
    /// unless an identical record is already loading asynchronously, in which
    /// case it waits for that load to finish.
    AssetHandle load_sync(const std::string& path,
                          const std::string& type = "binary",
                          bool force_reload = false);

    /// Increment the external reference count of an existing asset.
    void retain(AssetHandle handle);
    /// Record `owner` depending on `dependency`; keeps the dependency alive
    /// while the owner exists and releases it when the owner is released.
    bool add_dependency(AssetHandle owner, AssetHandle dependency);
    /// Decrement the external reference count; when both external and
    /// dependency references reach zero the record, its GPU state and its
    /// dependency references are released deterministically.
    void release(AssetHandle handle);

    /// Cancel a pending/in-flight asynchronous load. In-flight results are
    /// discarded and the asset ends in the Cancelled state.
    void cancel(AssetHandle handle);
    /// Explicit reload. Keeps the same stable id; `async` selects worker vs
    /// inline execution. On success version/revision increment and GPU upload
    /// is marked dirty.
    bool reload(AssetHandle handle, bool async = true);

    /// First-use readiness helper: waits for an in-flight load or fails for
    /// failed/cancelled records.
    bool ensure_ready(AssetHandle handle);
    bool wait_ready(AssetHandle handle, uint32_t timeout_ms = 0);

    AssetState state(AssetHandle handle) const;
    AssetInfo info(AssetHandle handle) const;
    std::shared_ptr<const AssetBlob> blob(AssetHandle handle) const;
    bool is_valid(AssetHandle handle) const;

    size_t asset_count() const;
    size_t pending_count() const;
    uint32_t external_reference_count(AssetHandle handle) const;
    uint32_t dependency_reference_count(AssetHandle handle) const;
    size_t dependency_count(AssetHandle handle) const;

    platform::VirtualFileSystem& vfs() const;
    std::shared_ptr<platform::VirtualFileSystem> vfs_shared() const;

    /// Execute registered GPU uploaders for ready assets whose version has not
    /// been uploaded yet. Uploaders are expected to use the RHI batched
    /// queue_update_* path.
    size_t pump_uploads(::rhi::RHI& rhi);
    /// Release all GPU-side state using registered releasers. Call only while
    /// the RHI device is still alive (after wait_idle).
    void release_all_gpu();

    /// Stop the worker, cancel pending work and release remaining records.
    /// Deterministic and idempotent.
    void shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

}  // namespace core
}  // namespace zr
