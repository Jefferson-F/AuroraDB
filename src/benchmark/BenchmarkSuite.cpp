#include "include/BenchmarkSuite.h"

#include <algorithm>
#include <fstream>
#include <ostream>
#include <stdexcept>

#include "../cache/include/PageCache.h"
#include "../index/include/IndexPageManager.h"
#include "../storage/include/PageManager.h"
#include "include/AccessStrategy.h"
#include "include/WorkloadGenerator.h"

namespace {

constexpr std::size_t kDefaultCacheFrameCount = 1024;
constexpr std::size_t kDefaultMeasurementCount = 50;
constexpr std::size_t kDefaultWarmupCount = 100;
constexpr std::uint64_t kDefaultQuerySeed = 0xA0DB2027ULL;

struct DatasetFiles {
    const char *name;
    std::filesystem::path dataPath;
    std::filesystem::path indexPath;
};

const char *cacheScenarioName(const CacheScenario scenario) {
    return scenario == CacheScenario::Cold ? "cold" : "warm";
}

std::size_t percentageTarget(const std::size_t totalRecordCount, const std::size_t percent) {
    return std::max<std::size_t>(1, (totalRecordCount * percent) / 100);
}

void validateBenchmarkConfig(const BenchmarkSuiteConfig &config) {
    if (config.dataDirectory.empty()) {
        throw std::invalid_argument("Benchmark data directory must not be empty");
    }
    if (config.cacheFrameCount == 0) {
        throw std::invalid_argument("Benchmark cache frame count must be greater than zero");
    }
    if (config.measurementCount == 0) {
        throw std::invalid_argument("Benchmark measurement count must be greater than zero");
    }
    if (config.warmupCount == 0) {
        throw std::invalid_argument("Benchmark warmup count must be greater than zero");
    }
}

void validateDatasetFiles(const DatasetFiles &dataset) {
    if (!std::filesystem::is_regular_file(dataset.dataPath)) {
        throw std::invalid_argument("Benchmark data file is missing");
    }
    if (!std::filesystem::is_regular_file(dataset.indexPath)) {
        throw std::invalid_argument("Benchmark index file is missing");
    }
}

void appendResults(std::vector<BenchmarkResult> &destination, std::vector<BenchmarkResult> source) {
    destination.insert(destination.end(),
                       std::make_move_iterator(source.begin()),
                       std::make_move_iterator(source.end()));
}

void writeCsvHeader(std::ostream &output) {
    output << "strategy,dataset,cache_scenario,selectivity,repetition,lower_bound,upper_bound,"
              "target_cardinality,actual_cardinality,result_count,page_reads,wall_time_ns,cpu_time_ns\n";
}

void writeCsvRow(std::ostream &output, const BenchmarkResult &result) {
    output << result.strategyName << ','
           << result.datasetName << ','
           << cacheScenarioName(result.cacheScenario) << ','
           << result.selectivityLabel << ','
           << result.repetition << ','
           << result.lowerBound << ','
           << result.upperBound << ','
           << result.targetCardinality << ','
           << result.actualCardinality << ','
           << result.resultCount << ','
           << result.pageReads << ','
           << result.wallTimeNanoseconds << ','
           << result.cpuTimeNanoseconds << '\n';
}

QueryWorkload buildWorkload(const DatasetProfile &profile,
                            const BenchmarkSelectivity &selectivity,
                            const BenchmarkSuiteConfig &config,
                            const bool generateWarmup) {
    const WorkloadConfig workloadConfig{
        selectivity.targetCardinality,
        config.measurementCount,
        config.warmupCount,
        config.querySeed,
        generateWarmup
    };
    return WorkloadGenerator(profile).generate(workloadConfig);
}

} // namespace

std::vector<BenchmarkSelectivity> defaultBenchmarkSelectivities(const std::size_t totalRecordCount) {
    return {
        {"tuple", 1},
        {"1%", percentageTarget(totalRecordCount, 1)},
        {"5%", percentageTarget(totalRecordCount, 5)},
        {"10%", percentageTarget(totalRecordCount, 10)},
        {"15%", percentageTarget(totalRecordCount, 15)},
        {"20%", percentageTarget(totalRecordCount, 20)},
        {"25%", percentageTarget(totalRecordCount, 25)},
        {"50%", percentageTarget(totalRecordCount, 50)},
        {"100%", totalRecordCount}
    };
}

BenchmarkSuiteConfig defaultBenchmarkSuiteConfig(const std::filesystem::path &dataDirectory) {
    return BenchmarkSuiteConfig{
        dataDirectory,
        kDefaultCacheFrameCount,
        kDefaultMeasurementCount,
        kDefaultWarmupCount,
        kDefaultQuerySeed,
        {}
    };
}

void BenchmarkCsvWriter::write(std::ostream &output, const std::vector<BenchmarkResult> &results) {
    writeCsvHeader(output);
    for (const BenchmarkResult &result : results) {
        writeCsvRow(output, result);
    }
}

std::vector<BenchmarkResult> BenchmarkSuite::run(const BenchmarkSuiteConfig &config) const {
    validateBenchmarkConfig(config);

    std::vector<BenchmarkResult> allResults;
    const std::vector<DatasetFiles> datasets{
        {"uniform", config.dataDirectory / "uniform.db", config.dataDirectory / "uniform.idx"},
        {"zipf", config.dataDirectory / "zipf.db", config.dataDirectory / "zipf.idx"}
    };

    for (const DatasetFiles &dataset : datasets) {
        validateDatasetFiles(dataset);
        const DatasetProfile profile = DatasetProfile::load(dataset.dataPath);
        const std::vector<BenchmarkSelectivity> selectivities =
            config.selectivities.empty() ? defaultBenchmarkSelectivities(profile.totalRecordCount())
                                         : config.selectivities;

        for (const BenchmarkSelectivity &selectivity : selectivities) {
            for (const CacheScenario cacheScenario : {CacheScenario::Cold, CacheScenario::Warm}) {
                const QueryWorkload workload = buildWorkload(profile,
                                                             selectivity,
                                                             config,
                                                             cacheScenario == CacheScenario::Warm);
                const BenchmarkScenario scenario{dataset.name, cacheScenario, selectivity.label};

                {
                    PageCache cache(config.cacheFrameCount);
                    PageManager dataManager(dataset.dataPath.string().c_str());
                    FullTableScanStrategy strategy(dataManager, cache);
                    BenchmarkRunner runner(cache);
                    appendResults(allResults, runner.run(strategy, workload, scenario));
                }
                {
                    PageCache cache(config.cacheFrameCount);
                    PageManager dataManager(dataset.dataPath.string().c_str());
                    IndexPageManager indexManager(dataset.indexPath.string().c_str());
                    BPlusTreeStrategy strategy(indexManager, dataManager, cache);
                    BenchmarkRunner runner(cache);
                    appendResults(allResults, runner.run(strategy, workload, scenario));
                }
            }
        }
    }

    return allResults;
}

std::size_t runBenchmarkToCsv(const BenchmarkSuiteConfig &config,
                              std::ostream &output,
                              std::ostream *progressOutput) {
    validateBenchmarkConfig(config);
    writeCsvHeader(output);
    output.flush();

    std::size_t totalRows = 0;
    const std::vector<DatasetFiles> datasets{
        {"uniform", config.dataDirectory / "uniform.db", config.dataDirectory / "uniform.idx"},
        {"zipf", config.dataDirectory / "zipf.db", config.dataDirectory / "zipf.idx"}
    };

    for (const DatasetFiles &dataset : datasets) {
        validateDatasetFiles(dataset);
        const DatasetProfile profile = DatasetProfile::load(dataset.dataPath);
        const std::vector<BenchmarkSelectivity> selectivities =
            config.selectivities.empty() ? defaultBenchmarkSelectivities(profile.totalRecordCount())
                                         : config.selectivities;

        for (const BenchmarkSelectivity &selectivity : selectivities) {
            for (const CacheScenario cacheScenario : {CacheScenario::Cold, CacheScenario::Warm}) {
                const QueryWorkload workload = buildWorkload(profile,
                                                             selectivity,
                                                             config,
                                                             cacheScenario == CacheScenario::Warm);
                const BenchmarkScenario scenario{dataset.name, cacheScenario, selectivity.label};

                const auto executeAndWrite = [&](AccessStrategy &strategy, PageCache &cache) {
                    if (progressOutput != nullptr) {
                        *progressOutput << '[' << dataset.name << "] " << strategy.name() << ' '
                                        << cacheScenarioName(cacheScenario) << ' '
                                        << selectivity.label << '\n';
                    }

                    BenchmarkRunner runner(cache);
                    const std::vector<BenchmarkResult> results = runner.run(strategy, workload, scenario);
                    for (const BenchmarkResult &result : results) {
                        writeCsvRow(output, result);
                    }
                    totalRows += results.size();
                    output.flush();

                    if (progressOutput != nullptr) {
                        *progressOutput << "wrote " << results.size()
                                        << " rows, total " << totalRows << '\n';
                        progressOutput->flush();
                    }
                };

                {
                    PageCache cache(config.cacheFrameCount);
                    PageManager dataManager(dataset.dataPath.string().c_str());
                    FullTableScanStrategy strategy(dataManager, cache);
                    executeAndWrite(strategy, cache);
                }
                {
                    PageCache cache(config.cacheFrameCount);
                    PageManager dataManager(dataset.dataPath.string().c_str());
                    IndexPageManager indexManager(dataset.indexPath.string().c_str());
                    BPlusTreeStrategy strategy(indexManager, dataManager, cache);
                    executeAndWrite(strategy, cache);
                }
            }
        }
    }

    return totalRows;
}

std::size_t runBenchmarkToCsv(const BenchmarkSuiteConfig &config, const std::filesystem::path &outputPath) {
    return runBenchmarkToCsv(config, outputPath, nullptr);
}

std::size_t runBenchmarkToCsv(const BenchmarkSuiteConfig &config,
                              const std::filesystem::path &outputPath,
                              std::ostream *progressOutput) {
    if (outputPath.empty()) {
        throw std::invalid_argument("Benchmark output path must not be empty");
    }

    std::ofstream output(outputPath);
    if (!output) {
        throw std::runtime_error("Unable to open benchmark output CSV");
    }
    return runBenchmarkToCsv(config, output, progressOutput);
}
