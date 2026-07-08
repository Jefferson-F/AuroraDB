//
// Fixed-shape page used by the B+Tree secondary index.
//

#ifndef AURORADB_INDEXPAGE_H
#define AURORADB_INDEXPAGE_H

#include "RecordRef.h"

enum class IndexPageType : unsigned char {
    Internal,
    Leaf
};

constexpr unsigned short INDEX_MAX_KEYS = 64;
constexpr unsigned int INVALID_INDEX_PAGE_ID = 0;

struct IndexPage {
    unsigned int pageId;
    IndexPageType type;
    unsigned short keyCount;
    unsigned int parentPageId;
    unsigned int nextLeafPageId;
    long long keys[INDEX_MAX_KEYS];
    RecordRef refs[INDEX_MAX_KEYS];
    unsigned int children[INDEX_MAX_KEYS + 1];
};

#endif //AURORADB_INDEXPAGE_H
