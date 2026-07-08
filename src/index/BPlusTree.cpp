//
// B+Tree secondary index over Registro::chaveBusca.
//

#include "include/BPlusTree.h"

#include <vector>
#include <stdexcept>

#include "../cache/include/PageCache.h"
#include "../storage/include/PageManager.h"

BPlusTree::BPlusTree(const char *indexFileName)
    : ownedIndexPageManager(std::make_unique<IndexPageManager>(indexFileName)),
      indexPageManager(ownedIndexPageManager.get()) {
}

BPlusTree::BPlusTree(IndexPageManager &indexPageManager)
    : ownedIndexPageManager(nullptr),
      indexPageManager(&indexPageManager) {
}

BPlusTree::BPlusTree(IndexPageManager &indexPageManager, PageCache &pageCache)
    : ownedIndexPageManager(nullptr),
      indexPageManager(&indexPageManager),
      pageCache(&pageCache) {
}

void BPlusTree::insert(const long long chaveBusca, const RecordRef ref) {
    if (pageCache != nullptr) {
        throw std::logic_error("A cached BPlusTree is read-only");
    }
    IndexPage leaf = findLeaf(chaveBusca);

    if (leaf.keyCount < INDEX_MAX_KEYS) {
        insertIntoLeaf(leaf, chaveBusca, ref);
        indexPageManager->writePage(leaf);
        return;
    }

    splitLeafAndInsert(leaf, chaveBusca, ref);
}

bool BPlusTree::remove(const long long chaveBusca, const RecordRef ref) {
    if (pageCache != nullptr) {
        throw std::logic_error("A cached BPlusTree is read-only");
    }
    IndexPage leaf = findFirstLeaf(chaveBusca);

    while (true) {
        for (unsigned short i = 0; i < leaf.keyCount; i++) {
            if (leaf.keys[i] != chaveBusca || leaf.refs[i].pageId != ref.pageId || leaf.refs[i].slotId != ref.slotId) {
                continue;
            }

            const bool wasAtMinimumOccupancy = leaf.keyCount >= INDEX_MAX_KEYS / 2;
            for (unsigned short j = i + 1; j < leaf.keyCount; j++) {
                leaf.keys[j - 1] = leaf.keys[j];
                leaf.refs[j - 1] = leaf.refs[j];
            }

            leaf.keyCount--;
            indexPageManager->writePage(leaf);

            if (leaf.parentPageId != INVALID_INDEX_PAGE_ID && leaf.keyCount < INDEX_MAX_KEYS / 2) {
                repairLeafUnderflow(leaf, wasAtMinimumOccupancy);
            } else if (i == 0 && leaf.keyCount > 0 && leaf.parentPageId != INVALID_INDEX_PAGE_ID) {
                IndexPage parent = indexPageManager->readPage(leaf.parentPageId);
                unsigned short childIndex = 0;
                while (childIndex <= parent.keyCount && parent.children[childIndex] != leaf.pageId) {
                    childIndex++;
                }

                if (childIndex > 0 && childIndex <= parent.keyCount) {
                    parent.keys[childIndex - 1] = leaf.keys[0];
                    indexPageManager->writePage(parent);
                }
            }

            return true;
        }

        if (leaf.nextLeafPageId == INVALID_INDEX_PAGE_ID ||
            (leaf.keyCount > 0 && leaf.keys[leaf.keyCount - 1] > chaveBusca)) {
            return false;
        }

        leaf = readIndexPage(leaf.nextLeafPageId);
    }
}

void BPlusTree::repairLeafUnderflow(IndexPage &leaf, const bool wasAtMinimumOccupancy) {
    constexpr unsigned short minimumKeys = INDEX_MAX_KEYS / 2;

    IndexPage parent = indexPageManager->readPage(leaf.parentPageId);
    unsigned short childIndex = 0;
    while (childIndex <= parent.keyCount && parent.children[childIndex] != leaf.pageId) {
        childIndex++;
    }

    if (childIndex > parent.keyCount) {
        throw std::logic_error("Leaf page is missing from its parent");
    }

    // An already underfull leftmost leaf is legacy invalid state. Removing from it
    // cannot make a lookup inaccessible because equal separators route right.
    if (!wasAtMinimumOccupancy && childIndex == 0) {
        return;
    }

    if (childIndex > 0) {
        IndexPage leftSibling = indexPageManager->readPage(parent.children[childIndex - 1]);
        if (leftSibling.keyCount > minimumKeys) {
            for (unsigned short i = leaf.keyCount; i > 0; i--) {
                leaf.keys[i] = leaf.keys[i - 1];
                leaf.refs[i] = leaf.refs[i - 1];
            }

            leaf.keys[0] = leftSibling.keys[leftSibling.keyCount - 1];
            leaf.refs[0] = leftSibling.refs[leftSibling.keyCount - 1];
            leaf.keyCount++;
            leftSibling.keyCount--;
            parent.keys[childIndex - 1] = leaf.keys[0];

            indexPageManager->writePage(leftSibling);
            indexPageManager->writePage(leaf);
            indexPageManager->writePage(parent);
            return;
        }
    }

    if (childIndex < parent.keyCount) {
        IndexPage rightSibling = indexPageManager->readPage(parent.children[childIndex + 1]);
        if (rightSibling.keyCount > minimumKeys) {
            leaf.keys[leaf.keyCount] = rightSibling.keys[0];
            leaf.refs[leaf.keyCount] = rightSibling.refs[0];
            leaf.keyCount++;

            for (unsigned short i = 1; i < rightSibling.keyCount; i++) {
                rightSibling.keys[i - 1] = rightSibling.keys[i];
                rightSibling.refs[i - 1] = rightSibling.refs[i];
            }
            rightSibling.keyCount--;
            if (childIndex > 0) {
                parent.keys[childIndex - 1] = leaf.keys[0];
            }
            parent.keys[childIndex] = rightSibling.keys[0];

            indexPageManager->writePage(leaf);
            indexPageManager->writePage(rightSibling);
            indexPageManager->writePage(parent);
            return;
        }
    }

    if (childIndex > 0) {
        IndexPage leftSibling = indexPageManager->readPage(parent.children[childIndex - 1]);
        for (unsigned short i = 0; i < leaf.keyCount; i++) {
            leftSibling.keys[leftSibling.keyCount + i] = leaf.keys[i];
            leftSibling.refs[leftSibling.keyCount + i] = leaf.refs[i];
        }
        leftSibling.keyCount += leaf.keyCount;
        leftSibling.nextLeafPageId = leaf.nextLeafPageId;

        removeChildFromParent(parent, static_cast<unsigned short>(childIndex - 1));
        indexPageManager->writePage(leftSibling);
        indexPageManager->writePage(parent);
        if (parent.parentPageId == INVALID_INDEX_PAGE_ID) {
            collapseRootIfNeeded(parent, leftSibling);
        } else if (parent.keyCount < minimumKeys) {
            repairInternalUnderflow(parent);
        }
        return;
    }

    IndexPage rightSibling = indexPageManager->readPage(parent.children[childIndex + 1]);
    for (unsigned short i = 0; i < rightSibling.keyCount; i++) {
        leaf.keys[leaf.keyCount + i] = rightSibling.keys[i];
        leaf.refs[leaf.keyCount + i] = rightSibling.refs[i];
    }
    leaf.keyCount += rightSibling.keyCount;
    leaf.nextLeafPageId = rightSibling.nextLeafPageId;

    if (childIndex > 0) {
        parent.keys[childIndex - 1] = leaf.keys[0];
    }
    removeChildFromParent(parent, childIndex);
    indexPageManager->writePage(leaf);
    indexPageManager->writePage(parent);
    if (parent.parentPageId == INVALID_INDEX_PAGE_ID) {
        collapseRootIfNeeded(parent, leaf);
    } else if (parent.keyCount < minimumKeys) {
        repairInternalUnderflow(parent);
    }
}

void BPlusTree::repairInternalUnderflow(IndexPage &internalPage) {
    constexpr unsigned short minimumKeys = INDEX_MAX_KEYS / 2;

    if (internalPage.parentPageId == INVALID_INDEX_PAGE_ID) {
        return;
    }

    IndexPage parent = indexPageManager->readPage(internalPage.parentPageId);
    unsigned short childIndex = 0;
    while (childIndex <= parent.keyCount && parent.children[childIndex] != internalPage.pageId) {
        childIndex++;
    }

    if (childIndex > parent.keyCount) {
        throw std::logic_error("Internal page is missing from its parent");
    }

    if (childIndex > 0) {
        IndexPage leftSibling = indexPageManager->readPage(parent.children[childIndex - 1]);
        if (leftSibling.keyCount > minimumKeys) {
            for (unsigned short i = internalPage.keyCount; i > 0; i--) {
                internalPage.keys[i] = internalPage.keys[i - 1];
            }
            for (unsigned short i = static_cast<unsigned short>(internalPage.keyCount + 1); i > 0; i--) {
                internalPage.children[i] = internalPage.children[i - 1];
            }

            internalPage.keys[0] = parent.keys[childIndex - 1];
            internalPage.children[0] = leftSibling.children[leftSibling.keyCount];
            internalPage.keyCount++;

            parent.keys[childIndex - 1] = leftSibling.keys[leftSibling.keyCount - 1];
            leftSibling.keyCount--;

            IndexPage movedChild = indexPageManager->readPage(internalPage.children[0]);
            movedChild.parentPageId = internalPage.pageId;

            indexPageManager->writePage(movedChild);
            indexPageManager->writePage(leftSibling);
            indexPageManager->writePage(internalPage);
            indexPageManager->writePage(parent);
            return;
        }
    }

    if (childIndex < parent.keyCount) {
        IndexPage rightSibling = indexPageManager->readPage(parent.children[childIndex + 1]);
        if (rightSibling.keyCount > minimumKeys) {
            internalPage.keys[internalPage.keyCount] = parent.keys[childIndex];
            internalPage.children[internalPage.keyCount + 1] = rightSibling.children[0];
            internalPage.keyCount++;

            parent.keys[childIndex] = rightSibling.keys[0];
            for (unsigned short i = 1; i < rightSibling.keyCount; i++) {
                rightSibling.keys[i - 1] = rightSibling.keys[i];
            }
            for (unsigned short i = 1; i <= rightSibling.keyCount; i++) {
                rightSibling.children[i - 1] = rightSibling.children[i];
            }
            rightSibling.keyCount--;

            IndexPage movedChild = indexPageManager->readPage(internalPage.children[internalPage.keyCount]);
            movedChild.parentPageId = internalPage.pageId;

            indexPageManager->writePage(movedChild);
            indexPageManager->writePage(internalPage);
            indexPageManager->writePage(rightSibling);
            indexPageManager->writePage(parent);
            return;
        }
    }

    if (childIndex > 0) {
        IndexPage leftSibling = indexPageManager->readPage(parent.children[childIndex - 1]);
        const unsigned short leftKeyCount = leftSibling.keyCount;

        leftSibling.keys[leftKeyCount] = parent.keys[childIndex - 1];
        for (unsigned short i = 0; i < internalPage.keyCount; i++) {
            leftSibling.keys[leftKeyCount + 1 + i] = internalPage.keys[i];
        }
        for (unsigned short i = 0; i <= internalPage.keyCount; i++) {
            leftSibling.children[leftKeyCount + 1 + i] = internalPage.children[i];
            IndexPage child = indexPageManager->readPage(internalPage.children[i]);
            child.parentPageId = leftSibling.pageId;
            indexPageManager->writePage(child);
        }
        leftSibling.keyCount = static_cast<unsigned short>(leftKeyCount + 1 + internalPage.keyCount);

        removeChildFromParent(parent, static_cast<unsigned short>(childIndex - 1));
        indexPageManager->writePage(leftSibling);
        indexPageManager->writePage(parent);

        if (parent.parentPageId == INVALID_INDEX_PAGE_ID) {
            collapseRootIfNeeded(parent, leftSibling);
        } else if (parent.keyCount < minimumKeys) {
            repairInternalUnderflow(parent);
        }
        return;
    }

    IndexPage rightSibling = indexPageManager->readPage(parent.children[childIndex + 1]);
    const unsigned short internalKeyCount = internalPage.keyCount;

    internalPage.keys[internalKeyCount] = parent.keys[childIndex];
    for (unsigned short i = 0; i < rightSibling.keyCount; i++) {
        internalPage.keys[internalKeyCount + 1 + i] = rightSibling.keys[i];
    }
    for (unsigned short i = 0; i <= rightSibling.keyCount; i++) {
        internalPage.children[internalKeyCount + 1 + i] = rightSibling.children[i];
        IndexPage child = indexPageManager->readPage(rightSibling.children[i]);
        child.parentPageId = internalPage.pageId;
        indexPageManager->writePage(child);
    }
    internalPage.keyCount = static_cast<unsigned short>(internalKeyCount + 1 + rightSibling.keyCount);

    removeChildFromParent(parent, childIndex);
    indexPageManager->writePage(internalPage);
    indexPageManager->writePage(parent);

    if (parent.parentPageId == INVALID_INDEX_PAGE_ID) {
        collapseRootIfNeeded(parent, internalPage);
    } else if (parent.keyCount < minimumKeys) {
        repairInternalUnderflow(parent);
    }
}

void BPlusTree::removeChildFromParent(IndexPage &parent, const unsigned short separatorIndex) {
    for (unsigned short i = static_cast<unsigned short>(separatorIndex + 1); i < parent.keyCount; i++) {
        parent.keys[i - 1] = parent.keys[i];
    }
    for (unsigned short i = static_cast<unsigned short>(separatorIndex + 2); i <= parent.keyCount; i++) {
        parent.children[i - 1] = parent.children[i];
    }
    parent.keyCount--;
}

void BPlusTree::collapseRootIfNeeded(IndexPage &parent, IndexPage &remainingChild) {
    if (parent.parentPageId != INVALID_INDEX_PAGE_ID || parent.keyCount != 0) {
        return;
    }

    IndexHeader header = indexPageManager->readHeader();
    remainingChild.parentPageId = INVALID_INDEX_PAGE_ID;
    header.rootPageId = remainingChild.pageId;

    indexPageManager->writePage(remainingChild);
    indexPageManager->writeHeader(header);
}

bool BPlusTree::search(const long long chaveBusca, RecordRef &outRef) const {
    const IndexPage leaf = findLeaf(chaveBusca);

    for (unsigned short i = 0; i < leaf.keyCount; i++) {
        if (leaf.keys[i] == chaveBusca) {
            outRef = leaf.refs[i];
            return true;
        }
    }

    return false;
}

std::vector<RecordRef> BPlusTree::searchAll(const long long chaveBusca) const {
    std::vector<RecordRef> refs;
    IndexPage leaf = findFirstLeaf(chaveBusca);

    while (true) {
        for (unsigned short i = 0; i < leaf.keyCount; i++) {
            if (leaf.keys[i] == chaveBusca) {
                refs.push_back(leaf.refs[i]);
            } else if (leaf.keys[i] > chaveBusca) {
                return refs;
            }
        }

        if (leaf.nextLeafPageId == INVALID_INDEX_PAGE_ID) {
            return refs;
        }

        leaf = readIndexPage(leaf.nextLeafPageId);
    }
}

std::vector<Registro> BPlusTree::searchRangeRecords(const long long inicio,
                                                     const long long fim,
                                                     PageManager &dataPageManager) const {
    if (pageCache == nullptr) {
        throw std::logic_error("Complete BPlusTree queries require a PageCache");
    }

    std::vector<Registro> records;
    for (const RecordRef ref : searchRange(inicio, fim)) {
        if (ref.slotId >= 16) {
            throw std::out_of_range("RecordRef slot is outside the data page");
        }
        const Page page = dataPageManager.readCachedPage(*pageCache, ref.pageId);
        records.push_back(page.registro[ref.slotId]);
    }
    return records;
}

std::vector<RecordRef> BPlusTree::searchRange(const long long inicio, const long long fim) const {
    std::vector<RecordRef> refs;
    if (inicio > fim) {
        return refs;
    }

    IndexPage leaf = findFirstLeaf(inicio);
    while (true) {
        for (unsigned short i = 0; i < leaf.keyCount; i++) {
            if (leaf.keys[i] < inicio) {
                continue;
            }
            if (leaf.keys[i] > fim) {
                return refs;
            }
            refs.push_back(leaf.refs[i]);
        }

        if (leaf.nextLeafPageId == INVALID_INDEX_PAGE_ID) {
            return refs;
        }

        leaf = indexPageManager->readPage(leaf.nextLeafPageId);
    }
}

unsigned int BPlusTree::findLeafPage(const long long chaveBusca) const {
    return findLeaf(chaveBusca).pageId;
}

IndexPage BPlusTree::findLeaf(const long long chaveBusca) const {
    IndexHeader header = indexPageManager->readHeader();
    unsigned int currentPageId = header.rootPageId;

    while (true) {
        const IndexPage page = readIndexPage(currentPageId);
        if (page.type == IndexPageType::Leaf) {
            return page;
        }

        unsigned short childIndex = 0;
        while (childIndex < page.keyCount && chaveBusca >= page.keys[childIndex]) {
            childIndex++;
        }
        currentPageId = page.children[childIndex];
    }
}

IndexPage BPlusTree::findFirstLeaf(const long long chaveBusca) const {
    IndexHeader header = indexPageManager->readHeader();
    unsigned int currentPageId = header.rootPageId;

    while (true) {
        const IndexPage page = readIndexPage(currentPageId);
        if (page.type == IndexPageType::Leaf) {
            return page;
        }

        unsigned short childIndex = 0;
        while (childIndex < page.keyCount && chaveBusca > page.keys[childIndex]) {
            childIndex++;
        }
        currentPageId = page.children[childIndex];
    }
}

IndexPage BPlusTree::readIndexPage(const unsigned int pageId) const {
    if (pageCache != nullptr) {
        return indexPageManager->readCachedPage(*pageCache, pageId);
    }
    return indexPageManager->readPage(pageId);
}

void BPlusTree::insertIntoLeaf(IndexPage &leaf, const long long chaveBusca, const RecordRef ref) {
    int insertIndex = leaf.keyCount;
    while (insertIndex > 0 && leaf.keys[insertIndex - 1] > chaveBusca) {
        leaf.keys[insertIndex] = leaf.keys[insertIndex - 1];
        leaf.refs[insertIndex] = leaf.refs[insertIndex - 1];
        insertIndex--;
    }

    leaf.keys[insertIndex] = chaveBusca;
    leaf.refs[insertIndex] = ref;
    leaf.keyCount++;
}

void BPlusTree::splitLeafAndInsert(IndexPage &leaf, const long long chaveBusca, const RecordRef ref) {
    std::vector<long long> keys;
    std::vector<RecordRef> refs;
    keys.reserve(INDEX_MAX_KEYS + 1);
    refs.reserve(INDEX_MAX_KEYS + 1);

    bool inserted = false;
    for (unsigned short i = 0; i < leaf.keyCount; i++) {
        if (!inserted && chaveBusca < leaf.keys[i]) {
            keys.push_back(chaveBusca);
            refs.push_back(ref);
            inserted = true;
        }
        keys.push_back(leaf.keys[i]);
        refs.push_back(leaf.refs[i]);
    }
    if (!inserted) {
        keys.push_back(chaveBusca);
        refs.push_back(ref);
    }

    IndexPage rightLeaf{};
    rightLeaf.pageId = indexPageManager->allocatePage();
    rightLeaf.type = IndexPageType::Leaf;
    rightLeaf.parentPageId = leaf.parentPageId;
    rightLeaf.nextLeafPageId = leaf.nextLeafPageId;

    constexpr unsigned short splitIndex = (INDEX_MAX_KEYS + 1) / 2;
    leaf.keyCount = splitIndex;
    for (unsigned short i = 0; i < leaf.keyCount; i++) {
        leaf.keys[i] = keys[i];
        leaf.refs[i] = refs[i];
    }

    rightLeaf.keyCount = static_cast<unsigned short>(keys.size() - splitIndex);
    for (unsigned short i = 0; i < rightLeaf.keyCount; i++) {
        rightLeaf.keys[i] = keys[splitIndex + i];
        rightLeaf.refs[i] = refs[splitIndex + i];
    }

    leaf.nextLeafPageId = rightLeaf.pageId;

    insertIntoParent(leaf, rightLeaf.keys[0], rightLeaf);
}

void BPlusTree::insertIntoParent(IndexPage &left, const long long separatorKey, IndexPage &right) {
    if (left.parentPageId == INVALID_INDEX_PAGE_ID) {
        const unsigned int newRootPageId = indexPageManager->allocatePage();
        IndexHeader header = indexPageManager->readHeader();

        IndexPage newRoot{};
        newRoot.pageId = newRootPageId;
        newRoot.type = IndexPageType::Internal;
        newRoot.keyCount = 1;
        newRoot.parentPageId = INVALID_INDEX_PAGE_ID;
        newRoot.keys[0] = separatorKey;
        newRoot.children[0] = left.pageId;
        newRoot.children[1] = right.pageId;

        left.parentPageId = newRootPageId;
        right.parentPageId = newRootPageId;

        header.rootPageId = newRootPageId;
        indexPageManager->writeHeader(header);
        indexPageManager->writePage(left);
        indexPageManager->writePage(right);
        indexPageManager->writePage(newRoot);
        return;
    }

    IndexPage parent = indexPageManager->readPage(left.parentPageId);
    if (parent.keyCount < INDEX_MAX_KEYS) {
        unsigned short insertIndex = 0;
        while (insertIndex <= parent.keyCount && parent.children[insertIndex] != left.pageId) {
            insertIndex++;
        }

        for (int i = parent.keyCount; i > insertIndex; i--) {
            parent.keys[i] = parent.keys[i - 1];
        }
        for (int i = parent.keyCount + 1; i > insertIndex + 1; i--) {
            parent.children[i] = parent.children[i - 1];
        }

        parent.keys[insertIndex] = separatorKey;
        parent.children[insertIndex + 1] = right.pageId;
        parent.keyCount++;
        right.parentPageId = parent.pageId;
        left.parentPageId = parent.pageId;

        indexPageManager->writePage(left);
        indexPageManager->writePage(right);
        indexPageManager->writePage(parent);
        return;
    }

    right.parentPageId = parent.pageId;
    left.parentPageId = parent.pageId;
    indexPageManager->writePage(left);
    indexPageManager->writePage(right);
    splitInternalAndInsert(parent, separatorKey, right.pageId);
}

void BPlusTree::splitInternalAndInsert(IndexPage &internalPage, const long long separatorKey,
                                       const unsigned int rightChildPageId) {
    std::vector<long long> keys;
    std::vector<unsigned int> children;
    keys.reserve(INDEX_MAX_KEYS + 1);
    children.reserve(INDEX_MAX_KEYS + 2);

    unsigned short insertIndex = 0;
    while (insertIndex < internalPage.keyCount && separatorKey > internalPage.keys[insertIndex]) {
        insertIndex++;
    }

    for (unsigned short i = 0; i <= internalPage.keyCount; i++) {
        children.push_back(internalPage.children[i]);
        if (i == insertIndex) {
            children.push_back(rightChildPageId);
        }
    }

    for (unsigned short i = 0; i < internalPage.keyCount; i++) {
        if (i == insertIndex) {
            keys.push_back(separatorKey);
        }
        keys.push_back(internalPage.keys[i]);
    }
    if (insertIndex == internalPage.keyCount) {
        keys.push_back(separatorKey);
    }

    constexpr unsigned short promoteIndex = (INDEX_MAX_KEYS + 1) / 2;
    const long long promotedKey = keys[promoteIndex];

    IndexPage rightInternal{};
    rightInternal.pageId = indexPageManager->allocatePage();
    rightInternal.type = IndexPageType::Internal;
    rightInternal.parentPageId = internalPage.parentPageId;

    internalPage.keyCount = promoteIndex;
    for (unsigned short i = 0; i < internalPage.keyCount; i++) {
        internalPage.keys[i] = keys[i];
    }
    for (unsigned short i = 0; i <= internalPage.keyCount; i++) {
        internalPage.children[i] = children[i];
    }

    rightInternal.keyCount = static_cast<unsigned short>(keys.size() - promoteIndex - 1);
    for (unsigned short i = 0; i < rightInternal.keyCount; i++) {
        rightInternal.keys[i] = keys[promoteIndex + 1 + i];
    }
    for (unsigned short i = 0; i <= rightInternal.keyCount; i++) {
        rightInternal.children[i] = children[promoteIndex + 1 + i];
        IndexPage child = indexPageManager->readPage(rightInternal.children[i]);
        child.parentPageId = rightInternal.pageId;
        indexPageManager->writePage(child);
    }

    for (unsigned short i = 0; i <= internalPage.keyCount; i++) {
        IndexPage child = indexPageManager->readPage(internalPage.children[i]);
        child.parentPageId = internalPage.pageId;
        indexPageManager->writePage(child);
    }

    insertIntoParent(internalPage, promotedKey, rightInternal);
}
