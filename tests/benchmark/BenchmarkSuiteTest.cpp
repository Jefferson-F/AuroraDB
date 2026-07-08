#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "../../src/benchmark/include/BenchmarkSuite.h"
#include "../../src/benchmark/include/DatasetGenerator.h"

namespace {

class BenchmarkSuiteTest : public testing::Test {
protected:
    std::filesystem::path temporaryDirectory;

    void SetUp() override {
        static std::atomic<unsigned long long> sequence{0};
        const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto uniqueId = sequence.fetch_add(1);
        temporaryDirectory = std::filesystem::temp_directory_path() /
                             ("auroradb-benchmark-suite-" + std::to_string(timestamp) + "-" +
                              std::to_string(uniqueId));
        std::filesystem::create_directories(temporaryDirectory);
    }

    void TearDown() override {
        std::filesystem::remove_all(temporaryDirectory);
    }

    void buildDataset(const std::string &name, const KeyDistribution distribution) const {
        const DatasetConfig config{
            64,
            distribution,
            1.0,
            0xA0DB2026ULL,
            temporaryDirectory / (name + ".db"),
            temporaryDirectory / (name + ".idx")
        };
        DatasetBuilder{}.build(config);
    }
};

std::size_t countLines(const std::filesystem::path &path) {
    std::ifstream input(path);
    std::size_t lines = 0;
    std::string line;
    while (std::getline(input, line)) {
        ++lines;
    }
    return lines;
}

} // namespace

TEST(BenchmarkSelectivityTest, BuildsTargetsFromProfileSize) {
    const std::vector<BenchmarkSelectivity> selectivities = defaultBenchmarkSelectivities(100);

    ASSERT_EQ(selectivities.size(), 9U);
    EXPECT_EQ(selectivities[0].label, "tuple");
    EXPECT_EQ(selectivities[0].targetCardinality, 1U);
    EXPECT_EQ(selectivities[1].label, "1%");
    EXPECT_EQ(selectivities[1].targetCardinality, 1U);
    EXPECT_EQ(selectivities[2].label, "5%");
    EXPECT_EQ(selectivities[2].targetCardinality, 5U);
    EXPECT_EQ(selectivities[8].label, "100%");
    EXPECT_EQ(selectivities[8].targetCardinality, 100U);
}

TEST(BenchmarkSuiteConfigTest, DefaultConfigUsesReducedWarmupCountForFeasibleRuns) {
    const BenchmarkSuiteConfig config = defaultBenchmarkSuiteConfig("benchmark-data");

    EXPECT_EQ(config.measurementCount, 50U);
    EXPECT_EQ(config.warmupCount, 100U);
}

TEST(BenchmarkCsvWriterTest, WritesHeaderAndEscapedRows) {
    std::ostringstream output;
    const std::vector<BenchmarkResult> results{
        BenchmarkResult{"b_plus_tree", "uniform", CacheScenario::Cold, "1%", 7, 10, 20, 5, 4, 4, 3, 1000, 900}
    };

    BenchmarkCsvWriter::write(output, results);

    const std::string csv = output.str();
    EXPECT_NE(csv.find("strategy,dataset,cache_scenario,selectivity,repetition"), std::string::npos);
    EXPECT_NE(csv.find("b_plus_tree,uniform,cold,1%,7,10,20,5,4,4,3,1000,900"), std::string::npos);
}

TEST_F(BenchmarkSuiteTest, RunsSmallDatasetsAcrossStrategiesDatasetsAndCacheScenarios) {
    buildDataset("uniform", KeyDistribution::Uniform);
    buildDataset("zipf", KeyDistribution::Zipf);
    const BenchmarkSuiteConfig config{
        temporaryDirectory,
        16,
        2,
        3,
        0xA0DB2027ULL,
        {BenchmarkSelectivity{"tuple", 1}, BenchmarkSelectivity{"100%", 64}}
    };

    const std::vector<BenchmarkResult> results = BenchmarkSuite{}.run(config);

    ASSERT_EQ(results.size(), 32U);
    bool sawFullScan = false;
    bool sawBTree = false;
    bool sawUniform = false;
    bool sawZipf = false;
    bool sawCold = false;
    bool sawWarm = false;
    for (const BenchmarkResult &result : results) {
        sawFullScan = sawFullScan || result.strategyName == "full_table_scan";
        sawBTree = sawBTree || result.strategyName == "b_plus_tree";
        sawUniform = sawUniform || result.datasetName == "uniform";
        sawZipf = sawZipf || result.datasetName == "zipf";
        sawCold = sawCold || result.cacheScenario == CacheScenario::Cold;
        sawWarm = sawWarm || result.cacheScenario == CacheScenario::Warm;
        EXPECT_GT(result.resultCount, 0U);
    }
    EXPECT_TRUE(sawFullScan);
    EXPECT_TRUE(sawBTree);
    EXPECT_TRUE(sawUniform);
    EXPECT_TRUE(sawZipf);
    EXPECT_TRUE(sawCold);
    EXPECT_TRUE(sawWarm);
}

TEST_F(BenchmarkSuiteTest, RunBenchmarkWritesCsvFile) {
    buildDataset("uniform", KeyDistribution::Uniform);
    buildDataset("zipf", KeyDistribution::Zipf);
    const std::filesystem::path outputPath = temporaryDirectory / "results.csv";
    const BenchmarkSuiteConfig config{
        temporaryDirectory,
        16,
        1,
        1,
        0xA0DB2027ULL,
        {BenchmarkSelectivity{"tuple", 1}}
    };

    const std::size_t resultCount = runBenchmarkToCsv(config, outputPath);

    EXPECT_EQ(resultCount, 8U);
    EXPECT_TRUE(std::filesystem::exists(outputPath));
    EXPECT_EQ(countLines(outputPath), resultCount + 1);
}

TEST_F(BenchmarkSuiteTest, RunBenchmarkWritesCsvIncrementallyAndReportsProgress) {
    buildDataset("uniform", KeyDistribution::Uniform);
    buildDataset("zipf", KeyDistribution::Zipf);
    const BenchmarkSuiteConfig config{
        temporaryDirectory,
        16,
        1,
        1,
        0xA0DB2027ULL,
        {BenchmarkSelectivity{"tuple", 1}}
    };
    std::ostringstream csvOutput;
    std::ostringstream progressOutput;

    const std::size_t resultCount = runBenchmarkToCsv(config, csvOutput, &progressOutput);

    EXPECT_EQ(resultCount, 8U);
    EXPECT_NE(csvOutput.str().find("strategy,dataset,cache_scenario"), std::string::npos);
    EXPECT_NE(csvOutput.str().find("full_table_scan"), std::string::npos);
    EXPECT_NE(csvOutput.str().find("b_plus_tree"), std::string::npos);
    EXPECT_NE(progressOutput.str().find("[uniform] full_table_scan cold tuple"), std::string::npos);
    EXPECT_NE(progressOutput.str().find("total 8"), std::string::npos);
}

TEST_F(BenchmarkSuiteTest, DefaultSuiteConfigDerivesSelectivitiesFromEachDataset) {
    buildDataset("uniform", KeyDistribution::Uniform);
    buildDataset("zipf", KeyDistribution::Zipf);
    BenchmarkSuiteConfig config = defaultBenchmarkSuiteConfig(temporaryDirectory);
    config.measurementCount = 1;
    config.warmupCount = 1;
    config.cacheFrameCount = 16;

    const std::vector<BenchmarkResult> results = BenchmarkSuite{}.run(config);

    EXPECT_EQ(results.size(), 72U);
}
