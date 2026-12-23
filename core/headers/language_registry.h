/**
 * Lazy thread-safe registry caching per-language resource packs (AKSHAR5 word trie,
 * emoji trie, isolated syllable rule provider, and optional AI provider).
 */
#ifndef CORE_LANGUAGE_REGISTRY_H
#define CORE_LANGUAGE_REGISTRY_H

#include "../include/akshar.h"
#include "pillars/ai_provider.h"
#include "pillars/dictionary.h"
#include "pillars/rule_provider.h"
#include <memory>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace akshar {

struct LanguagePack {
    std::string code;
    std::unique_ptr<DictionaryTrie> dict;
    std::unique_ptr<DictionaryTrie> emojiDict;
    std::unique_ptr<IRuleProvider> rules;
    std::unique_ptr<IAiProvider> ai;
    bool hasFallback = false;
};

class LanguageRegistry {
public:
    LanguageRegistry() = default;
    ~LanguageRegistry() = default;

    std::shared_ptr<LanguagePack> getOrLoad(const std::string &langCode);

    bool getPillarStatus(const std::string &langCode,
                         bool cacheReady,
                         bool googleReady,
                         AksharLanguageStatus &outStatus);

    bool getLanguageMetrics(const std::string &langCode,
                            uint32_t cacheWordCount,
                            bool googleReady,
                            AksharLanguageMetrics &outMetrics);

private:
    std::shared_mutex mutex_;
    std::unordered_map<std::string, std::shared_ptr<LanguagePack>> packs_;
};

} // namespace akshar

#endif // CORE_LANGUAGE_REGISTRY_H
