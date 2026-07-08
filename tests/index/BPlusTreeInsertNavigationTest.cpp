#include <gtest/gtest.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

#include "../../src/index/include/BPlusTree.h"

namespace {

IndexPage makeLeaf(const unsigned int pageId) {
    IndexPage page{};
    page.pageId = pageId;
    page.type = IndexPageType::Leaf;
    page.keyCount = 0;
    page.parentPageId = INVALID_INDEX_PAGE_ID;
    page.nextLeafPageId = INVALID_INDEX_PAGE_ID;
    return page;
}

IndexPage makeInternalRoot(const unsigned int pageId, const long long separatorKey,
                           const unsigned int leftChild, const unsigned int rightChild) {
    IndexPage page{};
    page.pageId = pageId;
    page.type = IndexPageType::Internal;
    page.keyCount = 1;
    page.parentPageId = INVALID_INDEX_PAGE_ID;
    page.keys[0] = separatorKey;
    page.children[0] = leftChild;
    page.children[1] = rightChild;
    return page;
}

void fillLeafWithSequentialKeys(IndexPage &page, const long long firstKey, const unsigned short keyCount) {
    page.keyCount = keyCount;
    for (unsigned short i = 0; i < keyCount; i++) {
        const long long key = firstKey + i;
        page.keys[i] = key;
        page.refs[i] = RecordRef{static_cast<unsigned int>(key), i};
    }
}

void fillLeafWithKeys(IndexPage &page, const std::vector<long long> &keys) {
    page.keyCount = static_cast<unsigned short>(keys.size());
    for (unsigned short i = 0; i < page.keyCount; i++) {
        page.keys[i] = keys[i];
        page.refs[i] = RecordRef{static_cast<unsigned int>(keys[i]), i};
    }
}

std::vector<long long> sequentialKeys(const long long firstKey, const unsigned short keyCount) {
    std::vector<long long> keys;
    keys.reserve(keyCount);
    for (unsigned short i = 0; i < keyCount; i++) {
        keys.push_back(firstKey + i);
    }
    return keys;
}

std::vector<long long> evenKeys(const unsigned short keyCount) {
    std::vector<long long> keys;
    keys.reserve(keyCount);
    for (unsigned short i = 0; i < keyCount; i++) {
        keys.push_back((i + 1) * 2);
    }
    return keys;
}

void fillInternalWithSequentialSeparators(IndexPage &page, const long long firstKey,
                                          const unsigned short keyCount,
                                          const unsigned int firstChildPageId) {
    page.type = IndexPageType::Internal;
    page.keyCount = keyCount;
    for (unsigned short i = 0; i < keyCount; i++) {
        page.keys[i] = firstKey + i;
    }
    for (unsigned short i = 0; i <= keyCount; i++) {
        page.children[i] = firstChildPageId + i;
    }
}

void expectLeafKeys(const IndexPage &page, const std::vector<long long> &expectedKeys) {
    ASSERT_EQ(page.keyCount, expectedKeys.size());
    for (unsigned short i = 0; i < page.keyCount; i++) {
        EXPECT_EQ(page.keys[i], expectedKeys[i]) << "at key index " << i;
    }
}

void expectInternalKeysAndChildren(const IndexPage &page, const std::vector<long long> &expectedKeys,
                                   const std::vector<unsigned int> &expectedChildren) {
    ASSERT_EQ(page.keyCount, expectedKeys.size());
    ASSERT_EQ(expectedChildren.size(), expectedKeys.size() + 1);
    for (unsigned short i = 0; i < page.keyCount; i++) {
        EXPECT_EQ(page.keys[i], expectedKeys[i]) << "at internal key index " << i;
    }
    for (unsigned short i = 0; i <= page.keyCount; i++) {
        EXPECT_EQ(page.children[i], expectedChildren[i]) << "at child index " << i;
    }
}

void expectRecordRef(const RecordRef &actual, const RecordRef &expected) {
    EXPECT_EQ(actual.pageId, expected.pageId);
    EXPECT_EQ(actual.slotId, expected.slotId);
}

void expectIndexHeaderEquals(const IndexHeader &actual, const IndexHeader &expected) {
    EXPECT_EQ(actual.magicNumber, expected.magicNumber);
    EXPECT_EQ(actual.rootPageId, expected.rootPageId);
    EXPECT_EQ(actual.nextPageId, expected.nextPageId);
}

void expectIndexPageEquals(const IndexPage &actual, const IndexPage &expected) {
    EXPECT_EQ(actual.pageId, expected.pageId);
    EXPECT_EQ(actual.type, expected.type);
    EXPECT_EQ(actual.keyCount, expected.keyCount);
    EXPECT_EQ(actual.parentPageId, expected.parentPageId);
    EXPECT_EQ(actual.nextLeafPageId, expected.nextLeafPageId);
    for (unsigned short i = 0; i < INDEX_MAX_KEYS; i++) {
        EXPECT_EQ(actual.keys[i], expected.keys[i]) << "at key index " << i;
        expectRecordRef(actual.refs[i], expected.refs[i]);
    }
    for (unsigned short i = 0; i <= INDEX_MAX_KEYS; i++) {
        EXPECT_EQ(actual.children[i], expected.children[i]) << "at child index " << i;
    }
}

class MockIndexPageManager : public IndexPageManager {
public:
    IndexHeader header{};
    std::unordered_map<unsigned int, IndexPage> pages;
    std::vector<unsigned int> readPageIds;
    std::vector<unsigned int> writtenPageIds;
    unsigned int headerWriteCount = 0;

    MockIndexPageManager() : IndexPageManager(":memory:") {
        header.magicNumber = 0xA0110A;
        header.rootPageId = 1;
        header.nextPageId = 2;
    }

    IndexHeader readHeader() override {
        return header;
    }

    void writeHeader(const IndexHeader &newHeader) override {
        headerWriteCount++;
        header = newHeader;
    }

    IndexPage readPage(const unsigned int pageId) override {
        readPageIds.push_back(pageId);
        return pages.at(pageId);
    }

    void writePage(const IndexPage &page) override {
        writtenPageIds.push_back(page.pageId);
        pages[page.pageId] = page;
    }

    unsigned int allocatePage() override {
        const unsigned int allocatedPageId = header.nextPageId;
        header.nextPageId++;
        return allocatedPageId;
    }
};

} // namespace

TEST(BPlusTreeInsertTest, InsertingFirstKeyStoresTheRecordRefInRootLeaf) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);

    BPlusTree tree(manager);

    const RecordRef ref{3, 7};
    tree.insert(42, ref);

    const IndexPage &root = manager.pages.at(1);
    EXPECT_EQ(root.keyCount, 1);
    EXPECT_EQ(root.keys[0], 42);
    expectRecordRef(root.refs[0], ref);
    ASSERT_EQ(manager.writtenPageIds.size(), 1);
    EXPECT_EQ(manager.writtenPageIds[0], 1);
}

TEST(BPlusTreeNavigationTest, InsertNavigatesFromInternalRootToTheRightLeaf) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 4;
    manager.pages[1] = makeInternalRoot(1, 50, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[3] = makeLeaf(3);

    BPlusTree tree(manager);

    const RecordRef ref{9, 2};
    tree.insert(80, ref);

    ASSERT_EQ(manager.readPageIds.size(), 2);
    EXPECT_EQ(manager.readPageIds[0], 1);
    EXPECT_EQ(manager.readPageIds[1], 3);

    const IndexPage &rightLeaf = manager.pages.at(3);
    EXPECT_EQ(rightLeaf.keyCount, 1);
    EXPECT_EQ(rightLeaf.keys[0], 80);
    expectRecordRef(rightLeaf.refs[0], ref);
}

TEST(BPlusTreeNavigationTest, InsertNavigatesFromInternalRootToTheLeftLeaf) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 4;
    manager.pages[1] = makeInternalRoot(1, 50, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[3] = makeLeaf(3);

    BPlusTree tree(manager);

    const RecordRef ref{4, 1};
    tree.insert(20, ref);

    ASSERT_EQ(manager.readPageIds.size(), 2);
    EXPECT_EQ(manager.readPageIds[0], 1);
    EXPECT_EQ(manager.readPageIds[1], 2);

    const IndexPage &leftLeaf = manager.pages.at(2);
    EXPECT_EQ(leftLeaf.keyCount, 1);
    EXPECT_EQ(leftLeaf.keys[0], 20);
    expectRecordRef(leftLeaf.refs[0], ref);
}

TEST(BPlusTreeNavigationTest, SearchNavigatesFromInternalRootToTheRightLeaf) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.pages[1] = makeInternalRoot(1, 50, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].keyCount = 1;
    manager.pages[3].keys[0] = 80;
    manager.pages[3].refs[0] = RecordRef{9, 2};

    BPlusTree tree(manager);

    RecordRef found{};
    const bool exists = tree.search(80, found);

    EXPECT_TRUE(exists);
    expectRecordRef(found, RecordRef{9, 2});
    ASSERT_EQ(manager.readPageIds.size(), 2);
    EXPECT_EQ(manager.readPageIds[0], 1);
    EXPECT_EQ(manager.readPageIds[1], 3);
}

TEST(BPlusTreeNavigationTest, SearchNavigatesFromInternalRootToTheLeftLeaf) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.pages[1] = makeInternalRoot(1, 50, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[3] = makeLeaf(3);
    manager.pages[2].keyCount = 1;
    manager.pages[2].keys[0] = 20;
    manager.pages[2].refs[0] = RecordRef{4, 1};

    BPlusTree tree(manager);

    RecordRef found{};
    const bool exists = tree.search(20, found);

    EXPECT_TRUE(exists);
    expectRecordRef(found, RecordRef{4, 1});
    ASSERT_EQ(manager.readPageIds.size(), 2);
    EXPECT_EQ(manager.readPageIds[0], 1);
    EXPECT_EQ(manager.readPageIds[1], 2);
}

TEST(BPlusTreeSearchTest, SearchReturnsFalseWhenKeyDoesNotExist) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.pages[1] = makeInternalRoot(1, 50, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[3] = makeLeaf(3);
    manager.pages[2].keyCount = 1;
    manager.pages[2].keys[0] = 20;
    manager.pages[2].refs[0] = RecordRef{4, 1};
    manager.pages[3].keyCount = 1;
    manager.pages[3].keys[0] = 80;
    manager.pages[3].refs[0] = RecordRef{9, 2};

    BPlusTree tree(manager);

    RecordRef found{99, 99};
    const bool exists = tree.search(35, found);

    EXPECT_FALSE(exists);
    expectRecordRef(found, RecordRef{99, 99});
    ASSERT_EQ(manager.readPageIds.size(), 2);
    EXPECT_EQ(manager.readPageIds[0], 1);
    EXPECT_EQ(manager.readPageIds[1], 2);
}

TEST(BPlusTreeSplitTest, InsertIntoFullRootLeafSplitsLeafAndCreatesNewRoot) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 2;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithSequentialKeys(manager.pages[1], 1, INDEX_MAX_KEYS);

    BPlusTree tree(manager);

    const RecordRef insertedRef{65, 0};
    tree.insert(65, insertedRef);

    EXPECT_EQ(manager.header.rootPageId, 3);
    EXPECT_EQ(manager.header.nextPageId, 4);

    const IndexPage &leftLeaf = manager.pages.at(1);
    const IndexPage &rightLeaf = manager.pages.at(2);
    const IndexPage &newRoot = manager.pages.at(3);

    EXPECT_EQ(leftLeaf.type, IndexPageType::Leaf);
    EXPECT_EQ(leftLeaf.keyCount, 32);
    EXPECT_EQ(leftLeaf.keys[0], 1);
    EXPECT_EQ(leftLeaf.keys[31], 32);
    EXPECT_EQ(leftLeaf.parentPageId, 3);
    EXPECT_EQ(leftLeaf.nextLeafPageId, 2);

    EXPECT_EQ(rightLeaf.type, IndexPageType::Leaf);
    EXPECT_EQ(rightLeaf.keyCount, 33);
    EXPECT_EQ(rightLeaf.keys[0], 33);
    EXPECT_EQ(rightLeaf.keys[32], 65);
    expectRecordRef(rightLeaf.refs[32], insertedRef);
    EXPECT_EQ(rightLeaf.parentPageId, 3);
    EXPECT_EQ(rightLeaf.nextLeafPageId, INVALID_INDEX_PAGE_ID);

    EXPECT_EQ(newRoot.type, IndexPageType::Internal);
    EXPECT_EQ(newRoot.keyCount, 1);
    EXPECT_EQ(newRoot.keys[0], 33);
    EXPECT_EQ(newRoot.children[0], 1);
    EXPECT_EQ(newRoot.children[1], 2);
    EXPECT_EQ(newRoot.parentPageId, INVALID_INDEX_PAGE_ID);
}

TEST(BPlusTreeSplitTest, InsertIntoFullChildLeafSplitsLeafAndUpdatesParent) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 4;
    manager.pages[1] = makeInternalRoot(1, 100, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[3] = makeLeaf(3);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    manager.pages[3].parentPageId = 1;
    manager.pages[3].keyCount = 1;
    manager.pages[3].keys[0] = 150;
    manager.pages[3].refs[0] = RecordRef{150, 0};
    fillLeafWithSequentialKeys(manager.pages[2], 1, INDEX_MAX_KEYS);

    BPlusTree tree(manager);

    const RecordRef insertedRef{65, 0};
    tree.insert(65, insertedRef);

    EXPECT_EQ(manager.header.rootPageId, 1);
    EXPECT_EQ(manager.header.nextPageId, 5);

    const IndexPage &root = manager.pages.at(1);
    const IndexPage &leftLeaf = manager.pages.at(2);
    const IndexPage &originalRightLeaf = manager.pages.at(3);
    const IndexPage &newLeaf = manager.pages.at(4);

    EXPECT_EQ(root.type, IndexPageType::Internal);
    EXPECT_EQ(root.keyCount, 2);
    EXPECT_EQ(root.keys[0], 33);
    EXPECT_EQ(root.keys[1], 100);
    EXPECT_EQ(root.children[0], 2);
    EXPECT_EQ(root.children[1], 4);
    EXPECT_EQ(root.children[2], 3);

    EXPECT_EQ(leftLeaf.keyCount, 32);
    EXPECT_EQ(leftLeaf.keys[0], 1);
    EXPECT_EQ(leftLeaf.keys[31], 32);
    EXPECT_EQ(leftLeaf.parentPageId, 1);
    EXPECT_EQ(leftLeaf.nextLeafPageId, 4);

    EXPECT_EQ(newLeaf.type, IndexPageType::Leaf);
    EXPECT_EQ(newLeaf.keyCount, 33);
    EXPECT_EQ(newLeaf.keys[0], 33);
    EXPECT_EQ(newLeaf.keys[32], 65);
    expectRecordRef(newLeaf.refs[32], insertedRef);
    EXPECT_EQ(newLeaf.parentPageId, 1);
    EXPECT_EQ(newLeaf.nextLeafPageId, 3);

    EXPECT_EQ(originalRightLeaf.keyCount, 1);
    EXPECT_EQ(originalRightLeaf.keys[0], 150);
}

TEST(BPlusTreeSplitTest, InsertSmallestKeyIntoFullRootLeafKeepsInsertedKeyOnLeftLeaf) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 2;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithSequentialKeys(manager.pages[1], 10, INDEX_MAX_KEYS);

    BPlusTree tree(manager);

    const RecordRef insertedRef{1, 0};
    tree.insert(1, insertedRef);

    std::vector<long long> expectedLeft{1};
    const std::vector<long long> remainingLeft = sequentialKeys(10, 31);
    expectedLeft.insert(expectedLeft.end(), remainingLeft.begin(), remainingLeft.end());
    const std::vector<long long> expectedRight = sequentialKeys(41, 33);

    const IndexPage &leftLeaf = manager.pages.at(1);
    const IndexPage &rightLeaf = manager.pages.at(2);
    const IndexPage &newRoot = manager.pages.at(3);

    expectLeafKeys(leftLeaf, expectedLeft);
    expectRecordRef(leftLeaf.refs[0], insertedRef);
    EXPECT_EQ(leftLeaf.nextLeafPageId, 2);

    expectLeafKeys(rightLeaf, expectedRight);
    EXPECT_EQ(rightLeaf.nextLeafPageId, INVALID_INDEX_PAGE_ID);

    EXPECT_EQ(newRoot.type, IndexPageType::Internal);
    expectInternalKeysAndChildren(newRoot, {41}, {1, 2});
    EXPECT_EQ(manager.header.rootPageId, 3);
}

TEST(BPlusTreeSplitTest, InsertMiddleKeyIntoFullRootLeafKeepsKeysSortedAcrossBothLeaves) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 2;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithKeys(manager.pages[1], evenKeys(INDEX_MAX_KEYS));

    BPlusTree tree(manager);

    const RecordRef insertedRef{65, 0};
    tree.insert(65, insertedRef);

    const std::vector<long long> expectedLeft = evenKeys(32);
    std::vector<long long> expectedRight{65};
    const std::vector<long long> remainingRight = evenKeys(64);
    expectedRight.insert(expectedRight.end(), remainingRight.begin() + 32, remainingRight.end());

    const IndexPage &leftLeaf = manager.pages.at(1);
    const IndexPage &rightLeaf = manager.pages.at(2);
    const IndexPage &newRoot = manager.pages.at(3);

    expectLeafKeys(leftLeaf, expectedLeft);
    expectLeafKeys(rightLeaf, expectedRight);
    expectRecordRef(rightLeaf.refs[0], insertedRef);
    expectInternalKeysAndChildren(newRoot, {65}, {1, 2});
}

TEST(BPlusTreeSplitTest, InsertDuplicateKeyIntoFullRootLeafKeepsDuplicatesContiguous) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 2;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithSequentialKeys(manager.pages[1], 1, INDEX_MAX_KEYS);

    BPlusTree tree(manager);

    const RecordRef insertedRef{330, 3};
    tree.insert(33, insertedRef);

    const IndexPage &leftLeaf = manager.pages.at(1);
    const IndexPage &rightLeaf = manager.pages.at(2);
    const IndexPage &newRoot = manager.pages.at(3);

    expectLeafKeys(leftLeaf, sequentialKeys(1, 32));

    std::vector<long long> expectedRight{33, 33};
    const std::vector<long long> remainingRight = sequentialKeys(34, 31);
    expectedRight.insert(expectedRight.end(), remainingRight.begin(), remainingRight.end());
    expectLeafKeys(rightLeaf, expectedRight);

    const bool insertedDuplicateRefFound =
        (rightLeaf.refs[0].pageId == insertedRef.pageId && rightLeaf.refs[0].slotId == insertedRef.slotId) ||
        (rightLeaf.refs[1].pageId == insertedRef.pageId && rightLeaf.refs[1].slotId == insertedRef.slotId);
    EXPECT_TRUE(insertedDuplicateRefFound);
    expectInternalKeysAndChildren(newRoot, {33}, {1, 2});
}

TEST(BPlusTreeSplitTest, SearchFindsKeysOnBothLeavesAfterRootLeafSplit) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 2;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithSequentialKeys(manager.pages[1], 1, INDEX_MAX_KEYS);

    BPlusTree tree(manager);

    const RecordRef insertedRef{65, 0};
    tree.insert(65, insertedRef);

    RecordRef foundLeft{};
    RecordRef foundSeparator{};
    RecordRef foundRight{};
    RecordRef missing{99, 99};

    EXPECT_TRUE(tree.search(1, foundLeft));
    expectRecordRef(foundLeft, RecordRef{1, 0});

    EXPECT_TRUE(tree.search(33, foundSeparator));
    expectRecordRef(foundSeparator, RecordRef{33, 32});

    EXPECT_TRUE(tree.search(65, foundRight));
    expectRecordRef(foundRight, insertedRef);

    EXPECT_FALSE(tree.search(999, missing));
    expectRecordRef(missing, RecordRef{99, 99});
}

TEST(BPlusTreeSplitTest, InsertKeyEqualToSeparatorNavigatesToRightLeafBeforeSplit) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 4;
    manager.pages[1] = makeInternalRoot(1, 50, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[3] = makeLeaf(3);

    BPlusTree tree(manager);

    const RecordRef ref{50, 1};
    tree.insert(50, ref);

    const IndexPage &leftLeaf = manager.pages.at(2);
    const IndexPage &rightLeaf = manager.pages.at(3);

    EXPECT_EQ(leftLeaf.keyCount, 0);
    expectLeafKeys(rightLeaf, {50});
    expectRecordRef(rightLeaf.refs[0], ref);
}

TEST(BPlusTreeSplitTest, SplitFullInternalRootPromotesMedianAndCreatesNewRoot) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 100;

    manager.pages[1] = makeLeaf(1);
    fillInternalWithSequentialSeparators(manager.pages[1], 100, INDEX_MAX_KEYS, 10);
    manager.pages[1].children[0] = 2;
    for (unsigned short i = 1; i <= INDEX_MAX_KEYS; i++) {
        manager.pages[1].children[i] = 9 + i;
    }

    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 10;
    fillLeafWithSequentialKeys(manager.pages[2], 1, INDEX_MAX_KEYS);

    for (unsigned int pageId = 10; pageId <= 73; pageId++) {
        manager.pages[pageId] = makeLeaf(pageId);
        manager.pages[pageId].parentPageId = 1;
    }

    BPlusTree tree(manager);

    const RecordRef insertedRef{65, 0};
    tree.insert(65, insertedRef);

    EXPECT_EQ(manager.header.rootPageId, 102);
    EXPECT_EQ(manager.header.nextPageId, 103);

    const IndexPage &leftInternal = manager.pages.at(1);
    const IndexPage &splitLeafLeft = manager.pages.at(2);
    const IndexPage &splitLeafRight = manager.pages.at(100);
    const IndexPage &rightInternal = manager.pages.at(101);
    const IndexPage &newRoot = manager.pages.at(102);

    EXPECT_EQ(splitLeafLeft.parentPageId, 1);
    EXPECT_EQ(splitLeafLeft.nextLeafPageId, 100);
    EXPECT_EQ(splitLeafRight.parentPageId, 1);
    EXPECT_EQ(splitLeafRight.nextLeafPageId, 10);
    expectLeafKeys(splitLeafLeft, sequentialKeys(1, 32));
    expectLeafKeys(splitLeafRight, sequentialKeys(33, 33));
    expectRecordRef(splitLeafRight.refs[32], insertedRef);

    std::vector<long long> expectedLeftKeys{33};
    const std::vector<long long> leftRemainder = sequentialKeys(100, 31);
    expectedLeftKeys.insert(expectedLeftKeys.end(), leftRemainder.begin(), leftRemainder.end());
    std::vector<unsigned int> expectedLeftChildren{2, 100};
    for (unsigned int pageId = 10; pageId <= 40; pageId++) {
        expectedLeftChildren.push_back(pageId);
    }
    expectInternalKeysAndChildren(leftInternal, expectedLeftKeys, expectedLeftChildren);
    EXPECT_EQ(leftInternal.parentPageId, 102);

    expectInternalKeysAndChildren(rightInternal, sequentialKeys(132, 32), [] {
        std::vector<unsigned int> children;
        for (unsigned int pageId = 41; pageId <= 73; pageId++) {
            children.push_back(pageId);
        }
        return children;
    }());
    EXPECT_EQ(rightInternal.parentPageId, 102);
    EXPECT_EQ(manager.pages.at(41).parentPageId, 101);
    EXPECT_EQ(manager.pages.at(73).parentPageId, 101);

    expectInternalKeysAndChildren(newRoot, {131}, {1, 101});
    EXPECT_EQ(newRoot.parentPageId, INVALID_INDEX_PAGE_ID);
}

TEST(BPlusTreeSplitTest, SplitFullIntermediateInternalUpdatesExistingRoot) {
    MockIndexPageManager manager;
    manager.header.rootPageId = 1;
    manager.header.nextPageId = 100;

    manager.pages[1] = makeInternalRoot(1, 1000, 2, 3);
    manager.pages[2] = makeLeaf(2);
    fillInternalWithSequentialSeparators(manager.pages[2], 100, INDEX_MAX_KEYS, 10);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].children[0] = 4;
    for (unsigned short i = 1; i <= INDEX_MAX_KEYS; i++) {
        manager.pages[2].children[i] = 9 + i;
    }
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;

    manager.pages[4] = makeLeaf(4);
    manager.pages[4].parentPageId = 2;
    manager.pages[4].nextLeafPageId = 10;
    fillLeafWithSequentialKeys(manager.pages[4], 1, INDEX_MAX_KEYS);

    for (unsigned int pageId = 10; pageId <= 73; pageId++) {
        manager.pages[pageId] = makeLeaf(pageId);
        manager.pages[pageId].parentPageId = 2;
    }

    BPlusTree tree(manager);

    const RecordRef insertedRef{65, 0};
    tree.insert(65, insertedRef);

    EXPECT_EQ(manager.header.rootPageId, 1);
    EXPECT_EQ(manager.header.nextPageId, 102);

    const IndexPage &root = manager.pages.at(1);
    const IndexPage &leftInternal = manager.pages.at(2);
    const IndexPage &rightInternal = manager.pages.at(101);
    const IndexPage &splitLeafRight = manager.pages.at(100);

    expectInternalKeysAndChildren(root, {131, 1000}, {2, 101, 3});
    EXPECT_EQ(root.parentPageId, INVALID_INDEX_PAGE_ID);

    std::vector<long long> expectedLeftKeys{33};
    const std::vector<long long> leftRemainder = sequentialKeys(100, 31);
    expectedLeftKeys.insert(expectedLeftKeys.end(), leftRemainder.begin(), leftRemainder.end());
    std::vector<unsigned int> expectedLeftChildren{4, 100};
    for (unsigned int pageId = 10; pageId <= 40; pageId++) {
        expectedLeftChildren.push_back(pageId);
    }
    expectInternalKeysAndChildren(leftInternal, expectedLeftKeys, expectedLeftChildren);
    EXPECT_EQ(leftInternal.parentPageId, 1);

    expectInternalKeysAndChildren(rightInternal, sequentialKeys(132, 32), [] {
        std::vector<unsigned int> children;
        for (unsigned int pageId = 41; pageId <= 73; pageId++) {
            children.push_back(pageId);
        }
        return children;
    }());
    EXPECT_EQ(rightInternal.parentPageId, 1);
    EXPECT_EQ(manager.pages.at(41).parentPageId, 101);
    EXPECT_EQ(manager.pages.at(73).parentPageId, 101);

    EXPECT_EQ(manager.pages.at(4).parentPageId, 2);
    EXPECT_EQ(splitLeafRight.parentPageId, 2);
    expectLeafKeys(splitLeafRight, sequentialKeys(33, 33));
    expectRecordRef(splitLeafRight.refs[32], insertedRef);
}

TEST(BPlusTreeRemoveTest, RemovingMatchingEntryFromRootLeafRemovesOnlyThatEntry) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithSequentialKeys(manager.pages[1], 1, 33);
    const RecordRef removedRef{2, 7};
    manager.pages[1].refs[1] = removedRef;

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(2, removedRef));

    const IndexPage &rootLeaf = manager.pages.at(1);
    EXPECT_EQ(rootLeaf.keyCount, 32);
    EXPECT_EQ(rootLeaf.keys[0], 1);
    expectRecordRef(rootLeaf.refs[0], RecordRef{1, 0});
    EXPECT_EQ(rootLeaf.keys[1], 3);
    expectRecordRef(rootLeaf.refs[1], RecordRef{3, 2});
    for (unsigned short i = 2; i < rootLeaf.keyCount; i++) {
        const long long expectedKey = i + 2;
        EXPECT_EQ(rootLeaf.keys[i], expectedKey) << "at key index " << i;
        expectRecordRef(rootLeaf.refs[i], RecordRef{static_cast<unsigned int>(expectedKey),
                                                    static_cast<unsigned short>(expectedKey - 1)});
    }

    RecordRef found{99, 99};
    EXPECT_FALSE(tree.search(2, found));
    expectRecordRef(found, RecordRef{99, 99});
}

TEST(BPlusTreeRemoveTest, RemovingKeyWithMismatchedRecordRefPreservesRootLeaf) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithSequentialKeys(manager.pages[1], 1, 33);
    const RecordRef storedRef{2, 7};
    manager.pages[1].refs[1] = storedRef;
    const IndexPage originalRootLeaf = manager.pages.at(1);
    const IndexHeader originalHeader = manager.header;

    BPlusTree tree(manager);

    EXPECT_FALSE(tree.remove(2, RecordRef{2, 8}));

    expectIndexPageEquals(manager.pages.at(1), originalRootLeaf);
    expectIndexHeaderEquals(manager.header, originalHeader);
    EXPECT_TRUE(manager.writtenPageIds.empty());
}

TEST(BPlusTreeRemoveTest, RemovingAbsentKeyPreservesRootLeaf) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithSequentialKeys(manager.pages[1], 1, 33);
    const IndexPage originalRootLeaf = manager.pages.at(1);
    const IndexHeader originalHeader = manager.header;

    BPlusTree tree(manager);

    EXPECT_FALSE(tree.remove(34, RecordRef{34, 0}));

    expectIndexPageEquals(manager.pages.at(1), originalRootLeaf);
    expectIndexHeaderEquals(manager.header, originalHeader);
    EXPECT_TRUE(manager.writtenPageIds.empty());
}

TEST(BPlusTreeRemoveTest, RemovingFirstKeyFromRightLeafUpdatesParentSeparator) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 50, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    fillLeafWithSequentialKeys(manager.pages[2], 1, 32);
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    fillLeafWithSequentialKeys(manager.pages[3], 50, 33);

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(50, RecordRef{50, 0}));

    const IndexPage &rightLeaf = manager.pages.at(3);
    ASSERT_EQ(rightLeaf.keyCount, 32);
    EXPECT_EQ(rightLeaf.keys[0], 51);
    EXPECT_EQ(manager.pages.at(1).keys[0], 51);
}

TEST(BPlusTreeRemoveTest, RemovingDuplicateAtSeparatorRemovesMatchingEntryFromLeftLeaf) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 20, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].keyCount = 1;
    manager.pages[2].keys[0] = 20;
    manager.pages[2].refs[0] = RecordRef{1, 1};
    manager.pages[2].nextLeafPageId = 3;
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    manager.pages[3].keyCount = 1;
    manager.pages[3].keys[0] = 20;
    manager.pages[3].refs[0] = RecordRef{1, 2};

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(20, RecordRef{1, 1}));

    EXPECT_EQ(manager.pages.at(2).keyCount, 0);
    ASSERT_EQ(manager.pages.at(3).keyCount, 1);
    EXPECT_EQ(manager.pages.at(3).keys[0], 20);
    expectRecordRef(manager.pages.at(3).refs[0], RecordRef{1, 2});
    ASSERT_EQ(manager.writtenPageIds.size(), 1);
    EXPECT_EQ(manager.writtenPageIds[0], 2);
}

TEST(BPlusTreeRemoveTest, RemovingDuplicateAtSeparatorScansRightLeafForMatchingEntry) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 20, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].keyCount = INDEX_MAX_KEYS / 2;
    for (unsigned short i = 0; i < manager.pages[2].keyCount; i++) {
        manager.pages[2].keys[i] = 20;
        manager.pages[2].refs[i] = RecordRef{1, i};
    }
    manager.pages[2].nextLeafPageId = 3;
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    manager.pages[3].keyCount = 1;
    manager.pages[3].keys[0] = 20;
    manager.pages[3].refs[0] = RecordRef{1, 99};

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(20, RecordRef{1, 99}));

    RecordRef found{0, 0};
    EXPECT_TRUE(tree.search(20, found));
    expectRecordRef(found, RecordRef{1, 0});
    EXPECT_EQ(manager.header.rootPageId, 2);
    EXPECT_EQ(manager.pages.at(2).nextLeafPageId, INVALID_INDEX_PAGE_ID);
}

TEST(BPlusTreeRemoveTest, RemovingMissingDuplicateReferencePreservesAllLeaves) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 20, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].keyCount = 1;
    manager.pages[2].keys[0] = 20;
    manager.pages[2].refs[0] = RecordRef{1, 1};
    manager.pages[2].nextLeafPageId = 3;
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    manager.pages[3].keyCount = 1;
    manager.pages[3].keys[0] = 20;
    manager.pages[3].refs[0] = RecordRef{1, 2};
    const IndexPage originalLeftLeaf = manager.pages.at(2);
    const IndexPage originalRightLeaf = manager.pages.at(3);
    const IndexHeader originalHeader = manager.header;

    BPlusTree tree(manager);

    EXPECT_FALSE(tree.remove(20, RecordRef{9, 9}));

    expectIndexPageEquals(manager.pages.at(2), originalLeftLeaf);
    expectIndexPageEquals(manager.pages.at(3), originalRightLeaf);
    expectIndexHeaderEquals(manager.header, originalHeader);
    EXPECT_TRUE(manager.writtenPageIds.empty());
}

TEST(BPlusTreeRemoveRebalanceTest, UnderfullMiddleLeafPrefersBorrowingFromLeftSibling) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    manager.pages[1].type = IndexPageType::Internal;
    manager.pages[1].keyCount = 2;
    manager.pages[1].keys[0] = 100;
    manager.pages[1].keys[1] = 200;
    manager.pages[1].children[0] = 2;
    manager.pages[1].children[1] = 3;
    manager.pages[1].children[2] = 4;
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    fillLeafWithSequentialKeys(manager.pages[2], 1, 33);
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    manager.pages[3].nextLeafPageId = 4;
    fillLeafWithSequentialKeys(manager.pages[3], 100, 32);
    manager.pages[4] = makeLeaf(4);
    manager.pages[4].parentPageId = 1;
    fillLeafWithSequentialKeys(manager.pages[4], 200, 33);

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(100, RecordRef{100, 0}));

    expectLeafKeys(manager.pages.at(2), sequentialKeys(1, 32));
    const std::vector<long long> expectedRightKeys = [] {
        std::vector<long long> keys{33};
        const std::vector<long long> tail = sequentialKeys(101, 31);
        keys.insert(keys.end(), tail.begin(), tail.end());
        return keys;
    }();
    expectLeafKeys(manager.pages.at(3), expectedRightKeys);
    expectRecordRef(manager.pages.at(3).refs[0], RecordRef{33, 32});
    expectLeafKeys(manager.pages.at(4), sequentialKeys(200, 33));
    expectInternalKeysAndChildren(
        manager.pages.at(1), std::vector<long long>{33, 200}, std::vector<unsigned int>{2, 3, 4});
}

TEST(BPlusTreeRemoveRebalanceTest, UnderfullLeftLeafBorrowsSmallestEntryFromRightSibling) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 100, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    fillLeafWithSequentialKeys(manager.pages[2], 1, 32);
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    fillLeafWithSequentialKeys(manager.pages[3], 100, 33);

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(1, RecordRef{1, 0}));

    const std::vector<long long> expectedLeftKeys = [] {
        std::vector<long long> keys = sequentialKeys(2, 31);
        keys.push_back(100);
        return keys;
    }();
    expectLeafKeys(manager.pages.at(2), expectedLeftKeys);
    expectLeafKeys(manager.pages.at(3), sequentialKeys(101, 32));
    expectRecordRef(manager.pages.at(2).refs[31], RecordRef{100, 0});
    expectInternalKeysAndChildren(manager.pages.at(1), std::vector<long long>{101}, std::vector<unsigned int>{2, 3});
}

TEST(BPlusTreeRemoveRebalanceTest, UnderfullMiddleLeafBorrowsFromRightAndUpdatesBothSeparators) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    manager.pages[1].type = IndexPageType::Internal;
    manager.pages[1].keyCount = 2;
    manager.pages[1].keys[0] = 100;
    manager.pages[1].keys[1] = 200;
    manager.pages[1].children[0] = 2;
    manager.pages[1].children[1] = 3;
    manager.pages[1].children[2] = 4;
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    fillLeafWithSequentialKeys(manager.pages[2], 1, 32);
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    manager.pages[3].nextLeafPageId = 4;
    fillLeafWithSequentialKeys(manager.pages[3], 100, 32);
    manager.pages[4] = makeLeaf(4);
    manager.pages[4].parentPageId = 1;
    fillLeafWithSequentialKeys(manager.pages[4], 200, 33);

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(100, RecordRef{100, 0}));

    const std::vector<long long> expectedMiddleKeys = [] {
        std::vector<long long> keys = sequentialKeys(101, 31);
        keys.push_back(200);
        return keys;
    }();
    expectLeafKeys(manager.pages.at(3), expectedMiddleKeys);
    expectLeafKeys(manager.pages.at(4), sequentialKeys(201, 32));
    expectInternalKeysAndChildren(
        manager.pages.at(1), std::vector<long long>{101, 201}, std::vector<unsigned int>{2, 3, 4});
}

TEST(BPlusTreeRemoveRebalanceTest, UnderfullRightLeafMergesWithLeftSiblingAndCollapsesRoot) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 100, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    fillLeafWithSequentialKeys(manager.pages[2], 1, 32);
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    fillLeafWithSequentialKeys(manager.pages[3], 100, 32);

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(100, RecordRef{100, 0}));

    const std::vector<long long> expectedKeys = [] {
        std::vector<long long> keys = sequentialKeys(1, 32);
        const std::vector<long long> tail = sequentialKeys(101, 31);
        keys.insert(keys.end(), tail.begin(), tail.end());
        return keys;
    }();
    expectLeafKeys(manager.pages.at(2), expectedKeys);
    EXPECT_EQ(manager.pages.at(2).parentPageId, INVALID_INDEX_PAGE_ID);
    EXPECT_EQ(manager.pages.at(2).nextLeafPageId, INVALID_INDEX_PAGE_ID);
    EXPECT_EQ(manager.pages.at(1).keyCount, 0);
    EXPECT_EQ(manager.pages.at(1).children[0], 2);
    EXPECT_EQ(manager.header.rootPageId, 2);

    RecordRef found{0, 0};
    EXPECT_TRUE(tree.search(101, found));
    expectRecordRef(found, RecordRef{101, 1});
}

TEST(BPlusTreeRemoveRebalanceTest, LeafMergeRepairsNonRootInternalUnderflowRecursively) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 200, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].type = IndexPageType::Internal;
    manager.pages[2].parentPageId = 1;
    manager.pages[2].keyCount = 1;
    manager.pages[2].keys[0] = 100;
    manager.pages[2].children[0] = 4;
    manager.pages[2].children[1] = 5;
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].type = IndexPageType::Internal;
    manager.pages[3].parentPageId = 1;
    manager.pages[3].keyCount = 1;
    manager.pages[3].keys[0] = 300;
    manager.pages[3].children[0] = 6;
    manager.pages[3].children[1] = 7;
    manager.pages[4] = makeLeaf(4);
    manager.pages[4].parentPageId = 2;
    manager.pages[4].nextLeafPageId = 5;
    fillLeafWithSequentialKeys(manager.pages[4], 1, 32);
    manager.pages[5] = makeLeaf(5);
    manager.pages[5].parentPageId = 2;
    manager.pages[5].nextLeafPageId = 6;
    fillLeafWithSequentialKeys(manager.pages[5], 100, 32);
    manager.pages[6] = makeLeaf(6);
    manager.pages[6].parentPageId = 3;
    manager.pages[6].nextLeafPageId = 7;
    fillLeafWithSequentialKeys(manager.pages[6], 200, 32);
    manager.pages[7] = makeLeaf(7);
    manager.pages[7].parentPageId = 3;
    fillLeafWithSequentialKeys(manager.pages[7], 300, 32);

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.remove(100, RecordRef{100, 0}));

    EXPECT_EQ(manager.header.rootPageId, 2);
    expectInternalKeysAndChildren(manager.pages.at(2), std::vector<long long>{200, 300},
                                  std::vector<unsigned int>{4, 6, 7});
    EXPECT_EQ(manager.pages.at(4).parentPageId, 2);
    EXPECT_EQ(manager.pages.at(6).parentPageId, 2);
    EXPECT_EQ(manager.pages.at(7).parentPageId, 2);

    RecordRef found{0, 0};
    EXPECT_TRUE(tree.search(300, found));
    expectRecordRef(found, RecordRef{300, 0});
}

TEST(BPlusTreeSearchAllTest, ReturnsEveryDuplicateFromOneLeafInLeafOrder) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    manager.pages[1].keyCount = 4;
    manager.pages[1].keys[0] = 10;
    manager.pages[1].refs[0] = RecordRef{10, 0};
    manager.pages[1].keys[1] = 20;
    manager.pages[1].refs[1] = RecordRef{2, 4};
    manager.pages[1].keys[2] = 20;
    manager.pages[1].refs[2] = RecordRef{7, 1};
    manager.pages[1].keys[3] = 30;
    manager.pages[1].refs[3] = RecordRef{30, 0};

    BPlusTree tree(manager);

    const std::vector<RecordRef> refs = tree.searchAll(20);

    ASSERT_EQ(refs.size(), 2);
    expectRecordRef(refs[0], RecordRef{2, 4});
    expectRecordRef(refs[1], RecordRef{7, 1});
}

TEST(BPlusTreeSearchAllTest, ReturnsDuplicatesAcrossLinkedLeavesFromLeftToRight) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 20, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    manager.pages[2].keyCount = 2;
    manager.pages[2].keys[0] = 10;
    manager.pages[2].refs[0] = RecordRef{10, 0};
    manager.pages[2].keys[1] = 20;
    manager.pages[2].refs[1] = RecordRef{2, 1};
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    manager.pages[3].keyCount = 3;
    manager.pages[3].keys[0] = 20;
    manager.pages[3].refs[0] = RecordRef{3, 2};
    manager.pages[3].keys[1] = 20;
    manager.pages[3].refs[1] = RecordRef{3, 3};
    manager.pages[3].keys[2] = 30;
    manager.pages[3].refs[2] = RecordRef{30, 0};

    BPlusTree tree(manager);

    const std::vector<RecordRef> refs = tree.searchAll(20);

    ASSERT_EQ(refs.size(), 3);
    expectRecordRef(refs[0], RecordRef{2, 1});
    expectRecordRef(refs[1], RecordRef{3, 2});
    expectRecordRef(refs[2], RecordRef{3, 3});
    EXPECT_NE(std::find(manager.readPageIds.begin(), manager.readPageIds.end(), 2), manager.readPageIds.end());
    EXPECT_NE(std::find(manager.readPageIds.begin(), manager.readPageIds.end(), 3), manager.readPageIds.end());
}

TEST(BPlusTreeSearchAllTest, ReturnsEmptyWithoutWritingWhenKeyDoesNotExist) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithKeys(manager.pages[1], {10, 30});
    const IndexHeader originalHeader = manager.header;
    const IndexPage originalRoot = manager.pages.at(1);

    BPlusTree tree(manager);

    const std::vector<RecordRef> refs = tree.searchAll(20);

    EXPECT_TRUE(refs.empty());
    EXPECT_TRUE(manager.writtenPageIds.empty());
    expectIndexHeaderEquals(manager.header, originalHeader);
    expectIndexPageEquals(manager.pages.at(1), originalRoot);
}

TEST(BPlusTreeRangeSearchTest, ReturnsInclusiveBoundsFromOneLeafInKeyOrder) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    manager.pages[1].keyCount = 5;
    manager.pages[1].keys[0] = 10;
    manager.pages[1].refs[0] = RecordRef{10, 0};
    manager.pages[1].keys[1] = 20;
    manager.pages[1].refs[1] = RecordRef{20, 1};
    manager.pages[1].keys[2] = 30;
    manager.pages[1].refs[2] = RecordRef{30, 2};
    manager.pages[1].keys[3] = 40;
    manager.pages[1].refs[3] = RecordRef{40, 3};
    manager.pages[1].keys[4] = 50;
    manager.pages[1].refs[4] = RecordRef{50, 4};

    BPlusTree tree(manager);

    const std::vector<RecordRef> refs = tree.searchRange(20, 40);

    ASSERT_EQ(refs.size(), 3);
    expectRecordRef(refs[0], RecordRef{20, 1});
    expectRecordRef(refs[1], RecordRef{30, 2});
    expectRecordRef(refs[2], RecordRef{40, 3});
}

TEST(BPlusTreeRangeSearchTest, TraversesLinkedLeavesAndStopsAfterEndBound) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    manager.pages[1].type = IndexPageType::Internal;
    manager.pages[1].keyCount = 2;
    manager.pages[1].keys[0] = 40;
    manager.pages[1].keys[1] = 70;
    manager.pages[1].children[0] = 2;
    manager.pages[1].children[1] = 3;
    manager.pages[1].children[2] = 4;
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    fillLeafWithKeys(manager.pages[2], {10, 20, 30});
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    manager.pages[3].nextLeafPageId = 4;
    fillLeafWithKeys(manager.pages[3], {40, 50, 60});
    manager.pages[4] = makeLeaf(4);
    manager.pages[4].parentPageId = 1;
    fillLeafWithKeys(manager.pages[4], {70, 80});

    BPlusTree tree(manager);

    const std::vector<RecordRef> refs = tree.searchRange(20, 50);

    ASSERT_EQ(refs.size(), 4);
    expectRecordRef(refs[0], RecordRef{20, 1});
    expectRecordRef(refs[1], RecordRef{30, 2});
    expectRecordRef(refs[2], RecordRef{40, 0});
    expectRecordRef(refs[3], RecordRef{50, 1});
    EXPECT_NE(std::find(manager.readPageIds.begin(), manager.readPageIds.end(), 2), manager.readPageIds.end());
    EXPECT_NE(std::find(manager.readPageIds.begin(), manager.readPageIds.end(), 3), manager.readPageIds.end());
    EXPECT_EQ(std::find(manager.readPageIds.begin(), manager.readPageIds.end(), 4), manager.readPageIds.end());
}

TEST(BPlusTreeRangeSearchTest, IncludesDuplicatesAtBothBoundsInLeafOrder) {
    MockIndexPageManager manager;
    manager.pages[1] = makeInternalRoot(1, 20, 2, 3);
    manager.pages[2] = makeLeaf(2);
    manager.pages[2].parentPageId = 1;
    manager.pages[2].nextLeafPageId = 3;
    manager.pages[2].keyCount = 2;
    manager.pages[2].keys[0] = 10;
    manager.pages[2].refs[0] = RecordRef{10, 0};
    manager.pages[2].keys[1] = 20;
    manager.pages[2].refs[1] = RecordRef{2, 1};
    manager.pages[3] = makeLeaf(3);
    manager.pages[3].parentPageId = 1;
    manager.pages[3].keyCount = 4;
    manager.pages[3].keys[0] = 20;
    manager.pages[3].refs[0] = RecordRef{3, 0};
    manager.pages[3].keys[1] = 30;
    manager.pages[3].refs[1] = RecordRef{3, 1};
    manager.pages[3].keys[2] = 30;
    manager.pages[3].refs[2] = RecordRef{3, 2};
    manager.pages[3].keys[3] = 40;
    manager.pages[3].refs[3] = RecordRef{3, 3};

    BPlusTree tree(manager);

    const std::vector<RecordRef> refs = tree.searchRange(20, 30);

    ASSERT_EQ(refs.size(), 4);
    expectRecordRef(refs[0], RecordRef{2, 1});
    expectRecordRef(refs[1], RecordRef{3, 0});
    expectRecordRef(refs[2], RecordRef{3, 1});
    expectRecordRef(refs[3], RecordRef{3, 2});
}

TEST(BPlusTreeRangeSearchTest, ReturnsEmptyWithoutWritingForMissingOrReversedRange) {
    MockIndexPageManager manager;
    manager.pages[1] = makeLeaf(1);
    fillLeafWithKeys(manager.pages[1], {10, 30, 50});
    const IndexHeader originalHeader = manager.header;
    const IndexPage originalRoot = manager.pages.at(1);

    BPlusTree tree(manager);

    EXPECT_TRUE(tree.searchRange(31, 49).empty());
    EXPECT_TRUE(tree.searchRange(50, 10).empty());
    EXPECT_TRUE(manager.writtenPageIds.empty());
    EXPECT_EQ(manager.headerWriteCount, 0);
    expectIndexHeaderEquals(manager.header, originalHeader);
    expectIndexPageEquals(manager.pages.at(1), originalRoot);
}
