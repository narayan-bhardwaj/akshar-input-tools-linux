#include "../include/akshar.h"
#include "cache.h"
#include "fetcher.h"
#include "languages.h"
#include "dictionary.h"
#include "barahkhadi.h"

#include <cstring>
#include <cstdlib>
#include <cctype>
#include <thread>
#include <memory>
#include <vector>
#include <string>
#include <algorithm>

static void filterIndicCandidates(const std::string &word, std::vector<std::string> &list) {
    bool wordAllDigits = !word.empty() && std::all_of(word.begin(), word.end(),
                                                      [](unsigned char c) { return std::isdigit(c); });
    list.erase(std::remove_if(list.begin(), list.end(), [&](const std::string &c) {
        return c.empty() || akshar::isDisallowedAsciiCandidate(c) || (!wordAllDigits && akshar::isAllAscii(c));
    }), list.end());
}

struct AksharEngine {
    std::unique_ptr<akshar::CacheManager> cache;
    std::unique_ptr<akshar::HttpFetcher> fetcher;
    std::unique_ptr<akshar::DictionaryTrie> dictionary;
    std::unique_ptr<akshar::BarahkhadiEngine> barahkhadi;

    AksharEngine(const char *dbPath) {
        cache = std::make_unique<akshar::CacheManager>(dbPath ? dbPath : "");
        fetcher = std::make_unique<akshar::HttpFetcher>();
        dictionary = std::make_unique<akshar::DictionaryTrie>();
        barahkhadi = std::make_unique<akshar::BarahkhadiEngine>();
    }
};

extern "C" {

AksharEngine *akshar_engine_create(const char *custom_db_path) {
    try {
        return new AksharEngine(custom_db_path);
    } catch (...) {
        return nullptr;
    }
}

void akshar_engine_destroy(AksharEngine *engine) {
    delete engine;
}

static AksharCandidates *make_candidates_struct(const std::vector<std::string> &list) {
    AksharCandidates *res = (AksharCandidates *)std::malloc(sizeof(AksharCandidates));
    if (!res) return nullptr;

    res->count = list.size();
    if (res->count == 0) {
        res->items = nullptr;
        return res;
    }

    res->items = (char **)std::malloc(sizeof(char *) * res->count);
    for (size_t i = 0; i < res->count; ++i) {
        res->items[i] = strdup(list[i].c_str());
    }
    return res;
}

// Pillar 1: Pure Algorithmic Rules Only (0 manual word mappings)
AksharCandidates *akshar_transliterate_rules(AksharEngine *engine,
                                            const char *lang_code,
                                            const char *word,
                                            int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = lang_code;
    size_t dash = cleanLang.find("-");
    if (dash != std::string::npos) {
        cleanLang = cleanLang.substr(0, dash);
    }

    int num = max_candidates > 0 ? max_candidates : 5;
    std::vector<std::string> results = engine->barahkhadi->transliterate(cleanLang, word, num);
    filterIndicCandidates(word, results);
    return make_candidates_struct(results);
}

// Pillar 2: Trie Dictionary Lookup Only
AksharCandidates *akshar_dictionary_lookup(AksharEngine *engine,
                                          const char *lang_code,
                                          const char *word,
                                          int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = lang_code;
    size_t dash = cleanLang.find("-");
    if (dash != std::string::npos) {
        cleanLang = cleanLang.substr(0, dash);
    }

    std::vector<std::string> results;
    if (engine->dictionary->lookup(cleanLang, word, results)) {
        filterIndicCandidates(word, results);
        int num = max_candidates > 0 ? max_candidates : 5;
        if (static_cast<int>(results.size()) > num) {
            results.resize(num);
        }
        return make_candidates_struct(results);
    }
    return nullptr;
}

bool akshar_dictionary_load_file(AksharEngine *engine,
                                 const char *lang_code,
                                 const char *file_path) {
    if (!engine || !lang_code || !file_path) return false;
    std::string cleanLang = lang_code;
    size_t dash = cleanLang.find("-");
    if (dash != std::string::npos) cleanLang = cleanLang.substr(0, dash);
    return engine->dictionary->loadFromFile(file_path, cleanLang);
}

bool akshar_dictionary_load_binary(AksharEngine *engine, const char *bin_path) {
    if (!engine) return false;
    std::string path = bin_path ? bin_path : "";
    return engine->dictionary->loadBinary(path);
}

bool akshar_dictionary_is_loaded(AksharEngine *engine) {
    if (!engine) return false;
    return engine->dictionary->isBinaryLoaded();
}

// Unified Offline Transliteration: Pillar 2 (Dictionary Trie) + Pillar 1 (Pure Rules)
AksharCandidates *akshar_transliterate_barahkhadi(AksharEngine *engine,
                                                 const char *lang_code,
                                                 const char *word,
                                                 int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string cleanLang = lang_code;
    size_t dash = cleanLang.find("-");
    if (dash != std::string::npos) {
        cleanLang = cleanLang.substr(0, dash);
    }

    int num = max_candidates > 0 ? max_candidates : 5;
    std::vector<std::string> combined;

    // 1. Query Pillar 2: Trie Dictionary
    std::vector<std::string> dictResults;
    if (engine->dictionary->lookup(cleanLang, word, dictResults)) {
        for (const auto &c : dictResults) {
            if (std::find(combined.begin(), combined.end(), c) == combined.end()) {
                combined.push_back(c);
            }
        }
    }

    // 2. Query Pillar 1: Pure Algorithmic Rules
    std::vector<std::string> ruleResults = engine->barahkhadi->transliterate(cleanLang, word, num);
    for (const auto &c : ruleResults) {
        if (std::find(combined.begin(), combined.end(), c) == combined.end()) {
            combined.push_back(c);
        }
    }

    filterIndicCandidates(word, combined);

    if (static_cast<int>(combined.size()) > num) {
        combined.resize(num);
    }

    return make_candidates_struct(combined);
}

// Pillar 3: SQLite Cache Query
AksharCandidates *akshar_get_cached_candidates(AksharEngine *engine,
                                               const char *lang_code,
                                               const char *word,
                                               int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string fullLang = akshar::normalizeLangId(lang_code);
    std::string wordStr = word;
    int num = max_candidates > 0 ? max_candidates : 5;

    std::vector<std::string> results;
    if (engine->cache->get(fullLang, wordStr, results)) {
        filterIndicCandidates(wordStr, results);
        if (!results.empty()) {
            if (static_cast<int>(results.size()) > num) {
                results.resize(num);
            }
            return make_candidates_struct(results);
        }
    }
    return nullptr;
}

// Pillar 4: Google Cloud API
AksharCandidates *akshar_fetch_google_api(AksharEngine *engine,
                                         const char *lang_code,
                                         const char *word,
                                         int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string fullLang = akshar::normalizeLangId(lang_code);
    std::string wordStr = word;
    int num = max_candidates > 0 ? max_candidates : 5;

    // 1. Check local cache
    std::vector<std::string> results;
    if (engine->cache->get(fullLang, wordStr, results)) {
        filterIndicCandidates(wordStr, results);
        if (!results.empty()) {
            return make_candidates_struct(results);
        }
    }

    // 2. Fetch from Google endpoint
    results = engine->fetcher->fetch(fullLang, wordStr, num);
    filterIndicCandidates(wordStr, results);

    // 3. Save to cache
    if (!results.empty()) {
        engine->cache->set(fullLang, wordStr, results);
    }

    return make_candidates_struct(results);
}

void akshar_fetch_google_api_async(AksharEngine *engine,
                                   const char *lang_code,
                                   const char *word,
                                   int max_candidates,
                                   AksharCallback callback,
                                   void *user_data) {
    if (!callback) return;
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        callback(nullptr, user_data);
        return;
    }

    std::string langStr = lang_code;
    std::string wordStr = word;

    std::thread([engine, langStr, wordStr, max_candidates, callback, user_data]() {
        AksharCandidates *res = akshar_fetch_google_api(engine, langStr.c_str(), wordStr.c_str(), max_candidates);
        callback(res, user_data);
    }).detach();
}

AksharCandidates *akshar_transliterate_sync(AksharEngine *engine,
                                           const char *lang_code,
                                           const char *word,
                                           int max_candidates) {
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        return nullptr;
    }

    std::string fullLang = akshar::normalizeLangId(lang_code);
    std::string wordStr = word;
    int num = max_candidates > 0 ? max_candidates : 5;

    // 1. Try local cache (Pillar 3)
    std::vector<std::string> results;
    if (engine->cache->get(fullLang, wordStr, results) && !results.empty()) {
        return make_candidates_struct(results);
    }

    // 2. Try Dictionary Trie + Barahkhadi (Pillar 2 + Pillar 1)
    std::string cleanLang = lang_code;
    size_t dash = cleanLang.find("-");
    if (dash != std::string::npos) cleanLang = cleanLang.substr(0, dash);

    std::vector<std::string> dictResults;
    if (engine->dictionary->lookup(cleanLang, wordStr, dictResults)) {
        for (const auto &c : dictResults) {
            results.push_back(c);
        }
    }

    std::vector<std::string> ruleResults = engine->barahkhadi->transliterate(cleanLang, wordStr, num);
    for (const auto &c : ruleResults) {
        if (std::find(results.begin(), results.end(), c) == results.end()) {
            results.push_back(c);
        }
    }

    // 3. Fetch from network (Pillar 4)
    std::vector<std::string> netResults = engine->fetcher->fetch(fullLang, wordStr, num);
    for (const auto &nr : netResults) {
        if (std::find(results.begin(), results.end(), nr) == results.end()) {
            results.push_back(nr);
        }
    }

    // 4. Cache valid results
    filterIndicCandidates(wordStr, netResults);
    if (!netResults.empty()) {
        engine->cache->set(fullLang, wordStr, netResults);
    }

    filterIndicCandidates(wordStr, results);
    if (static_cast<int>(results.size()) > num) {
        results.resize(num);
    }

    return make_candidates_struct(results);
}

void akshar_transliterate_async(AksharEngine *engine,
                               const char *lang_code,
                               const char *word,
                               int max_candidates,
                               AksharCallback callback,
                               void *user_data) {
    if (!callback) return;
    if (!engine || !lang_code || !word || strlen(word) == 0) {
        callback(nullptr, user_data);
        return;
    }

    std::string langStr = lang_code;
    std::string wordStr = word;

    std::thread([engine, langStr, wordStr, max_candidates, callback, user_data]() {
        AksharCandidates *res = akshar_transliterate_sync(engine, langStr.c_str(), wordStr.c_str(), max_candidates);
        callback(res, user_data);
    }).detach();
}

void akshar_learn_word(AksharEngine *engine,
                      const char *lang_code,
                      const char *word,
                      const char *chosen_candidate) {
    if (!engine || !lang_code || !word || !chosen_candidate) return;
    if (strlen(chosen_candidate) == 0 || akshar::isAllAscii(chosen_candidate)) return;
    std::string fullLang = akshar::normalizeLangId(lang_code);
    engine->cache->learn(fullLang, word, chosen_candidate);
}

void akshar_free_candidates(AksharCandidates *candidates) {
    if (!candidates) return;
    if (candidates->items) {
        for (size_t i = 0; i < candidates->count; ++i) {
            std::free(candidates->items[i]);
        }
        std::free(candidates->items);
    }
    std::free(candidates);
}

const AksharLanguage *akshar_get_supported_languages(size_t *count) {
    return akshar::getLanguages(count);
}

} // extern "C"
