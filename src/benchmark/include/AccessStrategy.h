#ifndef AURORADB_ACCESSSTRATEGY_H
#define AURORADB_ACCESSSTRATEGY_H

#include <vector>

#include "../../index/include/BPlusTree.h"
#include "../../index/include/IndexPageManager.h"
#include "../../storage/include/FullTableScan.h"
#include "../../storage/include/PageManager.h"
#include "../../storage/include/Registro.h"
#include "WorkloadGenerator.h"

class PageCache;

class AccessStrategy {
public:
    virtual ~AccessStrategy() = default;

    virtual const char *name() const = 0;
    virtual std::vector<Registro> execute(const RangeQuery &query) = 0;
};

class FullTableScanStrategy final : public AccessStrategy {
public:
    FullTableScanStrategy(PageManager &dataPageManager, PageCache &pageCache);

    const char *name() const override;
    std::vector<Registro> execute(const RangeQuery &query) override;

private:
    FullTableScan scan;
};

class BPlusTreeStrategy final : public AccessStrategy {
public:
    BPlusTreeStrategy(IndexPageManager &indexPageManager, PageManager &dataPageManager, PageCache &pageCache);

    const char *name() const override;
    std::vector<Registro> execute(const RangeQuery &query) override;

private:
    PageManager &dataPageManager;
    BPlusTree tree;
};

#endif // AURORADB_ACCESSSTRATEGY_H
