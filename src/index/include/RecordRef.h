//
// Secondary index record location.
//

#ifndef AURORADB_RECORDREF_H
#define AURORADB_RECORDREF_H

struct RecordRef {
    unsigned int pageId;
    unsigned short slotId;
};

#endif //AURORADB_RECORDREF_H
