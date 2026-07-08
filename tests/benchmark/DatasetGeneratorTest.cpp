#include <gtest/gtest.h>

#include <algorithm>
#include <climits>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "../../src/benchmark/include/DatasetGenerator.h"
#include "../../src/index/include/BPlusTree.h"
#include "../../src/storage/include/PageManager.h"

namespace dataset_generator_test {

using RenameOperation = std::function<void(const std::filesystem::path &, const std::filesystem::path &)>;

void setRenameOperationForTesting(RenameOperation operation);
void resetRenameOperationForTesting();

} // namespace dataset_generator_test

class DatasetBuilderTest : public testing::Test {
protected:
    std::filesystem::path temporaryDirectory;

    void SetUp() override {
        temporaryDirectory = std::filesystem::temp_directory_path() /
                             ("auroradb-dataset-builder-" +
                              std::to_string(std::random_device{}()));
        std::filesystem::create_directories(temporaryDirectory);
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(temporaryDirectory, error);
    }
};

namespace {

void writeTextFile(const std::filesystem::path &path, const char *contents) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(file);
    file << contents;
}

std::string readTextFile(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

} // namespace

TEST(RecordGeneratorTest, UniformProducesEveryKeyExactlyOnce) {
    DatasetConfig config{32, KeyDistribution::Uniform, 1.0, 0xA0DB2026ULL, {}, {}};
    RecordGenerator generator(config);
    std::vector<long long> keys;

    while (generator.hasNext()) {
        keys.push_back(generator.next().chaveBusca);
    }

    std::sort(keys.begin(), keys.end());
    ASSERT_EQ(keys.size(), 32U);
    for (long long key = 1; key <= 32; ++key) {
        EXPECT_EQ(keys[static_cast<std::size_t>(key - 1)], key);
    }
}

TEST(RecordGeneratorTest, SameConfigurationProducesIdenticalRecords) {
    DatasetConfig config{32, KeyDistribution::Uniform, 1.0, 0xA0DB2026ULL, {}, {}};
    RecordGenerator first(config);
    RecordGenerator second(config);

    while (first.hasNext()) {
        const Registro expected = first.next();
        const Registro actual = second.next();
        EXPECT_EQ(actual.id, expected.id);
        EXPECT_EQ(actual.chaveBusca, expected.chaveBusca);
        EXPECT_EQ(std::memcmp(actual.extra, expected.extra, sizeof(actual.extra)), 0);
    }
    EXPECT_FALSE(second.hasNext());
}

TEST(RecordGeneratorTest, UniformUsesStableSeededFisherYatesPermutation) {
    DatasetConfig config{32, KeyDistribution::Uniform, 1.0, 0xA0DB2026ULL, {}, {}};
    RecordGenerator generator(config);
    const std::vector<long long> expectedPrefix{3, 11, 31, 24, 4, 21, 22, 15};

    for (const long long expectedKey : expectedPrefix) {
        ASSERT_TRUE(generator.hasNext());
        EXPECT_EQ(generator.next().chaveBusca, expectedKey);
    }
}

TEST(RecordGeneratorTest, ZipfUsesStableSeededSequence) {
    DatasetConfig config{16000, KeyDistribution::Zipf, 1.0, 0xA0DB2026ULL, {}, {}};
    RecordGenerator generator(config);
    const std::vector<long long> expectedPrefix{250, 61, 5, 1, 259, 13,
                                                19, 29, 15444, 3, 1533, 3792};

    for (const long long expectedKey : expectedPrefix) {
        ASSERT_TRUE(generator.hasNext());
        EXPECT_EQ(generator.next().chaveBusca, expectedKey);
    }
}

TEST(RecordGeneratorTest, ZipfIsDeterministicAndKeepsKeysInDomain) {
    DatasetConfig config{160000, KeyDistribution::Zipf, 1.0, 0xA0DB2026ULL, {}, {}};
    RecordGenerator first(config);
    RecordGenerator second(config);
    std::size_t rankOneCount = 0;
    std::size_t rankTenCount = 0;
    std::size_t rankHundredCount = 0;
    std::size_t ranks101To1000Count = 0;
    std::size_t ranks1001To10000Count = 0;

    while (first.hasNext()) {
        const Registro expected = first.next();
        const Registro actual = second.next();
        EXPECT_EQ(actual.chaveBusca, expected.chaveBusca);
        EXPECT_GE(expected.chaveBusca, 1);
        EXPECT_LE(expected.chaveBusca, 160000);
        rankOneCount += expected.chaveBusca == 1;
        rankTenCount += expected.chaveBusca == 10;
        rankHundredCount += expected.chaveBusca == 100;
        ranks101To1000Count += expected.chaveBusca >= 101 && expected.chaveBusca <= 1000;
        ranks1001To10000Count += expected.chaveBusca >= 1001 && expected.chaveBusca <= 10000;
    }

    EXPECT_GT(rankOneCount, 0U);
    EXPECT_GT(rankTenCount, 0U);
    EXPECT_GT(rankHundredCount, 0U);
    EXPECT_GT(rankOneCount, rankTenCount);
    EXPECT_GT(rankTenCount, rankHundredCount);
    EXPECT_GT(ranks101To1000Count, 0U);
    EXPECT_GT(ranks1001To10000Count, 0U);
}

TEST(RecordGeneratorTest, RejectsNonPageAlignedOrInvalidZipfConfiguration) {
    EXPECT_THROW(RecordGenerator(DatasetConfig{0, KeyDistribution::Uniform, 1.0, 1, {}, {}}),
                 std::invalid_argument);
    EXPECT_THROW(RecordGenerator(DatasetConfig{17, KeyDistribution::Uniform, 1.0, 1, {}, {}}),
                 std::invalid_argument);
    EXPECT_THROW(RecordGenerator(DatasetConfig{16, KeyDistribution::Zipf, 0.0, 1, {}, {}}),
                 std::invalid_argument);
    EXPECT_THROW(RecordGenerator(DatasetConfig{16, KeyDistribution::Zipf,
                                                std::numeric_limits<double>::quiet_NaN(), 1, {}, {}}),
                 std::invalid_argument);
    EXPECT_THROW(RecordGenerator(DatasetConfig{16, KeyDistribution::Zipf,
                                                std::numeric_limits<double>::infinity(), 1, {}, {}}),
                 std::invalid_argument);
}

TEST(RecordGeneratorTest, RejectsUnknownDistribution) {
    EXPECT_THROW(RecordGenerator(DatasetConfig{16, static_cast<KeyDistribution>(2), 1.0, 1, {}, {}}),
                 std::invalid_argument);
}

TEST(RecordGeneratorTest, RejectsRecordCountThatCannotFitInRegistroId) {
    if (std::numeric_limits<std::size_t>::max() <= static_cast<std::size_t>(LLONG_MAX)) {
        GTEST_SKIP() << "size_t cannot represent a value greater than LLONG_MAX";
    }

    const std::size_t tooLargeRecordCount = static_cast<std::size_t>(LLONG_MAX) + 1U;
    EXPECT_THROW(RecordGenerator(DatasetConfig{tooLargeRecordCount, KeyDistribution::Uniform,
                                                1.0, 1, {}, {}}),
                 std::invalid_argument);
}

TEST(RecordGeneratorTest, RejectsRecordCountThatCannotFitInPageIds) {
    const std::size_t maximumPageCount = std::numeric_limits<unsigned int>::max();
    if (maximumPageCount > std::numeric_limits<std::size_t>::max() / 16U) {
        GTEST_SKIP() << "size_t cannot represent a record count beyond the page id range";
    }

    const std::size_t tooLargeRecordCount = (maximumPageCount + 1U) * 16U;
    EXPECT_THROW(RecordGenerator(DatasetConfig{tooLargeRecordCount, KeyDistribution::Uniform,
                                                1.0, 1, {}, {}}),
                 std::invalid_argument);
}

TEST_F(DatasetBuilderTest, PersistsPagesAndIndexesEveryGeneratedRecord) {
    DatasetConfig config{32, KeyDistribution::Uniform, 1.0, 0xA0DB2026ULL,
                         temporaryDirectory / "uniform.db", temporaryDirectory / "uniform.idx"};

    const DatasetSummary summary = DatasetBuilder{}.build(config);

    EXPECT_EQ(summary.recordCount, 32U);
    EXPECT_EQ(summary.pageCount, 2U);
    EXPECT_FALSE(std::filesystem::exists(summary.dataPath.string() + ".auroradb-backup-data"));
    EXPECT_FALSE(std::filesystem::exists(summary.indexPath.string() + ".auroradb-backup-index"));
    PageManager dataManager(config.dataPath.string().c_str());
    BPlusTree tree(config.indexPath.string().c_str());
    for (long long key = 1; key <= 32; ++key) {
        RecordRef ref{};
        ASSERT_TRUE(tree.search(key, ref));
        const Page page = dataManager.readPage(ref.pageId);
        ASSERT_LT(ref.slotId, 16U);
        EXPECT_EQ(page.registro[ref.slotId].chaveBusca, key);
    }
}

TEST_F(DatasetBuilderTest, RejectsEmptyOrIdenticalOutputPathsBeforeFilesystemEffects) {
    const std::filesystem::path existingPath = temporaryDirectory / "existing.db";
    const std::filesystem::path indexPath = temporaryDirectory / "index.idx";
    writeTextFile(existingPath, "existing data");
    writeTextFile(indexPath, "existing index");

    EXPECT_THROW(DatasetBuilder{}.build(DatasetConfig{16, KeyDistribution::Uniform, 1.0,
                                                       0xA0DB2026ULL, {}, indexPath}),
                 std::invalid_argument);
    EXPECT_EQ(readTextFile(indexPath), "existing index");

    EXPECT_THROW(DatasetBuilder{}.build(DatasetConfig{16, KeyDistribution::Uniform, 1.0,
                                                       0xA0DB2026ULL, existingPath, existingPath}),
                 std::invalid_argument);
    EXPECT_EQ(readTextFile(existingPath), "existing data");
}

TEST_F(DatasetBuilderTest, RejectsEquivalentOutputPathAliasesBeforeFilesystemEffects) {
    const std::filesystem::path outputPath = temporaryDirectory / "same.db";
    const std::filesystem::path aliasPath = temporaryDirectory / "alias" / ".." / "same.db";
    writeTextFile(outputPath, "existing data");

    EXPECT_THROW(DatasetBuilder{}.build(DatasetConfig{16, KeyDistribution::Uniform, 1.0,
                                                       0xA0DB2026ULL, aliasPath, outputPath}),
                 std::invalid_argument);
    EXPECT_EQ(readTextFile(outputPath), "existing data");
}

TEST_F(DatasetBuilderTest, PreservesExistingTargetsWhenBuildFailsBeforePublishing) {
    const std::filesystem::path dataPath = temporaryDirectory / "existing.db";
    const std::filesystem::path indexPath = temporaryDirectory / "missing" / "index.idx";
    writeTextFile(dataPath, "existing data");

    EXPECT_THROW(DatasetBuilder{}.build(DatasetConfig{32, KeyDistribution::Uniform, 1.0,
                                                       0xA0DB2026ULL, dataPath, indexPath}),
                 std::runtime_error);
    EXPECT_EQ(readTextFile(dataPath), "existing data");
    EXPECT_FALSE(std::filesystem::exists(dataPath.string() + ".auroradb-building-data"));
    EXPECT_FALSE(std::filesystem::exists(indexPath.string() + ".auroradb-building-index"));
}

TEST_F(DatasetBuilderTest, RestoresBothTargetsWhenSecondPublicationFails) {
    const std::filesystem::path dataPath = temporaryDirectory / "existing.db";
    const std::filesystem::path indexPath = temporaryDirectory / "existing.idx";
    writeTextFile(dataPath, "existing data");
    writeTextFile(indexPath, "existing index");

    const std::filesystem::path normalizedDataPath = std::filesystem::absolute(dataPath).lexically_normal();
    const std::filesystem::path normalizedIndexPath = std::filesystem::absolute(indexPath).lexically_normal();
    const std::filesystem::path temporaryIndexPath =
        std::filesystem::path(normalizedIndexPath.string() + ".auroradb-building-index");

    dataset_generator_test::setRenameOperationForTesting(
        [&temporaryIndexPath, &normalizedIndexPath](const std::filesystem::path &from,
                                                     const std::filesystem::path &to) {
            if (from == temporaryIndexPath && to == normalizedIndexPath) {
                throw std::runtime_error("forced second publication failure");
            }
            std::error_code error;
            std::filesystem::rename(from, to, error);
            if (error) {
                throw std::runtime_error("unexpected rename failure");
            }
        });

    EXPECT_THROW(DatasetBuilder{}.build(DatasetConfig{32, KeyDistribution::Uniform, 1.0,
                                                       0xA0DB2026ULL, dataPath, indexPath}),
                 std::runtime_error);
    dataset_generator_test::resetRenameOperationForTesting();

    EXPECT_EQ(readTextFile(dataPath), "existing data");
    EXPECT_EQ(readTextFile(indexPath), "existing index");
    EXPECT_FALSE(std::filesystem::exists(normalizedDataPath.string() + ".auroradb-building-data"));
    EXPECT_FALSE(std::filesystem::exists(normalizedIndexPath.string() + ".auroradb-building-index"));
    EXPECT_FALSE(std::filesystem::exists(normalizedDataPath.string() + ".auroradb-backup-data"));
    EXPECT_FALSE(std::filesystem::exists(normalizedIndexPath.string() + ".auroradb-backup-index"));
}

TEST_F(DatasetBuilderTest, ReopenedTreeResolvesEveryKeyAfterLeafSplit) {
    DatasetConfig config{80, KeyDistribution::Uniform, 1.0, 0xA0DB2026ULL,
                         temporaryDirectory / "split.db", temporaryDirectory / "split.idx"};

    DatasetBuilder{}.build(config);

    PageManager dataManager(config.dataPath.string().c_str());
    BPlusTree tree(config.indexPath.string().c_str());
    for (long long key = 1; key <= 80; ++key) {
        RecordRef ref{};
        ASSERT_TRUE(tree.search(key, ref));
        const Page page = dataManager.readPage(ref.pageId);
        EXPECT_EQ(page.registro[ref.slotId].chaveBusca, key);
    }
}

TEST_F(DatasetBuilderTest, ReopenedTreeReturnsEveryZipfDuplicateThroughSearchAll) {
    DatasetConfig config{160, KeyDistribution::Zipf, 1.0, 0xA0DB2026ULL,
                         temporaryDirectory / "zipf.db", temporaryDirectory / "zipf.idx"};
    RecordGenerator generator(config);
    std::unordered_map<long long, std::size_t> expectedCounts;
    while (generator.hasNext()) {
        ++expectedCounts[generator.next().chaveBusca];
    }

    const auto duplicate = std::find_if(expectedCounts.begin(), expectedCounts.end(),
                                        [](const auto &entry) { return entry.second > 1; });
    ASSERT_NE(duplicate, expectedCounts.end());
    DatasetBuilder{}.build(config);

    PageManager dataManager(config.dataPath.string().c_str());
    BPlusTree tree(config.indexPath.string().c_str());
    const std::vector<RecordRef> refs = tree.searchAll(duplicate->first);
    ASSERT_EQ(refs.size(), duplicate->second);
    for (const RecordRef ref : refs) {
        const Page page = dataManager.readPage(ref.pageId);
        EXPECT_EQ(page.registro[ref.slotId].chaveBusca, duplicate->first);
    }
}
