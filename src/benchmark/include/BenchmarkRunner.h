#ifndef AURORADB_BENCHMARKRUNNER_H
#define AURORADB_BENCHMARKRUNNER_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "WorkloadGenerator.h"

class AccessStrategy;
class PageCache;

enum class CacheScenario {
    Cold,
    Warm
};

struct BenchmarkScenario {
    std::string datasetName;
    CacheScenario cacheScenario;
    std::string selectivityLabel;
};

struct BenchmarkResult {
    std::string strategyName;
    std::string datasetName;
    CacheScenario cacheScenario;
    std::string selectivityLabel;
    std::size_t repetition;
    long long lowerBound;
    long long upperBound;
    std::size_t targetCardinality;
    std::size_t actualCardinality;
    std::size_t resultCount;
    std::size_t pageReads;
    std::int64_t wallTimeNanoseconds;
    std::int64_t cpuTimeNanoseconds;
};

class BenchmarkRunner {
public:
    explicit BenchmarkRunner(PageCache &pageCache);

    std::vector<BenchmarkResult> run(AccessStrategy &strategy,
                                     const QueryWorkload &workload,
                                     const BenchmarkScenario &scenario);

private:
    PageCache &pageCache;
};

#endif // AURORADB_BENCHMARKRUNNER_H
