#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>

#include "../../src/cache/include/PageCache.h"
#include "../../src/index/include/BPlusTree.h"

namespace {

class IndexPageManagerPersistenceTest : public testing::Test {
protected:
    std::filesystem::path indexPath;

    void SetUp() override {
        static std::atomic<unsigned long long> sequence{0};
        const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto uniqueId = sequence.fetch_add(1);
        indexPath = std::filesystem::temp_directory_path() /
                    ("auroradb-index-" + std::to_string(timestamp) + "-" + std::to_string(uniqueId) + ".idx");
        std::filesystem::remove(indexPath);
    }

    void TearDown() override {
        std::filesystem::remove(indexPath);
    }
};

IndexPage makePersistedLeaf(const unsigned int pageId) {
    IndexPage page{};
    page.pageId = pageId;
    page.type = IndexPageType::Leaf;
    page.keyCount = 2;
    page.parentPageId = 7;
    page.nextLeafPageId = 9;
    page.keys[0] = 42;
    page.refs[0] = RecordRef{3, 4};
    page.keys[1] = 84;
    page.refs[1] = RecordRef{5, 6};
    page.children[0] = 11;
    page.children[1] = 12;
    return page;
}

void expectRecordRef(const RecordRef &actual, const RecordRef &expected) {
    EXPECT_EQ(actual.pageId, expected.pageId);
    EXPECT_EQ(actual.slotId, expected.slotId);
}

void expectPageEquals(const IndexPage &actual, const IndexPage &expected) {
    EXPECT_EQ(actual.pageId, expected.pageId);
    EXPECT_EQ(actual.type, expected.type);
    EXPECT_EQ(actual.keyCount, expected.keyCount);
    EXPECT_EQ(actual.parentPageId, expected.parentPageId);
    EXPECT_EQ(actual.nextLeafPageId, expected.nextLeafPageId);
    for (unsigned short i = 0; i < INDEX_MAX_KEYS; ++i) {
        EXPECT_EQ(actual.keys[i], expected.keys[i]);
        expectRecordRef(actual.refs[i], expected.refs[i]);
    }
    for (unsigned short i = 0; i <= INDEX_MAX_KEYS; ++i) {
        EXPECT_EQ(actual.children[i], expected.children[i]);
    }
}

} // namespace

TEST_F(IndexPageManagerPersistenceTest, CreatesValidEmptyIndexWhenPathDoesNotExist) {
    ASSERT_FALSE(std::filesystem::exists(indexPath));

    IndexPageManager manager(indexPath.string().c_str());

    const IndexHeader header = manager.readHeader();
    EXPECT_NE(header.magicNumber, 0U);
    EXPECT_EQ(header.rootPageId, 1U);
    EXPECT_EQ(header.nextPageId, 2U);

    const IndexPage root = manager.readPage(header.rootPageId);
    EXPECT_EQ(root.pageId, 1U);
    EXPECT_EQ(root.type, IndexPageType::Leaf);
    EXPECT_EQ(root.keyCount, 0U);
    EXPECT_EQ(root.parentPageId, INVALID_INDEX_PAGE_ID);
    EXPECT_EQ(root.nextLeafPageId, INVALID_INDEX_PAGE_ID);
}

TEST_F(IndexPageManagerPersistenceTest, PersistsHeaderAndPageAcrossManagerReopen) {
    const IndexHeader expectedHeader{0xA0110A, 7, 8};
    const IndexPage expectedPage = makePersistedLeaf(5);

    {
        IndexPageManager manager(indexPath.string().c_str());
        manager.writeHeader(expectedHeader);
        manager.writePage(expectedPage);
    }

    IndexPageManager reopenedManager(indexPath.string().c_str());
    const IndexHeader actualHeader = reopenedManager.readHeader();
    EXPECT_EQ(actualHeader.magicNumber, expectedHeader.magicNumber);
    EXPECT_EQ(actualHeader.rootPageId, expectedHeader.rootPageId);
    EXPECT_EQ(actualHeader.nextPageId, expectedHeader.nextPageId);
    expectPageEquals(reopenedManager.readPage(expectedPage.pageId), expectedPage);
}

TEST_F(IndexPageManagerPersistenceTest, AllocatedPageIdsAdvanceDurablyAcrossManagerReopen) {
    unsigned int firstPageId = INVALID_INDEX_PAGE_ID;
    unsigned int secondPageId = INVALID_INDEX_PAGE_ID;
    {
        IndexPageManager manager(indexPath.string().c_str());
        firstPageId = manager.allocatePage();
        secondPageId = manager.allocatePage();
        EXPECT_EQ(firstPageId, 2U);
        EXPECT_EQ(secondPageId, 3U);
    }

    IndexPageManager reopenedManager(indexPath.string().c_str());
    EXPECT_EQ(reopenedManager.readHeader().nextPageId, 4U);
    EXPECT_EQ(reopenedManager.allocatePage(), 4U);
    EXPECT_EQ(reopenedManager.readHeader().nextPageId, 5U);
}

TEST_F(IndexPageManagerPersistenceTest, ReopensTreeWithKeysOnBothLeavesAfterLeafRootSplit) {
    {
        BPlusTree tree(indexPath.string().c_str());
        for (long long key = 1; key <= INDEX_MAX_KEYS + 1; ++key) {
            tree.insert(key, RecordRef{static_cast<unsigned int>(key), 0});
        }
    }

    BPlusTree reopenedTree(indexPath.string().c_str());
    RecordRef found{};
    ASSERT_TRUE(reopenedTree.search(1, found));
    expectRecordRef(found, RecordRef{1, 0});
    ASSERT_TRUE(reopenedTree.search(INDEX_MAX_KEYS + 1, found));
    expectRecordRef(found, RecordRef{INDEX_MAX_KEYS + 1, 0});
}

TEST_F(IndexPageManagerPersistenceTest, ReadsIndexPageThroughSharedCacheOnlyOnce) {
    IndexPageManager manager(indexPath.string().c_str());
    const IndexPage expectedPage = manager.readPage(1);
    PageCache cache(2);

    expectPageEquals(manager.readCachedPage(cache, 1), expectedPage);
    expectPageEquals(manager.readCachedPage(cache, 1), expectedPage);

    const CacheMetrics metrics = cache.metrics();
    EXPECT_EQ(metrics.reads, 1U);
    EXPECT_EQ(metrics.hits, 1U);
}
