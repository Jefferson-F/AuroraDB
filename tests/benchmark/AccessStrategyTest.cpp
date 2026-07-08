#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <memory>
#include <vector>

#include "../../src/benchmark/include/AccessStrategy.h"
#include "../../src/benchmark/include/WorkloadGenerator.h"
#include "../../src/cache/include/PageCache.h"
#include "../../src/index/include/BPlusTree.h"
#include "../../src/index/include/IndexPageManager.h"
#include "../../src/storage/include/PageManager.h"

namespace {

class AccessStrategyTest : public testing::Test {
protected:
    std::filesystem::path temporaryDirectory;
    std::filesystem::path databasePath;
    std::filesystem::path indexPath;

    void SetUp() override {
        static std::atomic<unsigned long long> sequence{0};
        const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto uniqueId = sequence.fetch_add(1);
        temporaryDirectory = std::filesystem::temp_directory_path() /
                             ("auroradb-access-strategy-" + std::to_string(timestamp) + "-" +
                              std::to_string(uniqueId));
        std::filesystem::create_directories(temporaryDirectory);
        databasePath = temporaryDirectory / "aurora.db";
        indexPath = temporaryDirectory / "aurora.idx";

        Page firstPage = makePage(1, 100);
        Page secondPage = makePage(2, 200);
        firstPage.registro[3].chaveBusca = 20;
        firstPage.registro[4].chaveBusca = 30;
        secondPage.registro[1].chaveBusca = 25;
        secondPage.registro[2].chaveBusca = 40;

        {
            PageManager dataManager(databasePath.string().c_str());
            dataManager.writePage(firstPage);
            dataManager.writePage(secondPage);
        }
        {
            BPlusTree builder(indexPath.string().c_str());
            builder.insert(20, RecordRef{1, 3});
            builder.insert(30, RecordRef{1, 4});
            builder.insert(25, RecordRef{2, 1});
            builder.insert(40, RecordRef{2, 2});
        }
    }

    void TearDown() override {
        std::filesystem::remove_all(temporaryDirectory);
    }

private:
    static Page makePage(const unsigned int pageId, const long long seed) {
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
};

std::vector<Registro> sortedByKeyThenId(std::vector<Registro> records) {
    std::sort(records.begin(), records.end(), [](const Registro &left, const Registro &right) {
        return left.chaveBusca != right.chaveBusca ? left.chaveBusca < right.chaveBusca : left.id < right.id;
    });
    return records;
}

void expectSameRecords(std::vector<Registro> left, std::vector<Registro> right) {
    left = sortedByKeyThenId(std::move(left));
    right = sortedByKeyThenId(std::move(right));

    ASSERT_EQ(left.size(), right.size());
    for (std::size_t index = 0; index < left.size(); ++index) {
        EXPECT_EQ(left[index].id, right[index].id);
        EXPECT_EQ(left[index].chaveBusca, right[index].chaveBusca);
    }
}

} // namespace

TEST_F(AccessStrategyTest, StrategiesExposeStableNames) {
    PageCache scanCache(8);
    PageCache indexCache(8);
    PageManager scanDataManager(databasePath.string().c_str());
    PageManager indexDataManager(databasePath.string().c_str());
    IndexPageManager indexManager(indexPath.string().c_str());

    FullTableScanStrategy scanStrategy(scanDataManager, scanCache);
    BPlusTreeStrategy treeStrategy(indexManager, indexDataManager, indexCache);

    EXPECT_STREQ(scanStrategy.name(), "full_table_scan");
    EXPECT_STREQ(treeStrategy.name(), "b_plus_tree");
}

TEST_F(AccessStrategyTest, StrategiesReturnTheSameRecordsForRangeQuery) {
    PageCache scanCache(8);
    PageCache indexCache(8);
    PageManager scanDataManager(databasePath.string().c_str());
    PageManager indexDataManager(databasePath.string().c_str());
    IndexPageManager indexManager(indexPath.string().c_str());
    FullTableScanStrategy scanStrategy(scanDataManager, scanCache);
    BPlusTreeStrategy treeStrategy(indexManager, indexDataManager, indexCache);

    const RangeQuery query{20, 30, 3, 3};

    expectSameRecords(scanStrategy.execute(query), treeStrategy.execute(query));
    EXPECT_GT(scanCache.metrics().reads, 0U);
    EXPECT_GT(indexCache.metrics().reads, 0U);
}

TEST_F(AccessStrategyTest, StrategiesCanBeExecutedPolymorphically) {
    PageCache scanCache(8);
    PageCache indexCache(8);
    PageManager scanDataManager(databasePath.string().c_str());
    PageManager indexDataManager(databasePath.string().c_str());
    IndexPageManager indexManager(indexPath.string().c_str());
    FullTableScanStrategy scanStrategy(scanDataManager, scanCache);
    BPlusTreeStrategy treeStrategy(indexManager, indexDataManager, indexCache);
    std::vector<AccessStrategy *> strategies{&scanStrategy, &treeStrategy};

    const RangeQuery query{20, 30, 3, 3};

    for (AccessStrategy *strategy : strategies) {
        const std::vector<Registro> records = strategy->execute(query);
        EXPECT_EQ(records.size(), 3U);
    }
}
