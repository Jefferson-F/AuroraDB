#ifndef AURORADB_PAGE_CACHE_H
#define AURORADB_PAGE_CACHE_H

#include <cstddef>
#include <functional>
#include <list>
#include <unordered_map>
#include <vector>

struct CacheKey {
    unsigned int sourceId;
    unsigned int pageId;

    bool operator==(const CacheKey &other) const;
};

struct CacheKeyHash {
    std::size_t operator()(const CacheKey &key) const;
};

struct CacheMetrics {
    std::size_t hits{};
    std::size_t misses{};
    std::size_t reads{};
    std::size_t writes{};
};

class PageCache {
public:
    using Loader = std::function<void(unsigned int pageId, std::vector<std::byte> &)>;
    using Writer = std::function<void(unsigned int pageId, const std::vector<std::byte> &)>;

    explicit PageCache(std::size_t frameCount = 1024);
    ~PageCache() noexcept;

    void registerSource(unsigned int sourceId, std::size_t byteSize, Loader loader, Writer writer);
    std::vector<std::byte> &pin(CacheKey key);
    std::vector<std::byte> &pin(CacheKey key, std::size_t expectedByteSize);
    void unpin(CacheKey key);
    void markDirty(CacheKey key);
    void clear();
    void resetMetrics();
    CacheMetrics metrics() const;
    std::size_t capacity() const;
    std::size_t residentFrameCount() const;

private:
    struct Source {
        std::size_t byteSize;
        Loader loader;
        Writer writer;
    };

    struct Entry {
        std::vector<std::byte> bytes;
        std::size_t pinCount{};
        bool dirty{};
        std::list<CacheKey>::iterator lruPosition;
    };

    void touch(Entry &entry, CacheKey key);
    void ensureFrameAvailable() const;
    void evictOne();
    void flush(CacheKey key, Entry &entry);

    std::size_t frameCapacity;
    CacheMetrics cacheMetrics;
    std::list<CacheKey> lru;
    std::unordered_map<CacheKey, Entry, CacheKeyHash> entries;
    std::unordered_map<unsigned int, Source> sources;
};

#endif // AURORADB_PAGE_CACHE_H
