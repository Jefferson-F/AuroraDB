#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>

#include "../../src/storage/include/BufferPoolManager.h"
#include "../../src/storage/include/FullTableScan.h"
#include "../../src/storage/include/PageManager.h"
#include "../../src/cache/include/PageCache.h"
#include "../../src/index/include/BPlusTree.h"

namespace {

class CurrentPathGuard {
public:
    explicit CurrentPathGuard(const std::filesystem::path &path)
        : previousPath(std::filesystem::current_path()) {
        std::filesystem::current_path(path);
    }

    ~CurrentPathGuard() {
        std::filesystem::current_path(previousPath);
    }

private:
    std::filesystem::path previousPath;
};

class StoragePersistenceTest : public testing::Test {
protected:
    std::filesystem::path temporaryDirectory;
    std::filesystem::path databasePath;

    void SetUp() override {
        static std::atomic<unsigned long long> sequence{0};
        const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto uniqueId = sequence.fetch_add(1);
        temporaryDirectory = std::filesystem::temp_directory_path() /
                             ("auroradb-storage-" + std::to_string(timestamp) + "-" + std::to_string(uniqueId));
        std::filesystem::create_directories(temporaryDirectory);
        databasePath = temporaryDirectory / "aurora.db";
    }

    void TearDown() override {
        std::filesystem::remove_all(temporaryDirectory);
    }
};

Page makePage(const unsigned int pageId, const long long seed) {
    Page page{};
    page.id = pageId;
    for (unsigned short index = 0; index < 16; ++index) {
        Registro &registro = page.registro[index];
        registro.id = seed + index;
        registro.chaveBusca = seed * 10 + index;
        std::memset(registro.extra, static_cast<int>((seed + index) % 127), sizeof(registro.extra));
    }
    return page;
}

void expectPageEquals(const Page &actual, const Page &expected) {
    ASSERT_EQ(actual.id, expected.id);
    for (unsigned short index = 0; index < 16; ++index) {
        ASSERT_EQ(actual.registro[index].id, expected.registro[index].id);
        ASSERT_EQ(actual.registro[index].chaveBusca, expected.registro[index].chaveBusca);
        ASSERT_EQ(std::memcmp(actual.registro[index].extra,
                              expected.registro[index].extra,
                              sizeof(actual.registro[index].extra)),
                  0);
    }
}

void seedPage(const std::filesystem::path &databasePath, const Page &page) {
    PageManager manager(databasePath.string().c_str());
    manager.writePage(page);
}

} // namespace

TEST_F(StoragePersistenceTest, PageManagerReadsDistinctPagesAfterReopen) {
    const Page firstPage = makePage(1, 100);
    const Page secondPage = makePage(2, 200);

    {
        PageManager manager(databasePath.string().c_str());
        manager.writePage(firstPage);
        manager.writePage(secondPage);
    }

    PageManager reopenedManager(databasePath.string().c_str());
    expectPageEquals(reopenedManager.readPage(firstPage.id), firstPage);
    expectPageEquals(reopenedManager.readPage(secondPage.id), secondPage);
}

TEST_F(StoragePersistenceTest, PageManagerOverwritesOnlyRequestedPageAfterReopen) {
    const Page originalFirstPage = makePage(1, 100);
    const Page secondPage = makePage(2, 200);
    const Page replacementFirstPage = makePage(1, 300);

    {
        PageManager manager(databasePath.string().c_str());
        manager.writePage(originalFirstPage);
        manager.writePage(secondPage);
        manager.writePage(replacementFirstPage);
    }

    PageManager reopenedManager(databasePath.string().c_str());
    expectPageEquals(reopenedManager.readPage(replacementFirstPage.id), replacementFirstPage);
    expectPageEquals(reopenedManager.readPage(secondPage.id), secondPage);
}

TEST_F(StoragePersistenceTest, PageManagerReportsTheNumberOfPersistedPages) {
    seedPage(databasePath, makePage(1, 100));
    seedPage(databasePath, makePage(2, 200));

    PageManager manager(databasePath.string().c_str());

    EXPECT_EQ(manager.pageCount(), 2U);
}

TEST_F(StoragePersistenceTest, BufferPoolFlushesUnpinnedPageWhenItIsEvicted) {
    const Page originalPage = makePage(1, 100);
    seedPage(databasePath, originalPage);
    for (unsigned int pageId = 2; pageId <= 5; ++pageId) {
        seedPage(databasePath, makePage(pageId, static_cast<long long>(pageId) * 100));
    }

    {
        CurrentPathGuard workingDirectory(temporaryDirectory);
        BufferPoolManager pool;
        Page *page = pool.pin(1);
        ASSERT_NE(page, nullptr);
        page->registro[0].chaveBusca = 9999;
        pool.unpin(1);

        ASSERT_NE(pool.pin(2), nullptr);
        ASSERT_NE(pool.pin(3), nullptr);
        ASSERT_NE(pool.pin(4), nullptr);
        pool.removeVictim();
        ASSERT_NE(pool.pin(5), nullptr);
    }

    PageManager reopenedManager(databasePath.string().c_str());
    EXPECT_EQ(reopenedManager.readPage(1).registro[0].chaveBusca, 9999);
}

TEST_F(StoragePersistenceTest, BufferPoolFlushesCachedPagesWhenDestroyed) {
    const Page originalPage = makePage(1, 100);
    seedPage(databasePath, originalPage);

    {
        CurrentPathGuard workingDirectory(temporaryDirectory);
        BufferPoolManager pool;
        Page *page = pool.pin(1);
        ASSERT_NE(page, nullptr);
        page->registro[0].chaveBusca = 7777;
        pool.unpin(1);
    }

    PageManager reopenedManager(databasePath.string().c_str());
    EXPECT_EQ(reopenedManager.readPage(1).registro[0].chaveBusca, 7777);
}

TEST_F(StoragePersistenceTest, BufferPoolUsesTheSuppliedDatabasePath) {
    const Page expectedPage = makePage(1, 100);
    seedPage(databasePath, expectedPage);

    const std::filesystem::path otherDirectory = temporaryDirectory / "other";
    std::filesystem::create_directories(otherDirectory);
    CurrentPathGuard workingDirectory(otherDirectory);

    BufferPoolManager pool(databasePath.string().c_str());
    Page *loadedPage = pool.pin(1);

    ASSERT_NE(loadedPage, nullptr);
    expectPageEquals(*loadedPage, expectedPage);
    pool.unpin(1);
}

TEST_F(StoragePersistenceTest, BufferPoolEvictsAnUnpinnedPageWhenAllFramesAreFull) {
    for (unsigned int pageId = 1; pageId <= 5; ++pageId) {
        seedPage(databasePath, makePage(pageId, static_cast<long long>(pageId) * 100));
    }

    BufferPoolManager pool(databasePath.string().c_str());
    Page *firstPage = pool.pin(1);
    ASSERT_NE(firstPage, nullptr);
    firstPage->registro[0].chaveBusca = 9999;
    pool.unpin(1);

    for (unsigned int pageId = 2; pageId <= 4; ++pageId) {
        ASSERT_NE(pool.pin(pageId), nullptr);
        pool.unpin(pageId);
    }

    EXPECT_NE(pool.pin(5), nullptr);

    PageManager reopenedManager(databasePath.string().c_str());
    EXPECT_EQ(reopenedManager.readPage(1).registro[0].chaveBusca, 9999);
}

TEST_F(StoragePersistenceTest, FullTableScanUsesTheSuppliedPathAndStopsAtEndOfFile) {
    seedPage(databasePath, makePage(1, 100));
    const Page secondPage = makePage(2, 200);
    seedPage(databasePath, secondPage);

    const std::filesystem::path otherDirectory = temporaryDirectory / "other";
    std::filesystem::create_directories(otherDirectory);
    CurrentPathGuard workingDirectory(otherDirectory);

    FullTableScan scan(databasePath.string().c_str());

    Page *locatedPage = scan.locate(secondPage.registro[5].id);
    ASSERT_NE(locatedPage, nullptr);
    EXPECT_EQ(locatedPage->id, 2U);
    EXPECT_NO_THROW(EXPECT_EQ(scan.locate(-1), nullptr));
}

TEST_F(StoragePersistenceTest, PageManagerReadsDistinctPagesThroughSharedCache) {
    const Page firstPage = makePage(1, 100);
    const Page secondPage = makePage(2, 200);
    seedPage(databasePath, firstPage);
    seedPage(databasePath, secondPage);

    PageCache cache(2);
    PageManager firstManager(databasePath.string().c_str());

    expectPageEquals(firstManager.readCachedPage(cache, 1), firstPage);
    expectPageEquals(firstManager.readCachedPage(cache, 1), firstPage);
    expectPageEquals(firstManager.readCachedPage(cache, 2), secondPage);

    const CacheMetrics afterFirstDatabase = cache.metrics();
    EXPECT_EQ(afterFirstDatabase.reads, 2U);
    EXPECT_EQ(afterFirstDatabase.hits, 1U);

    const std::filesystem::path otherDatabasePath = temporaryDirectory / "other.db";
    const Page otherPage = makePage(1, 300);
    seedPage(otherDatabasePath, otherPage);

    PageManager secondManager(otherDatabasePath.string().c_str());
    expectPageEquals(secondManager.readCachedPage(cache, 1), otherPage);

    const CacheMetrics afterSecondDatabase = cache.metrics();
    EXPECT_EQ(afterSecondDatabase.reads, 3U);
    EXPECT_EQ(afterSecondDatabase.hits, 1U);
}

TEST_F(StoragePersistenceTest, PageManagerCanReturnToPreviouslyUsedCache) {
    const Page expectedPage = makePage(1, 100);
    seedPage(databasePath, expectedPage);

    PageCache cacheA(2);
    PageCache cacheB(2);
    PageManager manager(databasePath.string().c_str());

    expectPageEquals(manager.readCachedPage(cacheA, 1), expectedPage);
    expectPageEquals(manager.readCachedPage(cacheB, 1), expectedPage);
    expectPageEquals(manager.readCachedPage(cacheA, 1), expectedPage);

    const CacheMetrics cacheAMetrics = cacheA.metrics();
    EXPECT_EQ(cacheAMetrics.reads, 1U);
    EXPECT_EQ(cacheAMetrics.hits, 1U);

    const CacheMetrics cacheBMetrics = cacheB.metrics();
    EXPECT_EQ(cacheBMetrics.reads, 1U);
    EXPECT_EQ(cacheBMetrics.hits, 0U);
}

TEST_F(StoragePersistenceTest, FullScanAndCachedBPlusTreeReturnTheSameRecordsForARange) {
    Page firstPage = makePage(1, 100);
    Page secondPage = makePage(2, 200);
    firstPage.registro[3].chaveBusca = 20;
    firstPage.registro[4].chaveBusca = 30;
    secondPage.registro[1].chaveBusca = 25;
    secondPage.registro[2].chaveBusca = 40;
    seedPage(databasePath, firstPage);
    seedPage(databasePath, secondPage);

    const std::filesystem::path indexPath = temporaryDirectory / "aurora.idx";
    {
        BPlusTree builder(indexPath.string().c_str());
        builder.insert(20, RecordRef{1, 3});
        builder.insert(30, RecordRef{1, 4});
        builder.insert(25, RecordRef{2, 1});
        builder.insert(40, RecordRef{2, 2});
    }

    PageManager dataManager(databasePath.string().c_str());
    IndexPageManager indexManager(indexPath.string().c_str());
    PageCache indexCache(8);
    PageCache scanCache(8);
    BPlusTree tree(indexManager, indexCache);
    FullTableScan scan(dataManager, scanCache);

    const std::vector<Registro> indexed = tree.searchRangeRecords(20, 30, dataManager);
    const std::vector<Registro> scanned = scan.searchRange(20, 30);

    std::vector<Registro> orderedIndexed = indexed;
    std::vector<Registro> orderedScanned = scanned;
    const auto byKeyThenId = [](const Registro &left, const Registro &right) {
        return left.chaveBusca != right.chaveBusca ? left.chaveBusca < right.chaveBusca : left.id < right.id;
    };
    std::sort(orderedIndexed.begin(), orderedIndexed.end(), byKeyThenId);
    std::sort(orderedScanned.begin(), orderedScanned.end(), byKeyThenId);

    ASSERT_EQ(orderedIndexed.size(), 3U);
    ASSERT_EQ(orderedScanned.size(), 3U);
    for (std::size_t i = 0; i < orderedIndexed.size(); ++i) {
        EXPECT_EQ(orderedIndexed[i].id, orderedScanned[i].id);
        EXPECT_EQ(orderedIndexed[i].chaveBusca, orderedScanned[i].chaveBusca);
    }
    EXPECT_GT(indexCache.metrics().reads, 0U);
    EXPECT_GT(scanCache.metrics().reads, 0U);
}
