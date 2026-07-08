#include <gtest/gtest.h>

#include <cstddef>
#include <stdexcept>
#include <vector>

#include "../../src/cache/include/PageCache.h"

TEST(PageCacheTest, LoadsOnceThenCountsAHitForSameKey) {
    PageCache cache(2);
    int loads = 0;
    const CacheKey key{1, 7};
    const auto loader = [&loads](const unsigned int pageId, std::vector<std::byte> &bytes) {
        EXPECT_EQ(pageId, 7U);
        ++loads;
        bytes = {std::byte{7}};
    };

    cache.registerSource(key.sourceId, 1, loader, {});
    cache.pin(key);
    cache.unpin(key);
    cache.pin(key);

    EXPECT_EQ(loads, 1);
    EXPECT_EQ(cache.metrics().misses, 1U);
    EXPECT_EQ(cache.metrics().hits, 1U);
    EXPECT_EQ(cache.metrics().reads, 1U);
}

TEST(PageCacheTest, EvictsLeastRecentlyUsedUnpinnedFrameAndFlushesDirtyBytes) {
    PageCache cache(1);
    bool flushed = false;
    cache.registerSource(1, 1, [](const unsigned int, std::vector<std::byte> &bytes) {
        bytes = {std::byte{1}};
    }, [&flushed](const unsigned int pageId, const std::vector<std::byte> &bytes) {
        EXPECT_EQ(pageId, 1U);
        flushed = bytes == std::vector<std::byte>{std::byte{1}};
    });
    cache.pin(CacheKey{1, 1});
    cache.markDirty(CacheKey{1, 1});
    cache.unpin(CacheKey{1, 1});

    cache.pin(CacheKey{1, 2});

    EXPECT_TRUE(flushed);
    EXPECT_EQ(cache.metrics().reads, 2U);
    EXPECT_EQ(cache.metrics().writes, 1U);
}

TEST(PageCacheTest, RetriesLoadingAfterLoaderThrowsWithoutKeepingAPoisonedEntry) {
    PageCache cache(1);
    int loads = 0;
    const CacheKey key{1, 1};
    const auto loader = [&loads](const unsigned int, std::vector<std::byte> &bytes) {
        ++loads;
        if (loads == 1) {
            throw std::runtime_error("simulated read failure");
        }
        bytes = {std::byte{42}};
    };

    cache.registerSource(key.sourceId, 1, loader, {});
    EXPECT_THROW(cache.pin(key), std::runtime_error);

    const auto &bytes = cache.pin(key);

    EXPECT_EQ(loads, 2);
    EXPECT_EQ(bytes, std::vector<std::byte>{std::byte{42}});
}

TEST(PageCacheTest, ClearRejectsPinnedFramesAndPreservesThemUntilTheyAreUnpinned) {
    PageCache cache(1);
    const CacheKey key{1, 1};
    int loads = 0;
    const auto loader = [&loads](const unsigned int, std::vector<std::byte> &bytes) {
        ++loads;
        bytes = {std::byte{1}};
    };

    cache.registerSource(key.sourceId, 1, loader, {});
    cache.pin(key);

    EXPECT_ANY_THROW(cache.clear());

    cache.unpin(key);
    cache.pin(key);
    EXPECT_EQ(loads, 1);
}

TEST(PageCacheTest, FlushesDirtyUnpinnedFramesWhenDestroyed) {
    bool flushed = false;
    {
        PageCache cache(1);
        const CacheKey key{1, 1};
        cache.registerSource(key.sourceId, 1, [](const unsigned int, std::vector<std::byte> &bytes) {
            bytes = {std::byte{9}};
        }, [&flushed](const unsigned int pageId, const std::vector<std::byte> &bytes) {
            EXPECT_EQ(pageId, 1U);
            flushed = bytes == std::vector<std::byte>{std::byte{9}};
        });
        cache.pin(key);
        cache.markDirty(key);
        cache.unpin(key);
    }

    EXPECT_TRUE(flushed);
}

TEST(PageCacheTest, DoesNotCountUnsuccessfulInsertionWhenAllFramesArePinned) {
    PageCache cache(1);
    cache.registerSource(1, 1, [](const unsigned int, std::vector<std::byte> &bytes) {
        bytes = {std::byte{1}};
    }, {});
    cache.pin(CacheKey{1, 1});
    const CacheMetrics before = cache.metrics();

    EXPECT_THROW(cache.pin(CacheKey{1, 2}), std::runtime_error);

    const CacheMetrics after = cache.metrics();
    EXPECT_EQ(after.hits, before.hits);
    EXPECT_EQ(after.misses, before.misses);
    EXPECT_EQ(after.reads, before.reads);
    EXPECT_EQ(after.writes, before.writes);
}

TEST(PageCacheTest, RejectsRegisteringTheSameSourceIdWithDifferentCallbacks) {
    PageCache cache(1);
    cache.registerSource(1, 1, [](const unsigned int, std::vector<std::byte> &bytes) {
        bytes = {std::byte{1}};
    }, {});

    EXPECT_THROW(cache.registerSource(1, 1, [](const unsigned int, std::vector<std::byte> &bytes) {
        bytes = {std::byte{2}};
    }, {}), std::logic_error);
}

TEST(PageCacheTest, RejectsPinningAnUnregisteredSourceWithoutChangingMetrics) {
    PageCache cache(1);
    const CacheMetrics before = cache.metrics();

    EXPECT_THROW(cache.pin(CacheKey{99, 1}), std::out_of_range);

    const CacheMetrics after = cache.metrics();
    EXPECT_EQ(after.hits, before.hits);
    EXPECT_EQ(after.misses, before.misses);
    EXPECT_EQ(after.reads, before.reads);
    EXPECT_EQ(after.writes, before.writes);
}

TEST(PageCacheTest, RoutesDistinctPageIdsToSourceCallbacksAndFlushesTheCorrectPage) {
    PageCache cache(1);
    std::vector<unsigned int> loadedPageIds;
    unsigned int flushedPageId = 0;
    std::vector<std::byte> flushedBytes;
    cache.registerSource(7, 1,
                         [&loadedPageIds](const unsigned int pageId, std::vector<std::byte> &bytes) {
                             loadedPageIds.push_back(pageId);
                             bytes = {std::byte{static_cast<unsigned char>(pageId)}};
                         },
                         [&flushedPageId, &flushedBytes](const unsigned int pageId,
                                                          const std::vector<std::byte> &bytes) {
                             flushedPageId = pageId;
                             flushedBytes = bytes;
                         });

    const CacheKey first{7, 1};
    const CacheKey second{7, 2};
    EXPECT_EQ(cache.pin(first), std::vector<std::byte>{std::byte{1}});
    cache.markDirty(first);
    cache.unpin(first);

    EXPECT_EQ(cache.pin(second), std::vector<std::byte>{std::byte{2}});

    EXPECT_EQ(loadedPageIds, (std::vector<unsigned int>{1, 2}));
    EXPECT_EQ(flushedPageId, 1U);
    EXPECT_EQ(flushedBytes, std::vector<std::byte>{std::byte{1}});
}

TEST(PageCacheTest, RejectsARequestedByteCountThatDiffersFromTheRegisteredSourceSize) {
    PageCache cache(1);
    const CacheKey key{1, 1};
    cache.registerSource(1, 4, [](const unsigned int, std::vector<std::byte> &bytes) {
        bytes = {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};
    }, {});
    cache.pin(key, 4);
    cache.unpin(key);
    const CacheMetrics before = cache.metrics();

    EXPECT_THROW(cache.pin(key, 2), std::invalid_argument);

    const CacheMetrics after = cache.metrics();
    EXPECT_EQ(after.hits, before.hits);
    EXPECT_EQ(after.misses, before.misses);
    EXPECT_EQ(after.reads, before.reads);
    EXPECT_EQ(after.writes, before.writes);
}

TEST(PageCacheTest, ReportsConfiguredCapacitySeparatelyFromResidentFrames) {
    PageCache cache(2);
    cache.registerSource(1, 1, [](const unsigned int, std::vector<std::byte> &bytes) {
        bytes = {std::byte{1}};
    }, {});

    EXPECT_EQ(cache.capacity(), 2U);
    EXPECT_EQ(cache.residentFrameCount(), 0U);

    cache.pin(CacheKey{1, 1});

    EXPECT_EQ(cache.capacity(), 2U);
    EXPECT_EQ(cache.residentFrameCount(), 1U);
}

TEST(PageCacheTest, RejectsRegisteringASourceWithoutALoader) {
    PageCache cache(1);

    EXPECT_THROW(cache.registerSource(1, 1, {}, {}), std::invalid_argument);
}

TEST(PageCacheTest, RejectsMarkingAReadOnlySourceDirtyWithoutFlushingIt) {
    PageCache cache(1);
    const CacheKey key{1, 1};
    cache.registerSource(1, 1, [](const unsigned int, std::vector<std::byte> &bytes) {
        bytes = {std::byte{1}};
    }, {});

    cache.pin(key);
    EXPECT_THROW(cache.markDirty(key), std::logic_error);
    cache.unpin(key);

    cache.clear();

    EXPECT_EQ(cache.metrics().writes, 0U);
    EXPECT_EQ(cache.residentFrameCount(), 0U);
}
