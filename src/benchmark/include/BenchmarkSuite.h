#ifndef AURORADB_BENCHMARKSUITE_H
#define AURORADB_BENCHMARKSUITE_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

#include "BenchmarkRunner.h"

struct BenchmarkSelectivity {
    std::string label;
    std::size_t targetCardinality;
};

struct BenchmarkSuiteConfig {
    std::filesystem::path dataDirectory;
    std::size_t cacheFrameCount;
    std::size_t measurementCount;
    std::size_t warmupCount;
    std::uint64_t querySeed;
    std::vector<BenchmarkSelectivity> selectivities;
};

std::vector<BenchmarkSelectivity> defaultBenchmarkSelectivities(std::size_t totalRecordCount);
BenchmarkSuiteConfig defaultBenchmarkSuiteConfig(const std::filesystem::path &dataDirectory);

class BenchmarkCsvWriter {
public:
    static void write(std::ostream &output, const std::vector<BenchmarkResult> &results);
};

class BenchmarkSuite {
public:
    std::vector<BenchmarkResult> run(const BenchmarkSuiteConfig &config) const;
};

std::size_t runBenchmarkToCsv(const BenchmarkSuiteConfig &config, std::ostream &output, std::ostream *progressOutput);
std::size_t runBenchmarkToCsv(const BenchmarkSuiteConfig &config, const std::filesystem::path &outputPath);
std::size_t runBenchmarkToCsv(const BenchmarkSuiteConfig &config,
                              const std::filesystem::path &outputPath,
                              std::ostream *progressOutput);

#endif // AURORADB_BENCHMARKSUITE_H
