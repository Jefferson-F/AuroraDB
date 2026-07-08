//
// Created by Jefferson on 22/08/2025.
//

#ifndef AURORADB_PAGEMANAGER_H
#define AURORADB_PAGEMANAGER_H
#include <fstream>
#include <unordered_set>
#include <vector>

#include "Page.h"

class PageCache;

class PageManager {
    private:
        std::fstream pageManager;
        std::unordered_set<PageCache *> registeredCaches;
        unsigned int cacheSourceId{};

        void readPageBytes(unsigned int id, std::vector<std::byte> &bytes);
        void writePageBytes(unsigned int id, const std::vector<std::byte> &bytes);
        static std::vector<std::byte> serializePage(const Page &page);
        static Page deserializePage(const std::vector<std::byte> &bytes);
    public:
        explicit PageManager(const char *filename);
        ~PageManager() = default;
        void writePage(const Page &page);
        Page readPage(unsigned int id);
        Page readCachedPage(PageCache &cache, unsigned int id);
        unsigned int pageCount();
        void readAllPages(Registro &registro);
    };

#endif //AURORADB_PAGEMANAGER_H
