//
// Created by Jefferson on 22/08/2025.
//
#include "include/PageManager.h"

#include <atomic>
#include <cstring>
#include <iostream>

#include "../cache/include/PageCache.h"
#include "include/Page.h"
#include "include/Registro.h"

namespace {

constexpr std::size_t PAGE_SIZE = 4004;
std::atomic<unsigned int> nextCacheSourceId{1};

}

PageManager::PageManager(const char *filename)
    : cacheSourceId(nextCacheSourceId.fetch_add(1)) {
    this->pageManager.open(filename, std::ios_base::in | std::ios_base::out | std::ios_base::binary);

    if (!this->pageManager) {
        this->pageManager.clear();
        std::ofstream createFile(filename, std::ios_base::out | std::ios_base::binary);
        createFile.close();
        this->pageManager.open(filename, std::ios_base::in | std::ios_base::out | std::ios_base::binary);
    }

    if (!this->pageManager) {
        std::cerr << "Failed open file" << std::endl;
        throw std::runtime_error("Failed open file " + std::string(filename));
    }
}

void PageManager::writePage(const Page &page) {
    writePageBytes(page.id, serializePage(page));
}

Page PageManager::readPage(const unsigned int id) {
    std::vector<std::byte> bytes;
    readPageBytes(id, bytes);
    return deserializePage(bytes);
}

Page PageManager::readCachedPage(PageCache &cache, const unsigned int id) {
    if (registeredCaches.find(&cache) == registeredCaches.end()) {
        cache.registerSource(
            cacheSourceId,
            PAGE_SIZE,
            [this](const unsigned int pageId, std::vector<std::byte> &bytes) {
                readPageBytes(pageId, bytes);
            },
            [this](const unsigned int pageId, const std::vector<std::byte> &bytes) {
                writePageBytes(pageId, bytes);
            });
        registeredCaches.insert(&cache);
    }

    const CacheKey key{cacheSourceId, id};
    std::vector<std::byte> &bytes = cache.pin(key);
    try {
        Page page = deserializePage(bytes);
        cache.unpin(key);
        return page;
    } catch (...) {
        cache.unpin(key);
        throw;
    }
}

unsigned int PageManager::pageCount() {
    pageManager.clear();
    pageManager.seekg(0, std::ios_base::end);
    const std::streamoff byteCount = pageManager.tellg();
    if (byteCount < 0 || byteCount % static_cast<std::streamoff>(PAGE_SIZE) != 0) {
        throw std::runtime_error("Invalid database file size");
    }
    const unsigned int physicalPageCount = static_cast<unsigned int>(
        byteCount / static_cast<std::streamoff>(PAGE_SIZE));
    return physicalPageCount == 0 ? 0 : physicalPageCount - 1;
}

void PageManager::readPageBytes(const unsigned int id, std::vector<std::byte> &bytes) {
    bytes.resize(PAGE_SIZE);
    const std::streamoff offset = static_cast<std::streamoff>(id) * static_cast<std::streamoff>(PAGE_SIZE);
    pageManager.clear();
    pageManager.seekg(offset, std::ios_base::beg);
    pageManager.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!pageManager || pageManager.gcount() != static_cast<std::streamsize>(bytes.size())) {
        throw std::runtime_error("Failed read page " + std::to_string(id));
    }
}

void PageManager::writePageBytes(const unsigned int id, const std::vector<std::byte> &bytes) {
    if (bytes.size() != PAGE_SIZE) {
        throw std::invalid_argument("Invalid page byte count");
    }

    const std::streamoff offset = static_cast<std::streamoff>(id) * static_cast<std::streamoff>(PAGE_SIZE);
    pageManager.clear();
    pageManager.seekp(offset, std::ios_base::beg);
    pageManager.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    pageManager.flush();
    if (!pageManager) {
        throw std::runtime_error("Failed write page " + std::to_string(id));
    }
}

std::vector<std::byte> PageManager::serializePage(const Page &page) {
    std::vector<std::byte> bytes(PAGE_SIZE);
    char *endBuffer = reinterpret_cast<char *>(bytes.data());
    std::memcpy(endBuffer, &page.id, sizeof(unsigned int));
    endBuffer += sizeof(unsigned int);
    for (int i = 0; i < 16; i++) {
        std::memcpy(endBuffer, &page.registro[i].id, sizeof(long long));
        endBuffer += sizeof(long long);
        std::memcpy(endBuffer, &page.registro[i].chaveBusca, sizeof(long long));
        endBuffer += sizeof(long long);
        std::memcpy(endBuffer, &page.registro[i].extra, sizeof(page.registro->extra));
        endBuffer += sizeof(page.registro->extra);
    }
    return bytes;
}

Page PageManager::deserializePage(const std::vector<std::byte> &bytes) {
    if (bytes.size() != PAGE_SIZE) {
        throw std::invalid_argument("Invalid page byte count");
    }

    const char *endBuffer = reinterpret_cast<const char *>(bytes.data());
    Page page{};
    std::memcpy(&page.id, endBuffer, sizeof(unsigned int));
    endBuffer += sizeof(unsigned int);
    for (int i = 0; i < 16; i++) {
        std::memcpy(&page.registro[i].id, endBuffer, sizeof(long long));
        endBuffer += sizeof(long long);
        std::memcpy(&page.registro[i].chaveBusca, endBuffer, sizeof(long long));
        endBuffer += sizeof(long long);
        std::memcpy(&page.registro[i].extra, endBuffer, sizeof(page.registro->extra));
        endBuffer += sizeof(page.registro->extra);
    }
    return page;
}

void PageManager::readAllPages(Registro &registro) {
  /*  try {
        while (this->fin.read(reinterpret_cast<char *>(&registro), sizeof(registro))) {
            std::cout << registro.id << std::endl;
            std::cout << registro.chaveBusca << std::endl;
            std::cout << registro.extra << std::endl;
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << std::endl;
    }*/
}
