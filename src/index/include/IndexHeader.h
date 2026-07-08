//
// Header stored at index page 0.
//

#ifndef AURORADB_INDEXHEADER_H
#define AURORADB_INDEXHEADER_H

struct IndexHeader {
    unsigned long long magicNumber;
    unsigned int rootPageId;
    unsigned int nextPageId;
};

#endif //AURORADB_INDEXHEADER_H
