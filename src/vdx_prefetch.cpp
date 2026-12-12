#include "vdx.h"

#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace {
struct NavigationPrefetch
{
    struct Request
    {
        std::string room, name;
        uint64_t generation;
        std::shared_ptr<std::atomic<bool>> cancelled;
    };
    std::mutex mutex;
    std::condition_variable changed;
    std::optional<Request> pending;
    std::shared_ptr<std::atomic<bool>> activeCancellation;
    std::unique_ptr<VDXFile> ready;
    std::string requestedRoom, requestedName;
    uint64_t generation = 0;
    bool busy = false, stopping = false;
    std::thread worker;

    NavigationPrefetch() : worker([this] { run(); }) {}
    ~NavigationPrefetch()
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
            if (activeCancellation) activeCancellation->store(true, std::memory_order_relaxed);
            pending.reset();
        }
        changed.notify_one();
        worker.join();
    }

    void request(const std::string &room, const std::string &name)
    {
        {
            std::lock_guard lock(mutex);
            if (requestedRoom == room && requestedName == name && (busy || pending || ready)) return;
            if (activeCancellation) activeCancellation->store(true, std::memory_order_relaxed);
            requestedRoom = room;
            requestedName = name;
            ready.reset();
            pending = Request{room, name, ++generation, std::make_shared<std::atomic<bool>>(false)};
        }
        changed.notify_one();
    }

    std::unique_ptr<VDXFile> take(const std::string &room, const std::string &name)
    {
        std::lock_guard lock(mutex);
        if (requestedRoom != room || requestedName != name) return {};
        return std::move(ready);
    }

    void run()
    {
        for (;;)
        {
            std::optional<Request> request;
            {
                std::unique_lock lock(mutex);
                changed.wait(lock, [&] { return stopping || pending.has_value(); });
                if (stopping) return;
                request = std::move(pending);
                pending.reset();
                busy = true;
                activeCancellation = request->cancelled;
            }
            std::unique_ptr<VDXFile> decoded;
            try
            {
                auto file = loadSingleVDX(request->room, request->name);
                if (file)
                {
                    file->preferIndexed = true;
                    file->decodeCancellation = request->cancelled;
                    parseVDXChunks(*file);
                    file->decodeCancellation.reset();
                    decoded = std::make_unique<VDXFile>(std::move(*file));
                }
            }
            catch (...) { /* Main-thread loading remains the fallback. */ }
            {
                std::lock_guard lock(mutex);
                busy = false;
                activeCancellation.reset();
                if (!stopping && request->generation == generation) ready = std::move(decoded);
            }
        }
    }
};
std::unique_ptr<NavigationPrefetch> prefetch;
}

void prefetchVDX(const std::string &room, const std::string &name)
{
    if (!prefetch) prefetch = std::make_unique<NavigationPrefetch>();
    prefetch->request(room, name);
}
std::unique_ptr<VDXFile> takePrefetchedVDX(const std::string &room, const std::string &name)
{
    return prefetch ? prefetch->take(room, name) : nullptr;
}
void shutdownVDXPrefetch() { prefetch.reset(); }
