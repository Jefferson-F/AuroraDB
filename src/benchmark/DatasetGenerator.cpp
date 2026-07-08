#include "include/DatasetGenerator.h"

#include "../index/include/BPlusTree.h"
#include "../storage/include/PageManager.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

void validateRecordGeneratorConfig(const DatasetConfig &config) {
    if (config.recordCount == 0 || config.recordCount % 16 != 0) {
        throw std::invalid_argument("Record count must be a non-zero multiple of 16");
    }
    if (config.recordCount > static_cast<std::size_t>(LLONG_MAX)) {
        throw std::invalid_argument("Record count cannot exceed the Registro id range");
    }
    if (config.recordCount / 16U > std::numeric_limits<unsigned int>::max()) {
        throw std::invalid_argument("Record count cannot exceed the Page id range");
    }
    if (config.distribution != KeyDistribution::Uniform && config.distribution != KeyDistribution::Zipf) {
        throw std::invalid_argument("Unknown key distribution");
    }
    if (config.distribution == KeyDistribution::Zipf &&
        (!std::isfinite(config.zipfExponent) || config.zipfExponent <= 0.0)) {
        throw std::invalid_argument("Zipf exponent must be positive");
    }
}

std::uint64_t boundedRandom(std::mt19937_64 &engine, std::uint64_t upperInclusive) {
    const std::uint64_t range = upperInclusive + 1;
    const std::uint64_t rejectionThreshold = -range % range;
    while (true) {
        const std::uint64_t value = engine();
        if (value >= rejectionThreshold) {
            return value % range;
        }
    }
}

std::filesystem::path normalizeOutputPath(const std::filesystem::path &path) {
    std::error_code error;
    const std::filesystem::path absolutePath = std::filesystem::absolute(path, error);
    if (error) {
        throw std::invalid_argument("Unable to normalize dataset output path");
    }
    return absolutePath.lexically_normal();
}

DatasetConfig normalizeOutputPaths(const DatasetConfig &config) {
    if (config.dataPath.empty() || config.indexPath.empty()) {
        throw std::invalid_argument("Dataset output paths must be distinct and non-empty");
    }

    DatasetConfig normalizedConfig = config;
    normalizedConfig.dataPath = normalizeOutputPath(config.dataPath);
    normalizedConfig.indexPath = normalizeOutputPath(config.indexPath);
    if (normalizedConfig.dataPath == normalizedConfig.indexPath) {
        throw std::invalid_argument("Dataset output paths must be distinct and non-empty");
    }
    return normalizedConfig;
}

std::filesystem::path temporaryPath(const std::filesystem::path &outputPath, const char *suffix) {
    return std::filesystem::path(outputPath.string() + suffix);
}

void removePathOrThrow(const std::filesystem::path &path, const char *message) {
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) {
        throw std::runtime_error(message);
    }
}

void removePathIgnoringErrors(const std::filesystem::path &path) {
    std::error_code error;
    std::filesystem::remove(path, error);
}

using RenameOperation = std::function<void(const std::filesystem::path &, const std::filesystem::path &)>;

void defaultRenameOperation(const std::filesystem::path &from, const std::filesystem::path &to) {
    std::error_code error;
    std::filesystem::rename(from, to, error);
    if (error) {
        throw std::runtime_error("Unable to move dataset file");
    }
}

RenameOperation renameOperation = defaultRenameOperation;

void movePathOrThrow(const std::filesystem::path &from, const std::filesystem::path &to) {
    renameOperation(from, to);
}

bool pathExistsOrThrow(const std::filesystem::path &path, const char *message) {
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error) {
        throw std::runtime_error(message);
    }
    return exists;
}

void moveExistingPathToBackup(const std::filesystem::path &outputPath,
                              const std::filesystem::path &backupPath, bool &backupCreated) {
    if (!pathExistsOrThrow(outputPath, "Unable to inspect dataset output file")) {
        return;
    }
    movePathOrThrow(outputPath, backupPath);
    backupCreated = true;
}

void restoreBackup(const std::filesystem::path &backupPath, const std::filesystem::path &outputPath,
                   const bool backupCreated) {
    if (!backupCreated) {
        return;
    }

    removePathIgnoringErrors(outputPath);
    try {
        movePathOrThrow(backupPath, outputPath);
    } catch (...) {
        // Preserve the backup when rollback itself cannot complete.
    }
}

} // namespace

namespace dataset_generator_test {

void setRenameOperationForTesting(RenameOperation operation) {
    renameOperation = std::move(operation);
}

void resetRenameOperationForTesting() {
    renameOperation = defaultRenameOperation;
}

} // namespace dataset_generator_test

RecordGenerator::RecordGenerator(const DatasetConfig &config)
    : config(config), randomEngine(config.seed) {
    validateRecordGeneratorConfig(config);

    if (config.distribution == KeyDistribution::Uniform) {
        uniformKeys.reserve(config.recordCount);
        for (std::size_t key = 1; key <= config.recordCount; ++key) {
            uniformKeys.push_back(static_cast<long long>(key));
        }
        for (std::size_t index = uniformKeys.size(); index > 1; --index) {
            const std::size_t swapIndex = static_cast<std::size_t>(boundedRandom(randomEngine, index - 1));
            std::swap(uniformKeys[index - 1], uniformKeys[swapIndex]);
        }
    } else {
        long double totalWeight = 0.0L;
        zipfCdf.reserve(config.recordCount);
        for (std::size_t rank = 1; rank <= config.recordCount; ++rank) {
            totalWeight += 1.0L / std::pow(static_cast<long double>(rank), config.zipfExponent);
            zipfCdf.push_back(static_cast<double>(totalWeight));
        }
        for (double &entry : zipfCdf) {
            entry /= static_cast<double>(totalWeight);
        }
        zipfCdf.back() = 1.0;
    }
}

bool RecordGenerator::hasNext() const {
    return nextRecordIndex < config.recordCount;
}

Registro RecordGenerator::next() {
    if (!hasNext()) {
        throw std::out_of_range("No more records available");
    }

    const long long key = nextKey();
    Registro record = makeRecord(key);
    ++nextRecordIndex;
    return record;
}

long long RecordGenerator::nextKey() {
    if (config.distribution == KeyDistribution::Uniform) {
        return uniformKeys[nextRecordIndex];
    }

    const long double unit = static_cast<long double>(randomEngine()) /
                             (static_cast<long double>(randomEngine.max()) + 1.0L);
    const auto key = std::lower_bound(zipfCdf.begin(), zipfCdf.end(), static_cast<double>(unit));
    return static_cast<long long>(std::distance(zipfCdf.begin(), key) + 1);
}

Registro RecordGenerator::makeRecord(long long key) const {
    Registro record{};
    record.id = static_cast<long long>(nextRecordIndex + 1);
    record.chaveBusca = key;
    for (std::size_t i = 0; i < sizeof(record.extra); ++i) {
        record.extra[i] = static_cast<char>((record.id + static_cast<long long>(i)) % 127);
    }
    return record;
}

DatasetSummary DatasetBuilder::build(const DatasetConfig &config) const {
    const DatasetConfig normalizedConfig = normalizeOutputPaths(config);
    RecordGenerator generator(normalizedConfig);

    const std::filesystem::path temporaryDataPath =
        temporaryPath(normalizedConfig.dataPath, ".auroradb-building-data");
    const std::filesystem::path temporaryIndexPath =
        temporaryPath(normalizedConfig.indexPath, ".auroradb-building-index");
    const std::filesystem::path backupDataPath =
        temporaryPath(normalizedConfig.dataPath, ".auroradb-backup-data");
    const std::filesystem::path backupIndexPath =
        temporaryPath(normalizedConfig.indexPath, ".auroradb-backup-index");
    if (temporaryDataPath == normalizedConfig.dataPath || temporaryDataPath == normalizedConfig.indexPath ||
        temporaryIndexPath == normalizedConfig.dataPath || temporaryIndexPath == normalizedConfig.indexPath ||
        backupDataPath == normalizedConfig.dataPath || backupDataPath == normalizedConfig.indexPath ||
        backupIndexPath == normalizedConfig.dataPath || backupIndexPath == normalizedConfig.indexPath ||
        temporaryDataPath == temporaryIndexPath || temporaryDataPath == backupDataPath ||
        temporaryDataPath == backupIndexPath || temporaryIndexPath == backupDataPath ||
        temporaryIndexPath == backupIndexPath || backupDataPath == backupIndexPath) {
        throw std::invalid_argument("Dataset temporary paths must not overlap output paths");
    }

    const std::size_t pageCount = normalizedConfig.recordCount / 16;
    bool dataBackupCreated = false;
    bool indexBackupCreated = false;
    bool dataPublished = false;
    bool indexPublished = false;

    try {
        removePathOrThrow(temporaryDataPath, "Unable to recreate temporary data file");
        removePathOrThrow(temporaryIndexPath, "Unable to recreate temporary index file");
        if (pathExistsOrThrow(backupDataPath, "Unable to inspect dataset backup file") ||
            pathExistsOrThrow(backupIndexPath, "Unable to inspect dataset backup file")) {
            throw std::runtime_error("Dataset backup file already exists");
        }

        {
            PageManager dataManager(temporaryDataPath.string().c_str());
            BPlusTree tree(temporaryIndexPath.string().c_str());

            for (std::size_t pageIndex = 0; pageIndex < pageCount; ++pageIndex) {
                const unsigned int pageId = static_cast<unsigned int>(pageIndex + 1);
                Page page{};
                page.id = pageId;

                for (unsigned short slotId = 0; slotId < 16; ++slotId) {
                    page.registro[slotId] = generator.next();
                }

                dataManager.writePage(page);
                for (unsigned short slotId = 0; slotId < 16; ++slotId) {
                    const Registro &record = page.registro[slotId];
                    tree.insert(record.chaveBusca, RecordRef{pageId, slotId});
                }
            }
        }

        moveExistingPathToBackup(normalizedConfig.dataPath, backupDataPath, dataBackupCreated);
        moveExistingPathToBackup(normalizedConfig.indexPath, backupIndexPath, indexBackupCreated);
        movePathOrThrow(temporaryDataPath, normalizedConfig.dataPath);
        dataPublished = true;
        movePathOrThrow(temporaryIndexPath, normalizedConfig.indexPath);
        indexPublished = true;
    } catch (...) {
        if (dataPublished) {
            removePathIgnoringErrors(normalizedConfig.dataPath);
        }
        if (indexPublished) {
            removePathIgnoringErrors(normalizedConfig.indexPath);
        }
        restoreBackup(backupDataPath, normalizedConfig.dataPath, dataBackupCreated);
        restoreBackup(backupIndexPath, normalizedConfig.indexPath, indexBackupCreated);
        removePathIgnoringErrors(temporaryDataPath);
        removePathIgnoringErrors(temporaryIndexPath);
        throw;
    }

    removePathIgnoringErrors(backupDataPath);
    removePathIgnoringErrors(backupIndexPath);

    return DatasetSummary{normalizedConfig.recordCount, pageCount, normalizedConfig.distribution,
                          normalizedConfig.seed, normalizedConfig.dataPath, normalizedConfig.indexPath};
}
