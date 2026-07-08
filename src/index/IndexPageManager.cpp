//
// Persistence boundary for B+Tree index pages.
//

#include "include/IndexPageManager.h"

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "../cache/include/PageCache.h"

namespace {

constexpr unsigned long long INDEX_MAGIC_NUMBER = 0xA0110A;
std::atomic<unsigned int> nextCacheSourceId{1};

std::streamoff pageOffset(const unsigned int pageId) {
    return static_cast<std::streamoff>(sizeof(IndexHeader)) +
           static_cast<std::streamoff>(pageId - 1) * static_cast<std::streamoff>(sizeof(IndexPage));
}

void ensureWriteSucceeded(std::fstream &file, const char *operation) {
    file.flush();
    if (!file) {
        throw std::runtime_error(operation);
    }
}

} // namespace

IndexPageManager::IndexPageManager(const char *fileName)
    : fileName(fileName == nullptr ? "" : fileName),
      cacheSourceId(nextCacheSourceId.fetch_add(1)) {
    if (this->fileName.empty()) {
        throw std::runtime_error("IndexPageManager requires an index file name");
    }

    // The test double derives from this class and uses this sentinel because it
    // overrides every storage operation with an in-memory implementation.
    if (this->fileName == ":memory:") {
        return;
    }

    std::error_code error;
    const bool fileExists = std::filesystem::exists(this->fileName, error);
    if (error) {
        throw std::runtime_error("Unable to inspect index file");
    }

    const bool fileIsEmpty = fileExists && std::filesystem::file_size(this->fileName, error) == 0;
    if (error) {
        throw std::runtime_error("Unable to inspect index file size");
    }

    if (fileExists && !fileIsEmpty) {
        return;
    }

    const IndexHeader header{INDEX_MAGIC_NUMBER, 1, 2};
    IndexPage root{};
    root.pageId = header.rootPageId;
    root.type = IndexPageType::Leaf;
    root.parentPageId = INVALID_INDEX_PAGE_ID;
    root.nextLeafPageId = INVALID_INDEX_PAGE_ID;

    std::ofstream file(this->fileName, std::ios::binary | std::ios::trunc);
    if (!file) {
        throw std::runtime_error("Unable to create index file");
    }

    file.write(reinterpret_cast<const char *>(&header), sizeof(header));
    file.write(reinterpret_cast<const char *>(&root), sizeof(root));
    file.flush();
    if (!file) {
        throw std::runtime_error("Unable to initialize index file");
    }
}

IndexHeader IndexPageManager::readHeader() {
    std::ifstream file(fileName, std::ios::binary);
    IndexHeader header{};
    if (!file || !file.read(reinterpret_cast<char *>(&header), sizeof(header))) {
        throw std::runtime_error("Unable to read index header");
    }
    return header;
}

void IndexPageManager::writeHeader(const IndexHeader &header) {
    std::fstream file(fileName, std::ios::binary | std::ios::in | std::ios::out);
    if (!file) {
        throw std::runtime_error("Unable to open index file for header write");
    }

    file.write(reinterpret_cast<const char *>(&header), sizeof(header));
    ensureWriteSucceeded(file, "Unable to write index header");
}

IndexPage IndexPageManager::readPage(const unsigned int pageId) {
    const IndexHeader header = readHeader();
    if (pageId == INVALID_INDEX_PAGE_ID || pageId >= header.nextPageId) {
        throw std::runtime_error("Invalid index page id");
    }

    std::ifstream file(fileName, std::ios::binary);
    IndexPage page{};
    if (!file) {
        throw std::runtime_error("Unable to open index file for page read");
    }

    file.seekg(pageOffset(pageId));
    if (!file || !file.read(reinterpret_cast<char *>(&page), sizeof(page))) {
        throw std::runtime_error("Unable to read index page");
    }
    return page;
}

void IndexPageManager::writePage(const IndexPage &page) {
    const IndexHeader header = readHeader();
    if (page.pageId == INVALID_INDEX_PAGE_ID || page.pageId >= header.nextPageId) {
        throw std::runtime_error("Invalid index page id");
    }

    std::fstream file(fileName, std::ios::binary | std::ios::in | std::ios::out);
    if (!file) {
        throw std::runtime_error("Unable to open index file for page write");
    }

    file.seekp(pageOffset(page.pageId));
    if (!file) {
        throw std::runtime_error("Unable to seek to index page");
    }
    file.write(reinterpret_cast<const char *>(&page), sizeof(page));
    ensureWriteSucceeded(file, "Unable to write index page");
}

IndexPage IndexPageManager::readCachedPage(PageCache &cache, const unsigned int pageId) {
    if (registeredCaches.find(&cache) == registeredCaches.end()) {
        cache.registerSource(
            cacheSourceId,
            sizeof(IndexPage),
            [this](const unsigned int cachedPageId, std::vector<std::byte> &bytes) {
                const IndexPage page = readPage(cachedPageId);
                bytes.resize(sizeof(IndexPage));
                std::memcpy(bytes.data(), &page, sizeof(IndexPage));
            },
            {});
        registeredCaches.insert(&cache);
    }

    const CacheKey key{cacheSourceId, pageId};
    std::vector<std::byte> &bytes = cache.pin(key);
    try {
        IndexPage page{};
        std::memcpy(&page, bytes.data(), sizeof(IndexPage));
        cache.unpin(key);
        return page;
    } catch (...) {
        cache.unpin(key);
        throw;
    }
}

unsigned int IndexPageManager::allocatePage() {
    IndexHeader header = readHeader();
    const unsigned int pageId = header.nextPageId;
    if (pageId == INVALID_INDEX_PAGE_ID) {
        throw std::runtime_error("Index page id space exhausted");
    }

    ++header.nextPageId;
    writeHeader(header);
    return pageId;
}
