#include "../../include/cache/cache.h"

/* Global LRU cache (1000 entries) */
LRUCache g_cache(1000);

LRUCache::LRUCache(int capacity) : capacity_(capacity) {}

void LRUCache::put(const std::string &key, const std::string &value) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = map_.find(key);
    if (it != map_.end()) {
        list_.erase(it->second);
        map_.erase(it);
    }
    list_.push_front({key, value});
    map_[key] = list_.begin();
    if ((int)list_.size() > capacity_) {
        auto last = std::prev(list_.end());
        map_.erase(last->first);
        list_.pop_back();
    }
}

std::string LRUCache::get(const std::string &key) {
    std::lock_guard<std::mutex> lock(mtx_);
    auto it = map_.find(key);
    if (it == map_.end()) return "";
    list_.splice(list_.begin(), list_, it->second);
    return it->second->second;
}

void LRUCache::invalidate(const std::string &table_name) {
    std::lock_guard<std::mutex> lock(mtx_);
    for (auto it = list_.begin(); it != list_.end(); ) {
        if (it->first.find(table_name) != std::string::npos) {
            map_.erase(it->first);
            it = list_.erase(it);
        } else {
            ++it;
        }
    }
}

void LRUCache::clear() {
    std::lock_guard<std::mutex> lock(mtx_);
    list_.clear();
    map_.clear();
}
