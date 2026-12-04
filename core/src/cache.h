#ifndef CORE_CACHE_H
#define CORE_CACHE_H

#include <string>
#include <vector>
#include <mutex>
#include <sqlite3.h>

namespace akshar {

class CacheManager {
public:
    explicit CacheManager(const std::string &customDbPath = "");
    ~CacheManager();

    bool get(const std::string &lang, const std::string &word, std::vector<std::string> &outCandidates);
    bool set(const std::string &lang, const std::string &word, const std::vector<std::string> &candidates);
    bool learn(const std::string &lang, const std::string &word, const std::string &chosenCandidate);

private:
    void initDb();
    std::string getDefaultDbPath();

    std::string dbPath_;
    sqlite3 *db_;
    std::mutex mutex_;
};

} // namespace akshar

#endif // CORE_CACHE_H
