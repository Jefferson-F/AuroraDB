//
// Created by T.I on 18/11/2025.
//

#ifndef AURORADB_FULLTABLESCAN_H
#define AURORADB_FULLTABLESCAN_H
#include <memory>

#include "BufferPoolManager.h"
#include "Page.h"

class PageCache;
class PageManager;

class FullTableScan {
private:
    std::unique_ptr<BufferPoolManager> bufferPoolManager;
    PageManager *pageManager{};
    PageCache *pageCache{};

    public:
    explicit FullTableScan();
    explicit FullTableScan(const char *databasePath);
    FullTableScan(PageManager &pageManager, PageCache &pageCache);
    Page* locate(long long id);
    std::vector<Registro> searchRange(long long inicio, long long fim);
    ~FullTableScan() = default;
};

#endif //AURORADB_FULLTABLESCAN_H
