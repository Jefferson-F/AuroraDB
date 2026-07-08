#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include "../../src/benchmark/include/WorkloadGenerator.h"

#include "../../src/storage/include/PageManager.h"

namespace {

DatasetProfile makeProfile(const std::initializer_list<std::pair<long long, std::size_t>> frequencies) {
    return DatasetProfile::fromFrequencies({frequencies.begin(), frequencies.end()});
}

class DatasetProfileTest : public testing::Test {
protected:
    std::filesystem::path databasePath;

    void SetUp() override {
        databasePath = std::filesystem::temp_directory_path() /
                       ("auroradb-workload-profile-" + std::to_string(std::random_device{}()) + ".db");

        PageManager manager(databasePath.string().c_str());
        manager.writePage(makePage(1, {1, 2, 2, 3, 3, 3, 1, 2, 3, 1, 2, 3, 1, 2, 3, 1}));
        manager.writePage(makePage(2, {3, 2, 1, 3, 2, 1, 3, 2, 1, 3, 2, 1, 3, 2, 1, 3}));
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove(databasePath, error);
    }

private:
    static Page makePage(const unsigned int id, const std::initializer_list<long long> keys) {
        Page page{};
        page.id = id;
        std::size_t slot = 0;
        for (const long long key : keys) {
            page.registro[slot].id = static_cast<long long>(id) * 16 + static_cast<long long>(slot);
            page.registro[slot].chaveBusca = key;
            ++slot;
        }
        return page;
    }
};

TEST_F(DatasetProfileTest, LoadsSortedFrequenciesAndInclusiveRangeCounts) {
    const DatasetProfile profile = DatasetProfile::load(databasePath);

    ASSERT_EQ(profile.totalRecordCount(), 32U);
    ASSERT_EQ(profile.distinctKeyCount(), 3U);
    EXPECT_EQ(profile.minimumKey(), 1);
    EXPECT_EQ(profile.maximumKey(), 3);
    ASSERT_EQ(profile.entries().size(), 3U);
    EXPECT_EQ(profile.entries()[0].key, 1);
    EXPECT_EQ(profile.entries()[0].frequency, 10U);
    EXPECT_EQ(profile.entries()[0].cumulativeCount, 10U);
    EXPECT_EQ(profile.entries()[1].key, 2);
    EXPECT_EQ(profile.entries()[1].frequency, 10U);
    EXPECT_EQ(profile.entries()[1].cumulativeCount, 20U);
    EXPECT_EQ(profile.entries()[2].key, 3);
    EXPECT_EQ(profile.entries()[2].frequency, 12U);
    EXPECT_EQ(profile.entries()[2].cumulativeCount, 32U);
    EXPECT_EQ(profile.countInRange(2, 2), 10U);
    EXPECT_EQ(profile.countInRange(2, 3), 22U);
    EXPECT_EQ(profile.countInRange(0, 1), 10U);
    EXPECT_EQ(profile.countInRange(4, 10), 0U);
    EXPECT_EQ(profile.countInRange(3, 2), 0U);
}

TEST(WorkloadGeneratorTest, RejectsEmptyDataFile) {
    const std::filesystem::path databasePath = std::filesystem::temp_directory_path() /
                                               ("auroradb-empty-profile-" +
                                                std::to_string(std::random_device{}()) + ".db");
    {
        PageManager manager(databasePath.string().c_str());
    }

    EXPECT_THROW(DatasetProfile::load(databasePath), std::invalid_argument);

    std::error_code error;
    std::filesystem::remove(databasePath, error);
}

TEST(WorkloadGeneratorTest, RejectsMissingDataFileWithoutCreatingIt) {
    const std::filesystem::path databasePath = std::filesystem::temp_directory_path() /
                                               ("auroradb-missing-profile-" +
                                                std::to_string(std::random_device{}()) + ".db");
    std::error_code error;
    std::filesystem::remove(databasePath, error);
    ASSERT_FALSE(std::filesystem::exists(databasePath));

    try {
        (void) DatasetProfile::load(databasePath);
        FAIL() << "Expected missing data file to be rejected";
    } catch (const std::invalid_argument &exception) {
        EXPECT_NE(std::string(exception.what()).find("does not exist"), std::string::npos);
    }

    EXPECT_FALSE(std::filesystem::exists(databasePath));
}

TEST(WorkloadGeneratorTest, RejectsMinimumAndMaximumKeyForEmptyProfile) {
    const DatasetProfile profile;

    EXPECT_THROW((void) profile.minimumKey(), std::logic_error);
    EXPECT_THROW((void) profile.maximumKey(), std::logic_error);
}

TEST(WorkloadGeneratorTest, GeneratesUniformRangeQueryAtTargetCardinality) {
    const DatasetProfile profile = makeProfile({{10, 1}, {20, 1}, {30, 1}, {40, 1}});
    const WorkloadGenerator generator(profile);

    const QueryWorkload workload = generator.generate({2, 4, 0, 0, false});

    ASSERT_EQ(workload.measurement.size(), 4U);
    EXPECT_TRUE(workload.warmup.empty());
    for (const RangeQuery &query : workload.measurement) {
        EXPECT_LE(query.lowerBound, query.upperBound);
        EXPECT_EQ(query.targetCardinality, 2U);
        EXPECT_EQ(query.actualCardinality, profile.countInRange(query.lowerBound, query.upperBound));
        if (query.lowerBound != profile.maximumKey()) {
            EXPECT_EQ(query.actualCardinality, 2U);
        }
    }
}

TEST(WorkloadGeneratorTest, ChoosesClosestCardinalityAfterHeavyZipfKey) {
    const DatasetProfile profile = makeProfile({{1, 8}, {2, 1}, {3, 1}, {4, 1}});
    const WorkloadGenerator generator(profile);

    const QueryWorkload workload = generator.generate({5, 4, 0, 0, false});

    ASSERT_EQ(workload.measurement.size(), 4U);
    const auto query = std::find_if(workload.measurement.begin(), workload.measurement.end(),
                                    [](const RangeQuery &candidate) {
                                        return candidate.lowerBound == 2;
                                    });
    ASSERT_NE(query, workload.measurement.end());
    EXPECT_EQ(query->upperBound, 4);
    EXPECT_EQ(query->targetCardinality, 5U);
    EXPECT_EQ(query->actualCardinality, 3U);
    EXPECT_EQ(profile.countInRange(query->lowerBound, query->upperBound), 3U);
}

TEST(WorkloadGeneratorTest, RejectsOversizedTargetCardinality) {
    const DatasetProfile profile = makeProfile({{10, 1}, {20, 1}, {30, 1}});
    const WorkloadGenerator generator(profile);

    EXPECT_THROW((void) generator.generate({std::numeric_limits<std::size_t>::max(), 50, 0, 0, false}),
                 std::invalid_argument);
}

TEST(WorkloadGeneratorTest, GeneratesDistinctMeasurementRangesWhenTargetIsBelowTotal) {
    const DatasetProfile profile = makeProfile({{10, 1}, {20, 1}, {30, 1}, {40, 1}, {50, 1}, {60, 1}, {70, 1}});
    const WorkloadGenerator generator(profile);

    const QueryWorkload workload = generator.generate({3, 5, 0, 17, false});

    ASSERT_EQ(workload.measurement.size(), 5U);
    std::set<std::pair<long long, long long>> ranges;
    for (const RangeQuery &query : workload.measurement) {
        ranges.emplace(query.lowerBound, query.upperBound);
        EXPECT_EQ(query.targetCardinality, 3U);
        EXPECT_EQ(query.actualCardinality, profile.countInRange(query.lowerBound, query.upperBound));
    }
    EXPECT_EQ(ranges.size(), workload.measurement.size());
}

TEST(WorkloadGeneratorTest, RepeatsCanonicalQueryWhenTargetEqualsTotal) {
    const DatasetProfile profile = makeProfile({{10, 2}, {20, 3}, {30, 4}});
    const WorkloadGenerator generator(profile);

    const QueryWorkload workload = generator.generate({profile.totalRecordCount(), 4, 0, 99, false});

    ASSERT_EQ(workload.measurement.size(), 4U);
    for (const RangeQuery &query : workload.measurement) {
        EXPECT_EQ(query.lowerBound, profile.minimumKey());
        EXPECT_EQ(query.upperBound, profile.maximumKey());
        EXPECT_EQ(query.targetCardinality, profile.totalRecordCount());
        EXPECT_EQ(query.actualCardinality, profile.totalRecordCount());
    }
}

TEST(WorkloadGeneratorTest, GeneratesDeterministicWarmupWithoutChangingMeasurementCount) {
    const DatasetProfile profile = makeProfile({{1, 1}, {2, 2}, {3, 3}, {4, 4}, {5, 5}, {6, 6}});
    const WorkloadGenerator generator(profile);
    const WorkloadConfig config{4, 3, 5, 12345, true};

    const QueryWorkload first = generator.generate(config);
    const QueryWorkload second = generator.generate(config);

    EXPECT_EQ(first.measurement.size(), config.measurementCount);
    EXPECT_EQ(first.warmup.size(), config.warmupCount);
    EXPECT_EQ(first.warmup, second.warmup);
}

TEST(WorkloadGeneratorTest, RepeatedCallsWithSameConfigAndProfileProduceEqualWorkloads) {
    const DatasetProfile profile = makeProfile({{1, 4}, {2, 3}, {3, 2}, {4, 1}, {5, 2}, {6, 3}});
    const WorkloadGenerator generator(profile);
    const WorkloadConfig config{5, 4, 3, 67890, true};

    const QueryWorkload first = generator.generate(config);
    const QueryWorkload second = generator.generate(config);

    EXPECT_EQ(first.measurement, second.measurement);
    EXPECT_EQ(first.warmup, second.warmup);
}

TEST(WorkloadGeneratorTest, RejectsInvalidWorkloadConfigurationsClearly) {
    const DatasetProfile profile = makeProfile({{10, 1}, {20, 1}, {30, 1}});
    const WorkloadGenerator generator(profile);

    const auto expectInvalid = [&](const WorkloadConfig &config, const std::string &messageFragment) {
        try {
            (void) generator.generate(config);
            FAIL() << "Expected invalid workload configuration to be rejected";
        } catch (const std::invalid_argument &exception) {
            EXPECT_NE(std::string(exception.what()).find(messageFragment), std::string::npos)
                << exception.what();
        }
    };

    expectInvalid({0, 1, 0, 1, false}, "targetCardinality");
    expectInvalid({profile.totalRecordCount() + 1, 1, 0, 1, false}, "targetCardinality");
    expectInvalid({1, 0, 0, 1, false}, "measurementCount");
    expectInvalid({1, 1, 0, 1, true}, "warmupCount");
}

TEST(WorkloadGeneratorTest, RejectsMeasurementCountThatExceedsAvailableDistinctRanges) {
    const DatasetProfile profile = makeProfile({{10, 1}, {20, 1}, {30, 1}});
    const WorkloadGenerator generator(profile);

    EXPECT_THROW((void) generator.generate({2, 4, 0, 1, false}), std::runtime_error);
}

} // namespace
