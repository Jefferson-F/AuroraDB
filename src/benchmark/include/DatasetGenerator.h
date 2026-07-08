#ifndef AURORADB_DATASETGENERATOR_H
#define AURORADB_DATASETGENERATOR_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <random>
#include <vector>

#include "../../storage/include/Registro.h"

enum class KeyDistribution { Uniform, Zipf };

struct DatasetConfig {
    std::size_t recordCount;
    KeyDistribution distribution;
    double zipfExponent;
    std::uint64_t seed;
    std::filesystem::path dataPath;
    std::filesystem::path indexPath;
};

struct DatasetSummary {
    std::size_t recordCount;
    std::size_t pageCount;
    KeyDistribution distribution;
    std::uint64_t seed;
    std::filesystem::path dataPath;
    std::filesystem::path indexPath;
};

class RecordGenerator {
public:
    explicit RecordGenerator(const DatasetConfig &config);
    bool hasNext() const;
    Registro next();

private:
    DatasetConfig config;
    std::mt19937_64 randomEngine;
    std::size_t nextRecordIndex{};
    std::vector<long long> uniformKeys;
    std::vector<double> zipfCdf;

    long long nextKey();
    Registro makeRecord(long long key) const;
};

class DatasetBuilder {
public:
    DatasetSummary build(const DatasetConfig &config) const;
};

#endif // AURORADB_DATASETGENERATOR_H
