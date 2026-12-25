#include <core/asset_manager.h>

#include <platform/virtual_file_system.h>

#include <chrono>
#include <condition_variable>
#include <exception>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace zr {
namespace core {

namespace {

struct GpuReleaseAction {
    AssetManager::GpuReleaser releaser;
    std::shared_ptr<void> state;
};

}  // namespace

struct AssetManager::Impl {
    struct Record {
        AssetId id{kInvalidAssetId};
        std::string type;
        std::string path;
        AssetState state{AssetState::Unloaded};
        std::shared_ptr<const AssetBlob> blob;
        std::string error;
        uint32_t version{0};
        uint64_t revision{0};
        uint32_t generation{0};
        uint32_t external_refs{0};
        uint32_t dependency_refs{0};
        std::unordered_set<AssetId> dependencies;
        std::shared_ptr<void> gpu_state;
        GpuReleaser gpu_releaser;
        bool gpu_uploaded{false};
        uint32_t gpu_version{0};
    };

    struct Task {
        AssetId id{kInvalidAssetId};
        uint32_t generation{0};
    };

    struct UploadRegistration {
        AssetUploader uploader;
        GpuReleaser releaser;
    };

    explicit Impl(std::shared_ptr<platform::VirtualFileSystem> vfs_in)
        : vfs(std::move(vfs_in)) {
        // Built-in loaders for the common compatibility path types.
        AssetLoader binary_loader = [](const platform::VirtualFileSystem& fs,
                                       const std::string& path,
                                       std::string* error) -> std::shared_ptr<const AssetBlob> {
            std::string content;
            if (!fs.try_load_content(path, content)) {
                if (error) {
                    *error = "cannot read asset: " + path;
                }
                return nullptr;
            }
            auto blob = std::make_shared<AssetBlob>();
            blob->bytes.assign(content.begin(), content.end());
            return blob;
        };
        loaders.emplace("binary", binary_loader);
        loaders.emplace("text", binary_loader);
        loaders.emplace("file", binary_loader);
        worker = std::thread([this]() { worker_loop(); });
    }

    ~Impl() {
        // shutdown() is invoked by AssetManager before Impl destruction; make
        // sure the worker is never left joinable here.
        if (worker.joinable()) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                stop = true;
                queue.clear();
            }
            work_cv.notify_all();
            state_cv.notify_all();
            worker.join();
        }
    }

    static std::string make_key(const std::string& type, const std::string& path) {
        return type + ":" + path;
    }

    std::shared_ptr<const AssetBlob> invoke_loader(const AssetLoader& loader,
                                                   const std::string& path,
                                                   std::string& error) const {
        error.clear();
        if (!loader) {
            error = "empty asset loader";
            return nullptr;
        }
        try {
            return loader(*vfs, path, &error);
        } catch (const std::exception& ex) {
            error = ex.what();
        } catch (...) {
            error = "asset loader threw an exception";
        }
        return nullptr;
    }

    void enqueue_dependency_locked(AssetId owner_id,
                                   const std::string& path,
                                   std::vector<Task>& newly_queued) {
        if (path.empty()) {
            return;
        }
        auto owner_it = records.find(owner_id);
        if (owner_it == records.end()) {
            return;
        }
        const std::string dep_key = make_key("binary", path);
        AssetId dep_id = kInvalidAssetId;
        auto key_it = by_key.find(dep_key);
        if (key_it != by_key.end()) {
            dep_id = key_it->second;
        } else {
            auto rec = std::make_shared<Record>();
            rec->id = next_id++;
            rec->type = "binary";
            rec->path = path;
            rec->generation = 1;
            dep_id = rec->id;
            records.emplace(dep_id, rec);
            by_key.emplace(dep_key, dep_id);
            if (loaders.find("binary") != loaders.end()) {
                rec->state = AssetState::Loading;
                newly_queued.push_back({dep_id, rec->generation});
            } else {
                rec->state = AssetState::Failed;
                rec->error = "no loader registered for type 'binary'";
            }
        }
        if (dep_id == kInvalidAssetId || dep_id == owner_id) {
            return;
        }
        auto dep_it = records.find(dep_id);
        if (dep_it == records.end()) {
            return;
        }
        auto& owner = owner_it->second;
        if (owner->dependencies.insert(dep_id).second) {
            ++dep_it->second->dependency_refs;
        }
    }

    void finish_load(const std::shared_ptr<Record>& record,
                     uint32_t generation,
                     std::shared_ptr<const AssetBlob> blob,
                     const std::string& error,
                     std::vector<Task>& newly_queued) {
        bool notify_work = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto it = records.find(record->id);
            if (it == records.end() || it->second != record ||
                record->generation != generation ||
                record->state != AssetState::Loading) {
                return;
            }
            if (blob) {
                record->blob = std::move(blob);
                record->state = AssetState::Ready;
                record->error.clear();
                ++record->version;
                ++record->revision;
                record->gpu_uploaded = false;
                const auto& deps = record->blob->dependency_paths;
                for (const auto& dep_path : deps) {
                    const size_t before = newly_queued.size();
                    enqueue_dependency_locked(record->id, dep_path, newly_queued);
                    if (newly_queued.size() > before) {
                        notify_work = true;
                    }
                }
                if (!notify_work) {
                    // Dependencies that already existed still need no new work.
                }
            } else {
                record->blob.reset();
                record->state = AssetState::Failed;
                record->error = error.empty() ? "asset loader failed" : error;
                record->gpu_uploaded = false;
            }
            state_cv.notify_all();
        }
        if (notify_work) {
            work_cv.notify_all();
        }
    }

    void erase_record_locked(AssetId id, std::vector<GpuReleaseAction>& releases) {
        auto it = records.find(id);
        if (it == records.end()) {
            return;
        }
        auto rec = it->second;
        records.erase(it);
        const std::string key = make_key(rec->type, rec->path);
        auto key_it = by_key.find(key);
        if (key_it != by_key.end() && key_it->second == id) {
            by_key.erase(key_it);
        }
        if (rec->gpu_state) {
            GpuReleaser releaser = rec->gpu_releaser;
            if (!releaser) {
                auto up_it = uploaders.find(rec->type);
                if (up_it != uploaders.end()) {
                    releaser = up_it->second.releaser;
                }
            }
            releases.push_back({std::move(releaser), std::move(rec->gpu_state)});
        }
        std::vector<AssetId> deps(rec->dependencies.begin(), rec->dependencies.end());
        rec->dependencies.clear();
        for (AssetId dep_id : deps) {
            auto dep_it = records.find(dep_id);
            if (dep_it == records.end()) {
                continue;
            }
            if (dep_it->second->dependency_refs > 0) {
                --dep_it->second->dependency_refs;
            }
            if (dep_it->second->external_refs == 0 &&
                dep_it->second->dependency_refs == 0) {
                erase_record_locked(dep_id, releases);
            }
        }
    }

    static void run_release_actions(std::vector<GpuReleaseAction>& actions) {
        for (auto& action : actions) {
            if (action.releaser && action.state) {
                action.releaser(action.state);
            }
            action.state.reset();
        }
        actions.clear();
    }

    void worker_loop() {
        while (true) {
            Task task;
            {
                std::unique_lock<std::mutex> lock(mutex);
                work_cv.wait(lock, [&]() { return stop || !queue.empty(); });
                if (stop) {
                    break;
                }
                task = queue.front();
                queue.pop_front();
            }

            std::shared_ptr<Record> record;
            AssetLoader loader;
            {
                std::lock_guard<std::mutex> lock(mutex);
                auto it = records.find(task.id);
                if (it == records.end()) {
                    continue;
                }
                record = it->second;
                if (record->generation != task.generation ||
                    record->state != AssetState::Loading) {
                    continue;
                }
                auto loader_it = loaders.find(record->type);
                if (loader_it == loaders.end()) {
                    record->state = AssetState::Failed;
                    record->error = "no loader registered for type '" + record->type + "'";
                    state_cv.notify_all();
                    continue;
                }
                loader = loader_it->second;
            }

            std::string error;
            auto blob = invoke_loader(loader, record->path, error);
            std::vector<Task> newly_queued;
            finish_load(record, task.generation, std::move(blob), error, newly_queued);
            {
                std::lock_guard<std::mutex> lock(mutex);
                for (const auto& dep_task : newly_queued) {
                    queue.push_back(dep_task);
                }
            }
            if (!newly_queued.empty()) {
                work_cv.notify_all();
            }
        }
    }

    std::shared_ptr<platform::VirtualFileSystem> vfs;
    std::mutex mutex;
    std::condition_variable work_cv;
    std::condition_variable state_cv;
    std::unordered_map<AssetId, std::shared_ptr<Record>> records;
    std::unordered_map<std::string, AssetId> by_key;
    std::unordered_map<std::string, AssetLoader> loaders;
    std::unordered_map<std::string, UploadRegistration> uploaders;
    std::deque<Task> queue;
    std::vector<GpuReleaseAction> retired_gpu;
    std::thread worker;
    AssetId next_id{1};
    bool stop{false};
};

AssetManager::AssetManager(std::shared_ptr<platform::VirtualFileSystem> vfs)
    : _impl(std::make_unique<Impl>(std::move(vfs))) {}

AssetManager::~AssetManager() {
    shutdown();
    if (_impl && _impl->worker.joinable()) {
        _impl->worker.join();
    }
}

void AssetManager::register_loader(const std::string& type, AssetLoader loader) {
    std::lock_guard<std::mutex> lock(_impl->mutex);
    _impl->loaders[type] = std::move(loader);
}

bool AssetManager::has_loader(const std::string& type) const {
    std::lock_guard<std::mutex> lock(_impl->mutex);
    return _impl->loaders.find(type) != _impl->loaders.end();
}

void AssetManager::register_uploader(const std::string& type,
                                     AssetUploader uploader,
                                     GpuReleaser releaser) {
    std::lock_guard<std::mutex> lock(_impl->mutex);
    _impl->uploaders[type] = {std::move(uploader), std::move(releaser)};
}

AssetHandle AssetManager::load_async(const std::string& path,
                                     const std::string& type) {
    if (path.empty() || type.empty()) {
        return {};
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    const std::string key = Impl::make_key(type, path);
    auto key_it = _impl->by_key.find(key);
    if (key_it != _impl->by_key.end()) {
        auto rec_it = _impl->records.find(key_it->second);
        if (rec_it != _impl->records.end()) {
            ++rec_it->second->external_refs;
            return {rec_it->first};
        }
    }

    auto rec = std::make_shared<Impl::Record>();
    rec->id = _impl->next_id++;
    rec->type = type;
    rec->path = path;
    rec->generation = 1;
    rec->external_refs = 1;
    _impl->records.emplace(rec->id, rec);
    _impl->by_key.emplace(key, rec->id);
    if (_impl->loaders.find(type) == _impl->loaders.end()) {
        rec->state = AssetState::Failed;
        rec->error = "no loader registered for type '" + type + "'";
        return {rec->id};
    }
    rec->state = AssetState::Loading;
    _impl->queue.push_back({rec->id, rec->generation});
    _impl->work_cv.notify_one();
    return {rec->id};
}

AssetHandle AssetManager::load_sync(const std::string& path,
                                    const std::string& type,
                                    bool force_reload) {
    if (path.empty() || type.empty()) {
        return {};
    }
    AssetId id = kInvalidAssetId;
    uint32_t generation = 0;
    std::shared_ptr<Impl::Record> record;
    AssetLoader loader;
    bool run_inline = false;
    {
        std::lock_guard<std::mutex> lock(_impl->mutex);
        const std::string key = Impl::make_key(type, path);
        auto key_it = _impl->by_key.find(key);
        if (key_it != _impl->by_key.end()) {
            auto rec_it = _impl->records.find(key_it->second);
            if (rec_it != _impl->records.end()) {
                record = rec_it->second;
                id = record->id;
                ++record->external_refs;
                if (!force_reload && record->state == AssetState::Ready) {
                    return {id};
                }
                if (!force_reload && record->state == AssetState::Loading) {
                    // Wait for the in-flight async load outside the lock.
                    run_inline = false;
                } else {
                    record->generation += 1;
                    record->state = AssetState::Loading;
                    record->error.clear();
                    record->gpu_uploaded = false;
                    generation = record->generation;
                    auto loader_it = _impl->loaders.find(type);
                    if (loader_it == _impl->loaders.end()) {
                        record->state = AssetState::Failed;
                        record->error =
                            "no loader registered for type '" + type + "'";
                        return {id};
                    }
                    loader = loader_it->second;
                    run_inline = true;
                }
            }
        }
        if (id == kInvalidAssetId) {
            auto rec = std::make_shared<Impl::Record>();
            rec->id = _impl->next_id++;
            rec->type = type;
            rec->path = path;
            rec->generation = 1;
            rec->external_refs = 1;
            _impl->records.emplace(rec->id, rec);
            _impl->by_key.emplace(key, rec->id);
            record = rec;
            id = rec->id;
            auto loader_it = _impl->loaders.find(type);
            if (loader_it == _impl->loaders.end()) {
                rec->state = AssetState::Failed;
                rec->error = "no loader registered for type '" + type + "'";
                return {id};
            }
            rec->state = AssetState::Loading;
            loader = loader_it->second;
            generation = rec->generation;
            run_inline = true;
        }
    }

    if (!run_inline) {
        wait_ready({id});
        return {id};
    }

    std::string error;
    auto blob = _impl->invoke_loader(loader, path, error);
    std::vector<Impl::Task> newly_queued;
    _impl->finish_load(record, generation, std::move(blob), error, newly_queued);
    if (!newly_queued.empty()) {
        {
            std::lock_guard<std::mutex> lock(_impl->mutex);
            for (const auto& task : newly_queued) {
                _impl->queue.push_back(task);
            }
        }
        _impl->work_cv.notify_all();
    }
    return {id};
}

void AssetManager::retain(AssetHandle handle) {
    if (!handle.valid()) {
        return;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    if (it != _impl->records.end()) {
        ++it->second->external_refs;
    }
}

bool AssetManager::add_dependency(AssetHandle owner_handle,
                                  AssetHandle dependency_handle) {
    if (!owner_handle.valid() || !dependency_handle.valid() ||
        owner_handle.id == dependency_handle.id) {
        return false;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto owner_it = _impl->records.find(owner_handle.id);
    auto dep_it = _impl->records.find(dependency_handle.id);
    if (owner_it == _impl->records.end() || dep_it == _impl->records.end()) {
        return false;
    }
    if (owner_it->second->dependencies.insert(dependency_handle.id).second) {
        ++dep_it->second->dependency_refs;
    }
    return true;
}

void AssetManager::release(AssetHandle handle) {
    if (!handle.valid()) {
        return;
    }
    std::vector<GpuReleaseAction> releases;
    {
        std::lock_guard<std::mutex> lock(_impl->mutex);
        auto it = _impl->records.find(handle.id);
        if (it == _impl->records.end()) {
            return;
        }
        auto rec = it->second;
        if (rec->external_refs > 0) {
            --rec->external_refs;
        }
        if (rec->external_refs == 0 && rec->dependency_refs == 0) {
            _impl->erase_record_locked(handle.id, releases);
        }
    }
    Impl::run_release_actions(releases);
}

void AssetManager::cancel(AssetHandle handle) {
    if (!handle.valid()) {
        return;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    if (it == _impl->records.end()) {
        return;
    }
    auto& rec = it->second;
    if (rec->state == AssetState::Loading) {
        ++rec->generation;  // invalidate pending/in-flight task results
        rec->state = AssetState::Cancelled;
        rec->error = "cancelled";
        rec->gpu_uploaded = false;
        _impl->state_cv.notify_all();
    }
}

bool AssetManager::reload(AssetHandle handle, bool async) {
    if (!handle.valid()) {
        return false;
    }
    std::shared_ptr<Impl::Record> record;
    AssetLoader loader;
    uint32_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(_impl->mutex);
        auto it = _impl->records.find(handle.id);
        if (it == _impl->records.end()) {
            return false;
        }
        record = it->second;
        auto loader_it = _impl->loaders.find(record->type);
        if (loader_it == _impl->loaders.end()) {
            record->state = AssetState::Failed;
            record->error =
                "no loader registered for type '" + record->type + "'";
            _impl->state_cv.notify_all();
            return false;
        }
        loader = loader_it->second;
        record->generation += 1;
        record->state = AssetState::Loading;
        record->error.clear();
        record->gpu_uploaded = false;
        generation = record->generation;
        if (async) {
            _impl->queue.push_back({record->id, generation});
            _impl->work_cv.notify_one();
            return true;
        }
    }

    const std::string path = record->path;
    std::string error;
    auto blob = _impl->invoke_loader(loader, path, error);
    std::vector<Impl::Task> newly_queued;
    _impl->finish_load(record, generation, std::move(blob), error, newly_queued);
    if (!newly_queued.empty()) {
        {
            std::lock_guard<std::mutex> lock(_impl->mutex);
            for (const auto& task : newly_queued) {
                _impl->queue.push_back(task);
            }
        }
        _impl->work_cv.notify_all();
    }
    return state(handle) == AssetState::Ready;
}

bool AssetManager::ensure_ready(AssetHandle handle) {
    if (!handle.valid()) {
        return false;
    }
    AssetState current = state(handle);
    if (current == AssetState::Loading) {
        return wait_ready(handle);
    }
    return current == AssetState::Ready;
}

bool AssetManager::wait_ready(AssetHandle handle, uint32_t timeout_ms) {
    if (!handle.valid()) {
        return false;
    }
    std::unique_lock<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    if (it == _impl->records.end()) {
        return false;
    }
    const std::shared_ptr<Impl::Record> rec = it->second;
    const uint32_t generation = rec->generation;
    auto ready_predicate = [&]() {
        auto current_it = _impl->records.find(handle.id);
        if (current_it == _impl->records.end() ||
            current_it->second != rec) {
            return true;
        }
        return rec->generation != generation ||
               rec->state != AssetState::Loading;
    };
    if (timeout_ms == 0) {
        _impl->state_cv.wait(lock, ready_predicate);
    } else {
        _impl->state_cv.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                                 ready_predicate);
    }
    auto current_it = _impl->records.find(handle.id);
    if (current_it == _impl->records.end() ||
        current_it->second != rec ||
        rec->generation != generation) {
        return false;
    }
    return rec->state == AssetState::Ready;
}

AssetState AssetManager::state(AssetHandle handle) const {
    if (!handle.valid()) {
        return AssetState::Unloaded;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    if (it == _impl->records.end()) {
        return AssetState::Unloaded;
    }
    return it->second->state;
}

AssetInfo AssetManager::info(AssetHandle handle) const {
    AssetInfo info;
    info.id = handle.id;
    if (!handle.valid()) {
        return info;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    if (it == _impl->records.end()) {
        return info;
    }
    const auto& rec = it->second;
    info.type = rec->type;
    info.path = rec->path;
    info.state = rec->state;
    info.version = rec->version;
    info.revision = rec->revision;
    info.byte_size = rec->blob ? rec->blob->bytes.size() : 0;
    info.error = rec->error;
    info.external_refs = rec->external_refs;
    info.dependency_refs = rec->dependency_refs;
    info.dependency_count = rec->dependencies.size();
    info.gpu_uploaded = rec->gpu_uploaded;
    return info;
}

std::shared_ptr<const AssetBlob> AssetManager::blob(AssetHandle handle) const {
    if (!handle.valid()) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    if (it == _impl->records.end()) {
        return nullptr;
    }
    return it->second->blob;
}

bool AssetManager::is_valid(AssetHandle handle) const {
    if (!handle.valid()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    return _impl->records.find(handle.id) != _impl->records.end();
}

size_t AssetManager::asset_count() const {
    std::lock_guard<std::mutex> lock(_impl->mutex);
    return _impl->records.size();
}

size_t AssetManager::pending_count() const {
    std::lock_guard<std::mutex> lock(_impl->mutex);
    size_t count = 0;
    for (const auto& entry : _impl->records) {
        if (entry.second->state == AssetState::Loading) {
            ++count;
        }
    }
    return count;
}

uint32_t AssetManager::external_reference_count(AssetHandle handle) const {
    if (!handle.valid()) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    return it == _impl->records.end() ? 0 : it->second->external_refs;
}

uint32_t AssetManager::dependency_reference_count(AssetHandle handle) const {
    if (!handle.valid()) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    return it == _impl->records.end() ? 0 : it->second->dependency_refs;
}

size_t AssetManager::dependency_count(AssetHandle handle) const {
    if (!handle.valid()) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(_impl->mutex);
    auto it = _impl->records.find(handle.id);
    return it == _impl->records.end() ? 0 : it->second->dependencies.size();
}

platform::VirtualFileSystem& AssetManager::vfs() const {
    return *_impl->vfs;
}

std::shared_ptr<platform::VirtualFileSystem> AssetManager::vfs_shared() const {
    return _impl->vfs;
}

size_t AssetManager::pump_uploads(::rhi::RHI& rhi) {
    struct WorkItem {
        std::shared_ptr<Impl::Record> record;
        AssetUploader uploader;
        GpuReleaser releaser;
        uint32_t version{0};
    };
    std::vector<WorkItem> work;
    {
        std::lock_guard<std::mutex> lock(_impl->mutex);
        for (auto& entry : _impl->records) {
            auto& rec = entry.second;
            if (rec->state != AssetState::Ready || !rec->blob) {
                continue;
            }
            auto up_it = _impl->uploaders.find(rec->type);
            if (up_it == _impl->uploaders.end() || !up_it->second.uploader) {
                continue;
            }
            if (rec->gpu_uploaded && rec->gpu_version == rec->version) {
                continue;
            }
            work.push_back({rec, up_it->second.uploader,
                            up_it->second.releaser, rec->version});
        }
    }

    size_t uploaded = 0;
    std::vector<GpuReleaseAction> releases;
    for (auto& item : work) {
        std::shared_ptr<void> gpu_state;
        std::string error;
        const bool ok = item.uploader(rhi, item.record->id, item.version,
                                      *item.record->blob, gpu_state, &error);
        {
            std::lock_guard<std::mutex> lock(_impl->mutex);
            auto it = _impl->records.find(item.record->id);
            const bool still_valid =
                it != _impl->records.end() && it->second == item.record &&
                it->second->version == item.version;
            if (!still_valid) {
                if (gpu_state && item.releaser) {
                    releases.push_back({item.releaser, std::move(gpu_state)});
                }
                continue;
            }
            auto& rec = it->second;
            if (ok) {
                if (rec->gpu_state) {
                    GpuReleaser old_releaser = rec->gpu_releaser;
                    if (!old_releaser && item.releaser) {
                        old_releaser = item.releaser;
                    }
                    if (old_releaser) {
                        _impl->retired_gpu.push_back(
                            {old_releaser, std::move(rec->gpu_state)});
                    } else {
                        rec->gpu_state.reset();
                    }
                }
                rec->gpu_state = std::move(gpu_state);
                rec->gpu_releaser = item.releaser;
                rec->gpu_uploaded = true;
                rec->gpu_version = item.version;
                ++uploaded;
            } else {
                rec->gpu_uploaded = false;
                if (!error.empty()) {
                    rec->error = error;
                }
                if (gpu_state && item.releaser) {
                    releases.push_back({item.releaser, std::move(gpu_state)});
                }
            }
        }
    }
    Impl::run_release_actions(releases);
    return uploaded;
}

void AssetManager::release_all_gpu() {
    std::vector<GpuReleaseAction> releases;
    {
        std::lock_guard<std::mutex> lock(_impl->mutex);
        for (auto& entry : _impl->records) {
            auto& rec = entry.second;
            if (rec->gpu_state) {
                GpuReleaser releaser = rec->gpu_releaser;
                if (!releaser) {
                    auto up_it = _impl->uploaders.find(rec->type);
                    if (up_it != _impl->uploaders.end()) {
                        releaser = up_it->second.releaser;
                    }
                }
                releases.push_back({std::move(releaser), std::move(rec->gpu_state)});
            }
            rec->gpu_uploaded = false;
            rec->gpu_version = 0;
        }
        for (auto& retired : _impl->retired_gpu) {
            releases.push_back(std::move(retired));
        }
        _impl->retired_gpu.clear();
    }
    Impl::run_release_actions(releases);
}

void AssetManager::shutdown() {
    if (!_impl) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(_impl->mutex);
        _impl->stop = true;
        _impl->queue.clear();
        for (auto& entry : _impl->records) {
            auto& rec = entry.second;
            if (rec->state == AssetState::Loading) {
                ++rec->generation;
                rec->state = AssetState::Cancelled;
                rec->error = "shutdown";
            }
        }
    }
    _impl->work_cv.notify_all();
    _impl->state_cv.notify_all();
    if (_impl->worker.joinable()) {
        _impl->worker.join();
    }
    std::vector<GpuReleaseAction> releases;
    {
        std::lock_guard<std::mutex> lock(_impl->mutex);
        for (auto& entry : _impl->records) {
            auto& rec = entry.second;
            if (rec->gpu_state) {
                GpuReleaser releaser = rec->gpu_releaser;
                if (!releaser) {
                    auto up_it = _impl->uploaders.find(rec->type);
                    if (up_it != _impl->uploaders.end()) {
                        releaser = up_it->second.releaser;
                    }
                }
                releases.push_back({std::move(releaser), std::move(rec->gpu_state)});
            }
        }
        for (auto& retired : _impl->retired_gpu) {
            releases.push_back(std::move(retired));
        }
        _impl->retired_gpu.clear();
        _impl->records.clear();
        _impl->by_key.clear();
    }
    Impl::run_release_actions(releases);
}

}  // namespace core
}  // namespace zr
