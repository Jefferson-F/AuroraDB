//
// Created by T.I on 18/09/2025.
//
#include "include/BufferPoolManager.h"

#include <iostream>
#include <memory>
#include <unordered_map>

#include "include/PageManager.h"

BufferPoolManager::BufferPoolManager() : BufferPoolManager("aurora.db") {
}

BufferPoolManager::BufferPoolManager(const char *databasePath) {
    this->head = nullptr;
    this->tail = nullptr;
    pageManager = std::make_unique<PageManager>(databasePath);
    for (short i = 0; i < 4; i++) {
        this->queueFrame.push(i);
    }
}

void BufferPoolManager::newPage(const unsigned int pageId) {
    const auto node = new Node();
    const short id = this->queueFrame.front();
    this->queueFrame.pop();
    this->cache[id] = pageManager->readPage(pageId);
    node->prev = nullptr;
    node->next = this->head;
    node->cacheId = id;
    node->pinCount = 1;
    if (this->head != nullptr) {
        this->head->prev = node;
    } else {
        this->tail = node;
    }
    this->head = node;
    this->cacheMap[this->cache[id].id] = node;
}

Page *BufferPoolManager::pin(const unsigned int pageId) {
    const auto node = this->cacheMap.find(pageId);
    if (node != this->cacheMap.end() && node->second == this->head) {
        node->second->pinCount++;
        return &this->cache[node->second->cacheId];
    }
    if (node != this->cacheMap.end() && node->second == this->tail) {
        node->second->pinCount++;
        this->tail = node->second->prev;
        this->tail->next = nullptr;
        node->second->next = this->head;
        node->second->prev = nullptr;
        this->head->prev = node->second;
        this->head = node->second;
        return &this->cache[node->second->cacheId];
    }
    if (node != this->cacheMap.end()) {
        node->second->pinCount++;
        node->second->prev->next = node->second->next;
        node->second->next->prev = node->second->prev;
        node->second->next = this->head;
        node->second->prev = nullptr;
        this->head->prev = node->second;
        this->head = node->second;
        return &this->cache[node->second->cacheId];
    }
    if (this->queueFrame.empty()) {
        this->removeVictim();
    }
    if (this->queueFrame.empty()) {
        return nullptr;
    }
    this->newPage(pageId);
    const unsigned short idCache = this->cacheMap.find(pageId)->second->cacheId;
    return &this->cache[idCache];
}

void BufferPoolManager::unpin(const unsigned int pageId) {
    const auto node = this->cacheMap.find(pageId);
    if (node != this->cacheMap.end()) {
        if (node->second->pinCount > 0) {
            node->second->pinCount--;
        }
    }
    if (node == this->cacheMap.end()) {
        std::cerr << "Page " << pageId << " nao esta em cache" << std::endl;
    }
}

short BufferPoolManager::victim() {
    const Node *temp = this->tail;
    while (temp != nullptr) {
        if (temp->pinCount == 0) {
            return temp->cacheId;
        }
        temp = temp->prev;
    }
    return -1;

}

void BufferPoolManager::removeVictim() {
    const short idVictim = this->victim();
    if (idVictim == -1) {
        std::cerr << "Todas paginas pinnadas" << std::endl;
        return;
    }

    const unsigned int idPage = this->cache[idVictim].id;
    Node *victimNode = this->cacheMap.find(idPage)->second;
    this->pageManager->writePage(this->cache[idVictim]);

    if (victimNode == this->head) {
        if (victimNode->next != nullptr) {
            victimNode->next->prev = nullptr;
            this->head = victimNode->next;
        }
        if (victimNode->next == nullptr) {
            this->head = nullptr;
            this->tail = nullptr;
        }
        delete victimNode;
        this->queueFrame.push(idVictim);
        this->cacheMap.erase(idPage);
        this->cache[idVictim] = {};
        return;
    }
    if (victimNode == this->tail) {
        this->tail = victimNode->prev;
        this->tail->next = nullptr;
        delete victimNode;
        this->queueFrame.push(idVictim);
        this->cacheMap.erase(idPage);
        this->cache[idVictim] = {};
        return;
    }
    victimNode->prev->next = victimNode->next;
    victimNode->next->prev = victimNode->prev;
    this->queueFrame.push(idVictim);
    this->cacheMap.erase(idPage);
    this->cache[idVictim] = {};
    delete victimNode;
}

BufferPoolManager::~BufferPoolManager() {
    while (this->head != nullptr) {
            const Node *temp = this->head;
            pageManager->writePage(cache[temp->cacheId]);
            cache[this->head->cacheId] = {};
            this->head = this->head->next;
            delete temp;
    }
    this->tail = nullptr;

}
