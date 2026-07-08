#include "include/WorkloadGenerator.h"

#include <algorithm>
#include <filesystem>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <stdexcept>

#include "../storage/include/PageManager.h"

namespace {

constexpr std::uint64_t kWarmupSeedMask = 0x9E3779B97F4A7C15ULL;

RangeQuery makeCanonicalQuery(const DatasetProfile &profile, const std::size_t targetCardinality) {
    return {
        profile.minimumKey(),
        profile.maximumKey(),
        targetCardinality,
        profile.totalRecordCount()
    };
}

RangeQuery generateCalibratedQuery(const DatasetProfile &profile,
                                   const std::size_t targetCardinality,
                                   const std::size_t startIndex) {
    const std::vector<KeyFrequency> &entries = profile.entries();
    const KeyFrequency &startEntry = entries[startIndex];
    const std::size_t beforeStart = startIndex == 0 ? 0 : entries[startIndex - 1].cumulativeCount;
    const std::size_t maxCumulative = entries.back().cumulativeCount;
    const std::size_t remaining = maxCumulative - beforeStart;
    const std::size_t desiredCumulative = targetCardinality > remaining
                                              ? maxCumulative
                                              : beforeStart + targetCardinality;

    const auto after = std::lower_bound(entries.begin() + static_cast<std::ptrdiff_t>(startIndex),
                                        entries.end(),
                                        desiredCumulative,
                                        [](const KeyFrequency &entry, const std::size_t cumulative) {
                                            return entry.cumulativeCount < cumulative;
                                        });

    auto best = entries.end();
    const auto choose = [&](const auto candidate) {
        if (candidate == entries.end()) {
            return;
        }
        if (best == entries.end()) {
            best = candidate;
            return;
        }

        const std::size_t candidateCardinality = candidate->cumulativeCount - beforeStart;
        const std::size_t bestCardinality = best->cumulativeCount - beforeStart;
        const std::size_t candidateError = candidateCardinality > targetCardinality
                                               ? candidateCardinality - targetCardinality
                                               : targetCardinality - candidateCardinality;
        const std::size_t bestError = bestCardinality > targetCardinality
                                          ? bestCardinality - targetCardinality
                                          : targetCardinality - bestCardinality;
        if (candidateError < bestError ||
            (candidateError == bestError && candidate->key < best->key)) {
            best = candidate;
        }
    };

    choose(after);
    if (after != entries.begin() + static_cast<std::ptrdiff_t>(startIndex)) {
        choose(std::prev(after));
    }

    const long long upperBound = best == entries.end() ? entries.back().key : best->key;
    return {
        startEntry.key,
        upperBound,
        targetCardinality,
        profile.countInRange(startEntry.key, upperBound)
    };
}

RangeQuery generateCalibratedQuery(const DatasetProfile &profile,
                                   const std::size_t targetCardinality,
                                   std::mt19937_64 &rng) {
    const std::vector<KeyFrequency> &entries = profile.entries();
    std::uniform_int_distribution<std::size_t> startDistribution(0, entries.size() - 1);
    return generateCalibratedQuery(profile, targetCardinality, startDistribution(rng));
}

std::vector<RangeQuery> generateDistinctCandidateRanges(const DatasetProfile &profile,
                                                        const std::size_t targetCardinality) {
    std::vector<RangeQuery> candidates;
    std::set<std::pair<long long, long long>> seenRanges;
    candidates.reserve(profile.distinctKeyCount());
    for (std::size_t startIndex = 0; startIndex < profile.entries().size(); ++startIndex) {
        const RangeQuery query = generateCalibratedQuery(profile, targetCardinality, startIndex);
        const auto [_, inserted] = seenRanges.emplace(query.lowerBound, query.upperBound);
        if (inserted) {
            candidates.push_back(query);
        }
    }
    return candidates;
}

} // namespace

DatasetProfile DatasetProfile::load(const std::filesystem::path &dataPath) {
    if (!std::filesystem::exists(dataPath)) {
        throw std::invalid_argument("Cannot profile data file because it does not exist");
    }
    if (!std::filesystem::is_regular_file(dataPath)) {
        throw std::invalid_argument("Cannot profile data path because it is not a regular file");
    }

    PageManager manager(dataPath.string().c_str());
    const unsigned int pageCount = manager.pageCount();
    if (pageCount == 0) {
        throw std::invalid_argument("Cannot profile an empty data file");
    }

    std::map<long long, std::size_t> counts;
    for (std::size_t pageId = 1; pageId <= static_cast<std::size_t>(pageCount); ++pageId) {
        const Page page = manager.readPage(static_cast<unsigned int>(pageId));
        for (const Registro &record : page.registro) {
            ++counts[record.chaveBusca];
        }
    }

    std::vector<std::pair<long long, std::size_t>> frequencyPairs;
    frequencyPairs.reserve(counts.size());
    for (const auto &[key, frequency] : counts) {
        frequencyPairs.emplace_back(key, frequency);
    }
    return fromFrequencies(frequencyPairs);
}

DatasetProfile DatasetProfile::fromFrequencies(const std::vector<std::pair<long long, std::size_t>> &frequencies) {
    std::map<long long, std::size_t> counts;
    for (const auto &[key, frequency] : frequencies) {
        if (frequency == 0) {
            continue;
        }
        counts[key] += frequency;
    }
    if (counts.empty()) {
        throw std::invalid_argument("Cannot build a dataset profile without key frequencies");
    }

    DatasetProfile profile;
    profile.frequencies.reserve(counts.size());
    for (const auto &[key, frequency] : counts) {
        profile.totalCount += frequency;
        profile.frequencies.push_back({key, frequency, profile.totalCount});
    }
    return profile;
}

std::size_t DatasetProfile::totalRecordCount() const {
    return totalCount;
}

std::size_t DatasetProfile::distinctKeyCount() const {
    return frequencies.size();
}

long long DatasetProfile::minimumKey() const {
    if (frequencies.empty()) {
        throw std::logic_error("Cannot read minimum key from an empty dataset profile");
    }
    return frequencies.front().key;
}

long long DatasetProfile::maximumKey() const {
    if (frequencies.empty()) {
        throw std::logic_error("Cannot read maximum key from an empty dataset profile");
    }
    return frequencies.back().key;
}

std::size_t DatasetProfile::countInRange(const long long lowerBound, const long long upperBound) const {
    if (lowerBound > upperBound) {
        return 0;
    }

    const auto first = std::lower_bound(frequencies.begin(), frequencies.end(), lowerBound,
                                        [](const KeyFrequency &entry, const long long key) {
                                            return entry.key < key;
                                        });
    const auto last = std::upper_bound(frequencies.begin(), frequencies.end(), upperBound,
                                       [](const long long key, const KeyFrequency &entry) {
                                           return key < entry.key;
                                       });
    if (first == last) {
        return 0;
    }

    const std::size_t beforeFirst = first == frequencies.begin() ? 0 : std::prev(first)->cumulativeCount;
    return std::prev(last)->cumulativeCount - beforeFirst;
}

const std::vector<KeyFrequency> &DatasetProfile::entries() const {
    return frequencies;
}

bool RangeQuery::operator==(const RangeQuery &other) const {
    return lowerBound == other.lowerBound &&
           upperBound == other.upperBound &&
           targetCardinality == other.targetCardinality &&
           actualCardinality == other.actualCardinality;
}

WorkloadGenerator::WorkloadGenerator(const DatasetProfile &profile)
    : profile(profile) {
}

QueryWorkload WorkloadGenerator::generate(const WorkloadConfig &config) const {
    QueryWorkload workload;
    workload.measurement.reserve(config.measurementCount);
    if (config.generateWarmup) {
        workload.warmup.reserve(config.warmupCount);
    }

    const std::vector<KeyFrequency> &entries = profile.entries();
    const std::size_t totalRecordCount = profile.totalRecordCount();
    if (config.targetCardinality == 0) {
        throw std::invalid_argument("targetCardinality must be greater than zero");
    }
    if (config.targetCardinality > totalRecordCount) {
        throw std::invalid_argument("targetCardinality must not exceed totalRecordCount");
    }
    if (config.measurementCount == 0) {
        throw std::invalid_argument("measurementCount must be greater than zero");
    }
    if (config.generateWarmup && config.warmupCount == 0) {
        throw std::invalid_argument("warmupCount must be greater than zero when generateWarmup is true");
    }

    if (entries.empty()) {
        return workload;
    }

    if (config.targetCardinality == totalRecordCount) {
        const RangeQuery canonicalQuery = makeCanonicalQuery(profile, config.targetCardinality);
        workload.measurement.assign(config.measurementCount, canonicalQuery);
        if (config.generateWarmup) {
            workload.warmup.assign(config.warmupCount, canonicalQuery);
        }
        return workload;
    }

    std::vector<RangeQuery> candidates = generateDistinctCandidateRanges(profile, config.targetCardinality);
    if (config.measurementCount > candidates.size()) {
        throw std::runtime_error("Unable to generate the requested number of distinct measurement ranges");
    }
    std::mt19937_64 measurementRng(config.seed);
    std::shuffle(candidates.begin(), candidates.end(), measurementRng);
    workload.measurement.insert(workload.measurement.end(),
                                candidates.begin(),
                                candidates.begin() + static_cast<std::ptrdiff_t>(config.measurementCount));

    if (config.generateWarmup) {
        std::mt19937_64 warmupRng(config.seed ^ kWarmupSeedMask);
        for (std::size_t queryIndex = 0; queryIndex < config.warmupCount; ++queryIndex) {
            workload.warmup.push_back(generateCalibratedQuery(profile, config.targetCardinality, warmupRng));
        }
    }

    return workload;
}
