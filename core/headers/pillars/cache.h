#ifndef CORE_CACHE_H
#define CORE_CACHE_H

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <mutex>
#include <sqlite3.h>

namespace akshar {

class CacheManager {
public:
    explicit CacheManager(const std::string &customDbPath = "");
    ~CacheManager();

    bool get(const std::string &lang, const std::string &word, std::vector<std::string> &outCandidates);
    bool getWithHits(const std::string &lang,
                     const std::string &word,
                     std::vector<std::string> &outCandidates,
                     std::unordered_map<std::string, uint32_t> &outHits);
    bool set(const std::string &lang, const std::string &word, const std::vector<std::string> &candidates);
    bool mergeNetwork(const std::string &lang, const std::string &word, const std::vector<std::string> &netCandidates);
    bool learn(const std::string &lang, const std::string &word, const std::string &chosenCandidate);
    uint32_t countForLang(const std::string &langCode) const;
    bool clear();
    bool isOpen() const;

private:
    void initDb();
    std::string getDefaultDbPath();
    bool getLocked(const std::string &lang,
                   const std::string &word,
                   std::vector<std::string> &outCandidates,
                   std::unordered_map<std::string, uint32_t> *outHits = nullptr);
    bool setLocked(const std::string &lang,
                   const std::string &word,
                   const std::vector<std::string> &candidates,
                   const std::unordered_map<std::string, uint32_t> *candidateHits = nullptr);

    std::string dbPath_;
    sqlite3 *db_;
    mutable std::mutex mutex_;
};

} // namespace akshar

#endif // CORE_CACHE_H
