#include "include/PageCache.h"

#include <stdexcept>
#include <utility>

bool CacheKey::operator==(const CacheKey &other) const {
    return sourceId == other.sourceId && pageId == other.pageId;
}

std::size_t CacheKeyHash::operator()(const CacheKey &key) const {
    const std::size_t sourceHash = std::hash<unsigned int>{}(key.sourceId);
    const std::size_t pageHash = std::hash<unsigned int>{}(key.pageId);
    return sourceHash ^ (pageHash + 0x9e3779b9U + (sourceHash << 6U) + (sourceHash >> 2U));
}

PageCache::PageCache(const std::size_t frameCount) : frameCapacity(frameCount) {
    if (frameCapacity == 0) {
        throw std::invalid_argument("PageCache must have at least one frame");
    }
}

PageCache::~PageCache() noexcept {
    for (auto &entry : entries) {
        try {
            flush(entry.first, entry.second);
        } catch (...) {
            // Destructors cannot propagate write failures.
        }
    }
}

void PageCache::registerSource(const unsigned int sourceId,
                               const std::size_t byteSize,
                               Loader loader,
                               Writer writer) {
    if (sources.find(sourceId) != sources.end()) {
        throw std::logic_error("PageCache source is already registered");
    }
    if (byteSize == 0) {
        throw std::invalid_argument("PageCache source must have a non-zero page size");
    }
    if (!loader) {
        throw std::invalid_argument("PageCache source must provide a loader");
    }

    sources.emplace(sourceId, Source{byteSize, std::move(loader), std::move(writer)});
}

std::vector<std::byte> &PageCache::pin(const CacheKey key) {
    const auto source = sources.find(key.sourceId);
    if (source == sources.end()) {
        throw std::out_of_range("Cannot pin a page from an unregistered source");
    }

    const auto existing = entries.find(key);
    if (existing != entries.end()) {
        ++cacheMetrics.hits;
        ++existing->second.pinCount;
        touch(existing->second, key);
        return existing->second.bytes;
    }

    if (entries.size() == frameCapacity) {
        ensureFrameAvailable();
    }

    Entry entry;
    entry.bytes.resize(source->second.byteSize);
    entry.pinCount = 1;
    if (source->second.loader) {
        source->second.loader(key.pageId, entry.bytes);
    }
    if (entry.bytes.size() != source->second.byteSize) {
        throw std::runtime_error("PageCache loader returned an unexpected page size");
    }

    if (entries.size() == frameCapacity) {
        evictOne();
    }

    std::unordered_map<CacheKey, Entry, CacheKeyHash>::iterator inserted;
    try {
        inserted = entries.emplace(key, std::move(entry)).first;
    } catch (...) {
        throw;
    }
    try {
        lru.push_front(key);
    } catch (...) {
        entries.erase(inserted);
        throw;
    }
    inserted->second.lruPosition = lru.begin();

    ++cacheMetrics.misses;
    ++cacheMetrics.reads;
    return inserted->second.bytes;
}

std::vector<std::byte> &PageCache::pin(const CacheKey key,
                                       const std::size_t expectedByteSize) {
    const auto source = sources.find(key.sourceId);
    if (source == sources.end()) {
        throw std::out_of_range("Cannot pin a page from an unregistered source");
    }
    if (source->second.byteSize != expectedByteSize) {
        throw std::invalid_argument("Requested page size differs from the registered source size");
    }

    return pin(key);
}

void PageCache::unpin(const CacheKey key) {
    const auto entry = entries.find(key);
    if (entry == entries.end()) {
        throw std::out_of_range("Cannot unpin a page that is not cached");
    }
    if (entry->second.pinCount == 0) {
        throw std::logic_error("Cannot unpin a page that is not pinned");
    }

    --entry->second.pinCount;
}

void PageCache::markDirty(const CacheKey key) {
    const auto entry = entries.find(key);
    if (entry == entries.end()) {
        throw std::out_of_range("Cannot mark a page that is not cached as dirty");
    }
    const auto source = sources.find(key.sourceId);
    if (source == sources.end() || !source->second.writer) {
        throw std::logic_error("Cannot mark a page from a read-only source as dirty");
    }

    entry->second.dirty = true;
}

void PageCache::clear() {
    for (const auto &entry : entries) {
        if (entry.second.pinCount != 0) {
            throw std::logic_error("Cannot clear a cache with pinned frames");
        }
    }

    for (auto &entry : entries) {
        flush(entry.first, entry.second);
    }
    entries.clear();
    lru.clear();
}

void PageCache::resetMetrics() {
    cacheMetrics = {};
}

CacheMetrics PageCache::metrics() const {
    return cacheMetrics;
}

std::size_t PageCache::capacity() const {
    return frameCapacity;
}

std::size_t PageCache::residentFrameCount() const {
    return entries.size();
}

void PageCache::touch(Entry &entry, const CacheKey key) {
    (void) key;
    lru.splice(lru.begin(), lru, entry.lruPosition);
    entry.lruPosition = lru.begin();
}

void PageCache::ensureFrameAvailable() const {
    for (const auto &key : lru) {
        const auto entry = entries.find(key);
        if (entry->second.pinCount == 0) {
            return;
        }
    }

    throw std::runtime_error("PageCache has no unpinned frame to evict");
}

void PageCache::evictOne() {
    for (auto key = lru.rbegin(); key != lru.rend(); ++key) {
        const auto entry = entries.find(*key);
        if (entry->second.pinCount != 0) {
            continue;
        }

        flush(entry->first, entry->second);
        lru.erase(entry->second.lruPosition);
        entries.erase(entry);
        return;
    }

    throw std::runtime_error("PageCache has no unpinned frame to evict");
}

void PageCache::flush(const CacheKey key, Entry &entry) {
    if (!entry.dirty) {
        return;
    }

    const auto source = sources.find(key.sourceId);
    if (source == sources.end() || !source->second.writer) {
        return;
    }

    source->second.writer(key.pageId, entry.bytes);
    entry.dirty = false;
    ++cacheMetrics.writes;
}
