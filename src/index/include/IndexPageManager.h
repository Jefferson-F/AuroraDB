//
// Persistence boundary for B+Tree index pages.
//

#ifndef AURORADB_INDEXPAGEMANAGER_H
#define AURORADB_INDEXPAGEMANAGER_H

#include <string>
#include <unordered_set>

#include "IndexHeader.h"
#include "IndexPage.h"

class PageCache;

class IndexPageManager {
private:
    std::string fileName;
    std::unordered_set<PageCache *> registeredCaches;
    unsigned int cacheSourceId{};

public:
    explicit IndexPageManager(const char *fileName);
    virtual ~IndexPageManager() = default;

    virtual IndexHeader readHeader();
    virtual void writeHeader(const IndexHeader &header);

    virtual IndexPage readPage(unsigned int pageId);
    virtual void writePage(const IndexPage &page);
    IndexPage readCachedPage(PageCache &cache, unsigned int pageId);

    virtual unsigned int allocatePage();
};

#endif //AURORADB_INDEXPAGEMANAGER_H
