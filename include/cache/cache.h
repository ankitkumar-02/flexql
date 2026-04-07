#ifndef CACHE_H
#define CACHE_H

#include <string>
#include <list>
#include <unordered_map>
#include <mutex>

/*
 * LRU Cache for SELECT query results.
 * Maps query string -> result string.
 *
 * NOTE: Per design decision, the cache is built and maintained correctly
 * but query results are always fetched fresh from the database for
 * maximum consistency. The cache is available for future use.
 */
class LRUCache {
public:
    explicit LRUCache(int capacity);

    /* Store a result in cache */
    void put(const std::string &key, const std::string &value);

    /* Retrieve from cache ("" if not found) */
    std::string get(const std::string &key);

    /* Remove all entries related to a table (call after INSERT) */
    void invalidate(const std::string &table_name);

    /* Clear entire cache */
    void clear();

private:
    int capacity_;
    std::mutex mtx_;
    std::list<std::pair<std::string, std::string>> list_;
    std::unordered_map<std::string,
        std::list<std::pair<std::string,std::string>>::iterator> map_;
};

/* Global cache instance */
extern LRUCache g_cache;

#endif /* CACHE_H */
