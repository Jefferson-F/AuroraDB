//
// B+Tree secondary index over Registro::chaveBusca.
//

#ifndef AURORADB_BPLUSTREE_H
#define AURORADB_BPLUSTREE_H

#include <memory>
#include <vector>

#include "../../storage/include/Registro.h"
#include "IndexPageManager.h"
#include "RecordRef.h"

class PageCache;
class PageManager;

class BPlusTree {
private:
    std::unique_ptr<IndexPageManager> ownedIndexPageManager;
    IndexPageManager *indexPageManager;
    PageCache *pageCache{};

    unsigned int findLeafPage(long long chaveBusca) const;
    IndexPage readIndexPage(unsigned int pageId) const;
    IndexPage findLeaf(long long chaveBusca) const;
    IndexPage findFirstLeaf(long long chaveBusca) const;
    void insertIntoLeaf(IndexPage &leaf, long long chaveBusca, RecordRef ref);
    void splitLeafAndInsert(IndexPage &leaf, long long chaveBusca, RecordRef ref);
    void insertIntoParent(IndexPage &left, long long separatorKey, IndexPage &right);
    void splitInternalAndInsert(IndexPage &internalPage, long long separatorKey, unsigned int rightChildPageId);
    void repairLeafUnderflow(IndexPage &leaf, bool wasAtMinimumOccupancy);
    void repairInternalUnderflow(IndexPage &internalPage);
    void removeChildFromParent(IndexPage &parent, unsigned short separatorIndex);
    void collapseRootIfNeeded(IndexPage &parent, IndexPage &remainingChild);

public:
    explicit BPlusTree(const char *indexFileName);
    explicit BPlusTree(IndexPageManager &indexPageManager);
    BPlusTree(IndexPageManager &indexPageManager, PageCache &pageCache);

    void insert(long long chaveBusca, RecordRef ref);
    bool remove(long long chaveBusca, RecordRef ref);
    bool search(long long chaveBusca, RecordRef &outRef) const;
    std::vector<RecordRef> searchAll(long long chaveBusca) const;
    std::vector<RecordRef> searchRange(long long inicio, long long fim) const;
    std::vector<Registro> searchRangeRecords(long long inicio, long long fim, PageManager &dataPageManager) const;
};

#endif //AURORADB_BPLUSTREE_H
