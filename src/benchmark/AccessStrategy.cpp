#include "include/AccessStrategy.h"

#include "../cache/include/PageCache.h"

FullTableScanStrategy::FullTableScanStrategy(PageManager &dataPageManager, PageCache &pageCache)
    : scan(dataPageManager, pageCache) {
}

const char *FullTableScanStrategy::name() const {
    return "full_table_scan";
}

std::vector<Registro> FullTableScanStrategy::execute(const RangeQuery &query) {
    return scan.searchRange(query.lowerBound, query.upperBound);
}

BPlusTreeStrategy::BPlusTreeStrategy(IndexPageManager &indexPageManager,
                                     PageManager &dataPageManager,
                                     PageCache &pageCache)
    : dataPageManager(dataPageManager),
      tree(indexPageManager, pageCache) {
}

const char *BPlusTreeStrategy::name() const {
    return "b_plus_tree";
}

std::vector<Registro> BPlusTreeStrategy::execute(const RangeQuery &query) {
    return tree.searchRangeRecords(query.lowerBound, query.upperBound, dataPageManager);
}
