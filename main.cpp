#include <filesystem>
#include <iostream>
#include <string>

#include "src/benchmark/include/BenchmarkSuite.h"
#include "src/benchmark/include/DatasetGenerator.h"

namespace {

constexpr std::size_t kBenchmarkRecordCount = 1'000'000;
constexpr double kZipfExponent = 1.0;
constexpr std::uint64_t kDataSeed = 0xA0DB2026ULL;

void printUsage() {
    std::cerr << "Usage:\n"
              << "  AuroraDB generate-datasets <output-directory>\n"
              << "  AuroraDB run-benchmark <benchmark-data-directory> <output-csv>\n";
}

const char *distributionName(KeyDistribution distribution) {
    return distribution == KeyDistribution::Uniform ? "uniform" : "zipf";
}

} // namespace

int main(int argc, char *argv[]) {
    if (argc < 2) {
        printUsage();
        return 1;
    }

    try {
        const std::string command = argv[1];
        if (command == "generate-datasets") {
            if (argc != 3) {
                printUsage();
                return 1;
            }

            const std::filesystem::path directory = argv[2];
            std::filesystem::create_directories(directory);

            const DatasetBuilder builder;
            for (const KeyDistribution distribution : {KeyDistribution::Uniform, KeyDistribution::Zipf}) {
                const std::string name = distributionName(distribution);
                const DatasetConfig config{kBenchmarkRecordCount,
                                           distribution,
                                           kZipfExponent,
                                           kDataSeed,
                                           directory / (name + ".db"),
                                           directory / (name + ".idx")};
                const DatasetSummary summary = builder.build(config);
                std::cout << name << ": " << summary.recordCount << " records, "
                          << summary.pageCount << " pages\n";
            }
            return 0;
        }

        if (command == "run-benchmark") {
            if (argc != 4) {
                printUsage();
                return 1;
            }

            BenchmarkSuiteConfig config = defaultBenchmarkSuiteConfig(argv[2]);
            const std::size_t resultCount = runBenchmarkToCsv(config, argv[3], &std::cout);
            std::cout << "benchmark: " << resultCount << " result rows written to " << argv[3] << '\n';
            return 0;
        }
    } catch (const std::exception &error) {
        std::cerr << "AuroraDB command failed: " << error.what() << '\n';
        return 2;
    }

    printUsage();
    return 1;
}
