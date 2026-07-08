//
// Created by T.I on 18/11/2025.
//
#include "include/Page.h"
#include "include/FullTableScan.h"

#include <stdexcept>

#include "../cache/include/PageCache.h"
#include "include/PageManager.h"

FullTableScan::FullTableScan() : FullTableScan("aurora.db") {
}

FullTableScan::FullTableScan(const char *databasePath)
    : bufferPoolManager(std::make_unique<BufferPoolManager>(databasePath)) {
}

FullTableScan::FullTableScan(PageManager &pageManager, PageCache &pageCache)
    : pageManager(&pageManager), pageCache(&pageCache) {
}


Page *FullTableScan::locate(const long long id) {
    unsigned int idPage = 0;
    while (true) {
        idPage++;
        Page *page = nullptr;
        try {
            page = bufferPoolManager->pin(idPage);
        } catch (const std::runtime_error &) {
            return nullptr;
        }
        if (page == nullptr) {
            return nullptr;
        }
        for (const auto & i : page->registro) {
            if (i.id == id) {
                return page;
            }
        }
        bufferPoolManager->unpin(idPage);
    }
}

std::vector<Registro> FullTableScan::searchRange(const long long inicio, const long long fim) {
    if (inicio > fim) {
        return {};
    }
    if (pageManager == nullptr || pageCache == nullptr) {
        throw std::logic_error("Shared-cache FullTableScan requires injected storage");
    }

    std::vector<Registro> records;
    const unsigned int pageCount = pageManager->pageCount();
    for (unsigned int pageId = 1; pageId <= pageCount; ++pageId) {
        const Page page = pageManager->readCachedPage(*pageCache, pageId);
        for (const Registro &registro : page.registro) {
            if (registro.chaveBusca >= inicio && registro.chaveBusca <= fim) {
                records.push_back(registro);
            }
        }
    }
    return records;
}
