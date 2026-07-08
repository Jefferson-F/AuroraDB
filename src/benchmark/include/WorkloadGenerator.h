#ifndef AURORADB_WORKLOADGENERATOR_H
#define AURORADB_WORKLOADGENERATOR_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <utility>
#include <vector>

struct KeyFrequency {
    long long key;
    std::size_t frequency;
    std::size_t cumulativeCount;
};

class DatasetProfile {
public:
    static DatasetProfile load(const std::filesystem::path &dataPath);
    static DatasetProfile fromFrequencies(const std::vector<std::pair<long long, std::size_t>> &frequencies);

    std::size_t totalRecordCount() const;
    std::size_t distinctKeyCount() const;
    long long minimumKey() const;
    long long maximumKey() const;
    std::size_t countInRange(long long lowerBound, long long upperBound) const;
    const std::vector<KeyFrequency> &entries() const;

private:
    std::vector<KeyFrequency> frequencies;
    std::size_t totalCount{};
};

struct RangeQuery {
    long long lowerBound;
    long long upperBound;
    std::size_t targetCardinality;
    std::size_t actualCardinality;

    bool operator==(const RangeQuery &other) const;
};

struct WorkloadConfig {
    std::size_t targetCardinality;
    std::size_t measurementCount;
    std::size_t warmupCount;
    std::uint64_t seed;
    bool generateWarmup;
};

struct QueryWorkload {
    std::vector<RangeQuery> measurement;
    std::vector<RangeQuery> warmup;
};

class WorkloadGenerator {
public:
    explicit WorkloadGenerator(const DatasetProfile &profile);

    QueryWorkload generate(const WorkloadConfig &config) const;

private:
    const DatasetProfile &profile;
};

#endif // AURORADB_WORKLOADGENERATOR_H
