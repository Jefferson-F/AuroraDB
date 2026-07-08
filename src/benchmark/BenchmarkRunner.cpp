#include "include/BenchmarkRunner.h"

#include <chrono>
#include <ctime>

#include "../cache/include/PageCache.h"
#include "include/AccessStrategy.h"

namespace {

std::int64_t toNanoseconds(const std::clock_t ticks) {
    return static_cast<std::int64_t>(
        (static_cast<long double>(ticks) * 1000000000.0L) / static_cast<long double>(CLOCKS_PER_SEC));
}

} // namespace

BenchmarkRunner::BenchmarkRunner(PageCache &pageCache)
    : pageCache(pageCache) {
}

std::vector<BenchmarkResult> BenchmarkRunner::run(AccessStrategy &strategy,
                                                  const QueryWorkload &workload,
                                                  const BenchmarkScenario &scenario) {
    std::vector<BenchmarkResult> results;
    results.reserve(workload.measurement.size());

    if (scenario.cacheScenario == CacheScenario::Warm) {
        pageCache.clear();
        for (const RangeQuery &query : workload.warmup) {
            (void) strategy.execute(query);
        }
        pageCache.resetMetrics();
    }

    for (std::size_t repetition = 0; repetition < workload.measurement.size(); ++repetition) {
        const RangeQuery &query = workload.measurement[repetition];
        if (scenario.cacheScenario == CacheScenario::Cold) {
            pageCache.clear();
            pageCache.resetMetrics();
        }

        const std::size_t readsBefore = pageCache.metrics().reads;
        const std::clock_t cpuBefore = std::clock();
        const auto wallBefore = std::chrono::steady_clock::now();

        const std::vector<Registro> records = strategy.execute(query);

        const auto wallAfter = std::chrono::steady_clock::now();
        const std::clock_t cpuAfter = std::clock();
        const std::size_t readsAfter = pageCache.metrics().reads;

        results.push_back({
            strategy.name(),
            scenario.datasetName,
            scenario.cacheScenario,
            scenario.selectivityLabel,
            repetition,
            query.lowerBound,
            query.upperBound,
            query.targetCardinality,
            query.actualCardinality,
            records.size(),
            readsAfter - readsBefore,
            std::chrono::duration_cast<std::chrono::nanoseconds>(wallAfter - wallBefore).count(),
            toNanoseconds(cpuAfter - cpuBefore)
        });
    }

    return results;
}
