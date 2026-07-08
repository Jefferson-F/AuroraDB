#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "../../src/benchmark/include/AccessStrategy.h"
#include "../../src/benchmark/include/BenchmarkRunner.h"
#include "../../src/cache/include/PageCache.h"

namespace {

class CacheTouchingStrategy final : public AccessStrategy {
public:
    explicit CacheTouchingStrategy(PageCache &cache)
        : cache(cache) {
        cache.registerSource(kSourceId,
                             sizeof(int),
                             [](const unsigned int pageId, std::vector<std::byte> &bytes) {
                                 bytes.resize(sizeof(int));
                                 bytes[0] = static_cast<std::byte>(pageId);
                             },
                             [](unsigned int, const std::vector<std::byte> &) {});
    }

    const char *name() const override {
        return "fake_strategy";
    }

    std::vector<Registro> execute(const RangeQuery &query) override {
        executedQueries.push_back(query);
        const unsigned int pageId = static_cast<unsigned int>(query.lowerBound);
        (void) cache.pin(CacheKey{kSourceId, pageId}, sizeof(int));
        cache.unpin(CacheKey{kSourceId, pageId});

        std::vector<Registro> records(query.actualCardinality);
        for (std::size_t index = 0; index < records.size(); ++index) {
            records[index].id = static_cast<long long>(index);
            records[index].chaveBusca = query.lowerBound;
        }
        return records;
    }

    std::vector<RangeQuery> executedQueries;

private:
    static constexpr unsigned int kSourceId = 9101;

    PageCache &cache;
};

BenchmarkScenario makeScenario(CacheScenario cacheScenario) {
    return {
        "uniform",
        cacheScenario,
        "tuple"
    };
}

} // namespace

TEST(BenchmarkRunnerTest, ColdCacheClearsBeforeEveryMeasurementQuery) {
    PageCache cache(4);
    CacheTouchingStrategy strategy(cache);
    BenchmarkRunner runner(cache);
    const QueryWorkload workload{
        {RangeQuery{1, 1, 1, 1}, RangeQuery{1, 1, 1, 1}},
        {}
    };

    const std::vector<BenchmarkResult> results = runner.run(strategy, workload, makeScenario(CacheScenario::Cold));

    ASSERT_EQ(results.size(), 2U);
    EXPECT_EQ(results[0].pageReads, 1U);
    EXPECT_EQ(results[1].pageReads, 1U);
    EXPECT_EQ(strategy.executedQueries.size(), 2U);
}

TEST(BenchmarkRunnerTest, WarmCacheRunsWarmupBeforeMeasurementAndKeepsCacheHot) {
    PageCache cache(4);
    CacheTouchingStrategy strategy(cache);
    BenchmarkRunner runner(cache);
    const QueryWorkload workload{
        {RangeQuery{1, 1, 1, 1}},
        {RangeQuery{1, 1, 1, 1}}
    };

    const std::vector<BenchmarkResult> results = runner.run(strategy, workload, makeScenario(CacheScenario::Warm));

    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0].pageReads, 0U);
    ASSERT_EQ(strategy.executedQueries.size(), 2U);
    EXPECT_EQ(strategy.executedQueries[0], workload.warmup[0]);
    EXPECT_EQ(strategy.executedQueries[1], workload.measurement[0]);
}

TEST(BenchmarkRunnerTest, ResultsPreserveScenarioQueryAndExecutionMetadata) {
    PageCache cache(4);
    CacheTouchingStrategy strategy(cache);
    BenchmarkRunner runner(cache);
    const QueryWorkload workload{
        {RangeQuery{2, 4, 7, 3}},
        {}
    };

    const std::vector<BenchmarkResult> results = runner.run(strategy, workload, makeScenario(CacheScenario::Cold));

    ASSERT_EQ(results.size(), 1U);
    const BenchmarkResult &result = results.front();
    EXPECT_EQ(result.strategyName, "fake_strategy");
    EXPECT_EQ(result.datasetName, "uniform");
    EXPECT_EQ(result.cacheScenario, CacheScenario::Cold);
    EXPECT_EQ(result.selectivityLabel, "tuple");
    EXPECT_EQ(result.repetition, 0U);
    EXPECT_EQ(result.lowerBound, 2);
    EXPECT_EQ(result.upperBound, 4);
    EXPECT_EQ(result.targetCardinality, 7U);
    EXPECT_EQ(result.actualCardinality, 3U);
    EXPECT_EQ(result.resultCount, 3U);
    EXPECT_EQ(result.pageReads, 1U);
    EXPECT_GE(result.wallTimeNanoseconds, 0LL);
    EXPECT_GE(result.cpuTimeNanoseconds, 0LL);
}
