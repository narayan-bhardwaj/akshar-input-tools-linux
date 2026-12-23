/**
 * Pillar 3: Shared SQLite recents cache (used by both GTK 4 App and Fcitx 5 IME).
 * Stores ordered candidate lists plus per-candidate pick counts (`candidate_hits`),
 * uses WAL mode + BEGIN IMMEDIATE transactions for safe multi-process updates,
 * and migrates pre-AKSHAR5 databases automatically on open.
 */
#include "pillars/cache.h"
#include "util/json_util.h"
#include "languages.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <unistd.h>

namespace akshar {

namespace fs = std::filesystem;

CacheManager::CacheManager(const std::string &customDbPath)
    : db_(nullptr) {
    if (!customDbPath.empty()) {
        dbPath_ = customDbPath;
    } else {
        dbPath_ = getDefaultDbPath();
    }
    initDb();
}

CacheManager::~CacheManager() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

std::string CacheManager::getDefaultDbPath() {
    fs::path dir;
    const char *xdgCache = std::getenv("XDG_CACHE_HOME");
    if (xdgCache && xdgCache[0] != '\0') {
        dir = fs::path(xdgCache) / "akshar-input-tools";
    } else {
        const char *home = std::getenv("HOME");
        if (!home || home[0] == '\0') {
            const char *tmp = std::getenv("TMPDIR");
            fs::path tmpDir = (tmp && tmp[0] != '\0') ? fs::path(tmp) : fs::path("/tmp");
            return (tmpDir / ("akshar_cache_" + std::to_string(static_cast<unsigned long>(getuid())) + ".sqlite3")).string();
        }
        dir = fs::path(home) / ".cache" / "akshar-input-tools";
    }

    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / "cache.sqlite3").string();
}

void CacheManager::initDb() {
    std::lock_guard<std::mutex> lock(mutex_);

    try {
        fs::path p(dbPath_);
        if (p.has_parent_path()) {
            std::error_code ec;
            fs::create_directories(p.parent_path(), ec);
        }
    } catch (...) {}

    int rc = sqlite3_open_v2(dbPath_.c_str(), &db_,
                             SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                             nullptr);
    if (rc != SQLITE_OK) {
        std::cerr << "[AksharCore] Failed to open SQLite database: "
                  << (db_ ? sqlite3_errmsg(db_) : sqlite3_errstr(rc)) << std::endl;
        if (db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        return;
    }

    sqlite3_busy_timeout(db_, 5000);

    const char *schema =
        "CREATE TABLE IF NOT EXISTS cache ("
        "  lang TEXT,"
        "  word TEXT,"
        "  candidates TEXT,"
        "  hit_count INTEGER DEFAULT 1,"
        "  candidate_hits TEXT DEFAULT '{}',"
        "  updated_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,"
        "  PRIMARY KEY (lang, word)"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_cache_lookup ON cache(lang, word);"
        "PRAGMA journal_mode = WAL;"
        "PRAGMA synchronous = NORMAL;";

    char *errMsg = nullptr;
    rc = sqlite3_exec(db_, schema, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        std::cerr << "[AksharCore] SQLite schema error: " << (errMsg ? errMsg : "unknown") << std::endl;
        sqlite3_free(errMsg);
        sqlite3_close(db_);
        db_ = nullptr;
        return;
    }

    // Safe migration for existing cache DBs created before candidate_hits column existed
    bool hasCandidateHits = false;
    bool pragmaOk = false;
    sqlite3_stmt *infoStmt = nullptr;
    if (sqlite3_prepare_v2(db_, "PRAGMA table_info(cache);", -1, &infoStmt, nullptr) == SQLITE_OK) {
        int stepRc = SQLITE_DONE;
        while ((stepRc = sqlite3_step(infoStmt)) == SQLITE_ROW) {
            const unsigned char *colName = sqlite3_column_text(infoStmt, 1);
            if (colName && std::string(reinterpret_cast<const char *>(colName)) == "candidate_hits") {
                hasCandidateHits = true;
                break;
            }
        }
        pragmaOk = (stepRc == SQLITE_DONE || stepRc == SQLITE_ROW);
        sqlite3_finalize(infoStmt);
    }
    if (pragmaOk && !hasCandidateHits) {
        char *alterErr = nullptr;
        int alterRc = sqlite3_exec(db_, "ALTER TABLE cache ADD COLUMN candidate_hits TEXT DEFAULT '{}';", nullptr, nullptr, &alterErr);
        if (alterRc != SQLITE_OK) {
            std::cerr << "[AksharCore] SQLite migration error: " << (alterErr ? alterErr : "unknown") << std::endl;
            sqlite3_free(alterErr);
        }
    }
}

bool CacheManager::getLocked(const std::string &lang,
                             const std::string &word,
                             std::vector<std::string> &outCandidates,
                             std::unordered_map<std::string, uint32_t> *outHits) {
    outCandidates.clear();
    if (outHits) outHits->clear();
    if (!db_) return false;

    const char *sql = "SELECT candidates, candidate_hits FROM cache WHERE lang = ? AND word = ? LIMIT 1;";
    sqlite3_stmt *stmt = nullptr;

    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }

    sqlite3_bind_text(stmt, 1, lang.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, word.c_str(), -1, SQLITE_STATIC);

    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });

    bool found = false;
    int stepRc = sqlite3_step(stmt);
    if (stepRc == SQLITE_ROW) {
        const unsigned char *text = sqlite3_column_text(stmt, 0);
        int textBytes = sqlite3_column_bytes(stmt, 0);
        if (text && textBytes >= 0) {
            std::string jsonStr(reinterpret_cast<const char *>(text), static_cast<size_t>(textBytes));
            std::vector<std::string> parsed;
            if (json::parseStringArray(jsonStr, parsed)) {
                for (auto &item : parsed) {
                    if (!item.empty() && !isDisallowedAsciiCandidate(item) && (wordAllDigits || !isAllAscii(item))) {
                        outCandidates.push_back(std::move(item));
                    }
                }
                found = !outCandidates.empty();
            }
        }
        if (outHits) {
            const unsigned char *hitsText = sqlite3_column_text(stmt, 1);
            int hitsBytes = sqlite3_column_bytes(stmt, 1);
            if (hitsText && hitsBytes > 0) {
                std::string hitsJson(reinterpret_cast<const char *>(hitsText), static_cast<size_t>(hitsBytes));
                if (!json::parseStringUintMap(hitsJson, *outHits)) {
                    outHits->clear();
                }
            }
        }
    } else if (stepRc != SQLITE_DONE) {
        std::cerr << "[AksharCore] SQLite cache lookup error: " << sqlite3_errmsg(db_) << std::endl;
    }
    sqlite3_finalize(stmt);
    return found;
}

bool CacheManager::setLocked(const std::string &lang,
                             const std::string &word,
                             const std::vector<std::string> &candidates,
                             const std::unordered_map<std::string, uint32_t> *candidateHits) {
    if (!db_ || candidates.empty()) return false;

    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });

    std::vector<std::string> filtered;
    filtered.reserve(candidates.size());
    for (const auto &c : candidates) {
        if (!c.empty() && !isDisallowedAsciiCandidate(c) && (wordAllDigits || !isAllAscii(c))) {
            if (std::find(filtered.begin(), filtered.end(), c) == filtered.end()) {
                filtered.push_back(c);
            }
        }
    }
    if (filtered.empty()) return false;

    std::string jsonStr = json::serializeStringArray(filtered);
    std::string hitsJson = candidateHits ? json::serializeStringUintMap(*candidateHits) : "{}";

    const char *sql = candidateHits
        ? "INSERT INTO cache (lang, word, candidates, hit_count, candidate_hits, updated_at) "
          "VALUES (?, ?, ?, 1, ?, CURRENT_TIMESTAMP) "
          "ON CONFLICT(lang, word) DO UPDATE SET "
          "  candidates = excluded.candidates, "
          "  hit_count = hit_count + 1, "
          "  candidate_hits = excluded.candidate_hits, "
          "  updated_at = CURRENT_TIMESTAMP;"
        : "INSERT INTO cache (lang, word, candidates, hit_count, candidate_hits, updated_at) "
          "VALUES (?, ?, ?, 1, ?, CURRENT_TIMESTAMP) "
          "ON CONFLICT(lang, word) DO UPDATE SET "
          "  candidates = excluded.candidates, "
          "  hit_count = hit_count + 1, "
          "  candidate_hits = COALESCE(cache.candidate_hits, '{}'), "
          "  updated_at = CURRENT_TIMESTAMP;";

    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return false;
    }

    sqlite3_bind_text(stmt, 1, lang.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, word.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, jsonStr.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, hitsJson.c_str(), -1, SQLITE_TRANSIENT);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return rc == SQLITE_DONE;
}

bool CacheManager::get(const std::string &lang, const std::string &word, std::vector<std::string> &outCandidates) {
    std::lock_guard<std::mutex> lock(mutex_);
    return getLocked(lang, word, outCandidates, nullptr);
}

bool CacheManager::getWithHits(const std::string &lang,
                               const std::string &word,
                               std::vector<std::string> &outCandidates,
                               std::unordered_map<std::string, uint32_t> &outHits) {
    std::lock_guard<std::mutex> lock(mutex_);
    return getLocked(lang, word, outCandidates, &outHits);
}

bool CacheManager::set(const std::string &lang, const std::string &word, const std::vector<std::string> &candidates) {
    std::lock_guard<std::mutex> lock(mutex_);
    return setLocked(lang, word, candidates, nullptr);
}

bool CacheManager::mergeNetwork(const std::string &lang,
                                const std::string &word,
                                const std::vector<std::string> &netCandidates) {
    if (word.empty() || netCandidates.empty()) return false;
    bool wordAllDigits = std::all_of(word.begin(), word.end(),
                                     [](unsigned char c) { return std::isdigit(c); });
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    const bool began = (sqlite3_exec(db_, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) == SQLITE_OK);
    std::vector<std::string> existing;
    std::unordered_map<std::string, uint32_t> hits;
    getLocked(lang, word, existing, &hits);

    std::vector<std::string> merged;
    merged.reserve(existing.size() + netCandidates.size());
    auto pushUnique = [&](const std::string &c) {
        if (c.empty() || isDisallowedAsciiCandidate(c) || (!wordAllDigits && isAllAscii(c))) return;
        if (std::find(merged.begin(), merged.end(), c) == merged.end()) {
            merged.push_back(c);
        }
    };
    // Preserve learned user picks (hits > 0) ahead of network results
    for (const auto &c : existing) {
        auto it = hits.find(c);
        if (it != hits.end() && it->second > 0) pushUnique(c);
    }
    for (const auto &c : netCandidates) {
        pushUnique(c);
    }
    for (const auto &c : existing) {
        pushUnique(c);
    }
    bool ok = setLocked(lang, word, merged, hits.empty() ? nullptr : &hits);
    if (began) {
        sqlite3_exec(db_, ok ? "COMMIT;" : "ROLLBACK;", nullptr, nullptr, nullptr);
    }
    return ok;
}

bool CacheManager::learn(const std::string &lang, const std::string &word, const std::string &chosenCandidate) {
    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });
    // Never store empty word or raw English/disallowed ASCII entries in learned recents
    if (word.empty() || chosenCandidate.empty() || isDisallowedAsciiCandidate(chosenCandidate) ||
        (!wordAllDigits && isAllAscii(chosenCandidate))) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    const bool began = (sqlite3_exec(db_, "BEGIN IMMEDIATE;", nullptr, nullptr, nullptr) == SQLITE_OK);
    std::vector<std::string> existing;
    std::unordered_map<std::string, uint32_t> hits;
    getLocked(lang, word, existing, &hits);

    // Only increment explicit user picks; leave unpicked cached entries without fabricated hit counts
    auto hitIt = hits.find(chosenCandidate);
    if (hitIt == hits.end()) {
        hits[chosenCandidate] = 1;
    } else if (hitIt->second < std::numeric_limits<uint32_t>::max()) {
        hitIt->second += 1;
    }

    // Reorder: place chosenCandidate at index 0
    std::vector<std::string> reordered;
    reordered.reserve(existing.size() + 1);
    reordered.push_back(chosenCandidate);
    for (const auto &c : existing) {
        if (c != chosenCandidate && !isDisallowedAsciiCandidate(c) && (wordAllDigits || !isAllAscii(c))) {
            reordered.push_back(c);
        }
    }
    bool ok = setLocked(lang, word, reordered, &hits);
    if (began) {
        sqlite3_exec(db_, ok ? "COMMIT;" : "ROLLBACK;", nullptr, nullptr, nullptr);
    }
    return ok;
}

uint32_t CacheManager::countForLang(const std::string &langCode) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return 0;
    std::string clean = stripLangSubtag(langCode);
    if (clean.empty()) return 0;
    std::string escaped;
    escaped.reserve(clean.size() + 4);
    for (char ch : clean) {
        if (ch == '%' || ch == '_' || ch == '\\') escaped.push_back('\\');
        escaped.push_back(ch);
    }
    std::string prefix = escaped + "-%";
    const char *sql = "SELECT COUNT(*) FROM cache WHERE lang = ? OR lang LIKE ? ESCAPE '\\';";
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return 0;
    }
    sqlite3_bind_text(stmt, 1, clean.c_str(), -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, prefix.c_str(), -1, SQLITE_STATIC);
    uint32_t total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        int c = sqlite3_column_int(stmt, 0);
        if (c > 0) total = static_cast<uint32_t>(c);
    }
    sqlite3_finalize(stmt);
    return total;
}

bool CacheManager::isOpen() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return db_ != nullptr;
}

bool CacheManager::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!db_) return false;

    char *errMsg = nullptr;
    int rc = sqlite3_exec(db_, "DELETE FROM cache; PRAGMA wal_checkpoint(TRUNCATE);", nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        std::cerr << "[AksharCore] Failed to clear SQLite cache: " << (errMsg ? errMsg : sqlite3_errstr(rc)) << std::endl;
        sqlite3_free(errMsg);
        return false;
    }
    return true;
}

} // namespace akshar
