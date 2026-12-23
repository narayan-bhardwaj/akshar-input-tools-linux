#include "language_registry.h"
#include "languages.h"
#include "lexicons/hi_lexicon.h"
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace akshar {

namespace {

std::vector<std::string> candidateEmojiBinaryPaths(const std::string &code) {
    std::vector<std::string> paths;
    if (code.empty() ||
        code.find('/') != std::string::npos ||
        code.find('\\') != std::string::npos ||
        code.find("..") != std::string::npos) {
        return paths;
    }
    const char *xdgData = std::getenv("XDG_DATA_HOME");
    const char *home = std::getenv("HOME");
    const std::string fname = "emoji_" + code + ".bin";
    if (xdgData && xdgData[0] != '\0') {
        paths.push_back(std::string(xdgData) + "/akshar/emoji/" + fname);
    }
    if (home && home[0] != '\0') {
        paths.push_back(std::string(home) + "/.local/share/akshar/emoji/" + fname);
    }
    paths.push_back("/usr/local/share/akshar/emoji/" + fname);
    paths.push_back("/usr/share/akshar/emoji/" + fname);
    paths.push_back("build/data/emoji/" + fname);
    paths.push_back("../build/data/emoji/" + fname);
    paths.push_back("../../build/data/emoji/" + fname);
    return paths;
}

} // namespace

std::shared_ptr<LanguagePack> LanguageRegistry::getOrLoad(const std::string &langCode) {
    std::string code = stripLangSubtag(langCode);
    if (code.empty()) {
        return nullptr;
    }

    {
        std::shared_lock<std::shared_mutex> readLock(mutex_);
        auto it = packs_.find(code);
        if (it != packs_.end()) {
            return it->second;
        }
    }

    // Perform dictionary/emoji disk I/O outside mutex_ so loading one language never blocks others.
    auto pack = std::make_shared<LanguagePack>();
    pack->code = code;
    pack->dict = std::make_unique<DictionaryTrie>(/*autoLoad=*/false, code);
    if (code == "hi") {
        lexicons::loadHindiFallbackLexicon(*pack->dict);
        pack->hasFallback = true;
    }
    if (code != "en") {
        pack->dict->loadBinaryForLang(code, "");
    }
    pack->emojiDict = std::make_unique<DictionaryTrie>(/*autoLoad=*/false, code);
    for (const auto &emojiPath : candidateEmojiBinaryPaths(code)) {
        if (pack->emojiDict->loadBinaryForLang(code, emojiPath)) {
            break;
        }
    }
    pack->rules = createRuleProviderForLang(code);
    pack->ai = nullptr;

    std::unique_lock<std::shared_mutex> writeLock(mutex_);
    auto [it, inserted] = packs_.emplace(code, pack);
    return it->second;
}

bool LanguageRegistry::getPillarStatus(const std::string &langCode,
                                       bool cacheReady,
                                       bool googleReady,
                                       AksharLanguageStatus &outStatus) {
    std::memset(&outStatus, 0, sizeof(outStatus));
    const AksharLanguage *meta = findLanguageByCode(langCode);
    if (!meta) {
        return false;
    }

    auto pack = getOrLoad(meta->code);
    if (!pack) {
        return false;
    }

    outStatus.lang_code = meta->code;
    bool isEnglish = (std::strcmp(meta->code, "en") == 0);
    outStatus.cache = isEnglish
        ? AksharPillarInfo{AKSHAR_PILLAR_MISSING, "Not needed (Roman script)"}
        : (cacheReady
            ? AksharPillarInfo{AKSHAR_PILLAR_READY, "Shared SQLite cache (lang, word)"}
            : AksharPillarInfo{AKSHAR_PILLAR_MISSING, "Cache database unavailable"});

    if (pack->dict && pack->dict->isBinaryLoaded()) {
        outStatus.dict = AksharPillarInfo{AKSHAR_PILLAR_READY, "MARISA trie dictionary loaded"};
    } else if (pack->hasFallback && std::strcmp(meta->code, "hi") == 0) {
        outStatus.dict = AksharPillarInfo{AKSHAR_PILLAR_BASIC, "583-word fallback lexicon"};
    } else if (pack->dict && pack->dict->hasFallbackEntries(meta->code)) {
        outStatus.dict = AksharPillarInfo{AKSHAR_PILLAR_BASIC, "Custom fallback lexicon loaded"};
    } else {
        outStatus.dict = AksharPillarInfo{AKSHAR_PILLAR_MISSING, "No dictionary installed"};
    }

    outStatus.rules = pack->rules
        ? pack->rules->status()
        : AksharPillarInfo{AKSHAR_PILLAR_MISSING, "No rule provider available"};

    if (!googleReady) {
        outStatus.google = AksharPillarInfo{AKSHAR_PILLAR_MISSING, "HTTP fetcher unavailable"};
    } else if (supportsGoogleInputTools(meta->code)) {
        outStatus.google = AksharPillarInfo{AKSHAR_PILLAR_READY, "Google Input Tools API ready"};
    } else {
        outStatus.google = AksharPillarInfo{AKSHAR_PILLAR_MISSING, "Not available"};
    }

    outStatus.ai = getAiPillarStatus(meta->code, pack->ai.get());
    return true;
}

bool LanguageRegistry::getLanguageMetrics(const std::string &langCode,
                                          uint32_t cacheWordCount,
                                          bool googleReady,
                                          AksharLanguageMetrics &outMetrics) {
    std::memset(&outMetrics, 0, sizeof(outMetrics));
    const AksharLanguage *meta = findLanguageByCode(langCode);
    if (!meta) {
        return false;
    }

    auto pack = getOrLoad(meta->code);
    if (!pack) {
        return false;
    }

    const std::string code = meta->code;
    outMetrics.cache_word_count = (code == "en") ? 0U : cacheWordCount;

    if (pack->dict && pack->dict->isBinaryLoaded()) {
        outMetrics.dict_word_count = pack->dict->binaryWordCount();
        outMetrics.dict_is_binary = 1;
    } else if (pack->dict && pack->dict->hasFallbackEntries(code)) {
        outMetrics.dict_word_count = pack->dict->fallbackKeyCount(code);
        outMetrics.dict_is_binary = 0;
    }

    outMetrics.rule_detail_tier = pack->rules ? pack->rules->detailTier() : 0;
    outMetrics.google_supported = (googleReady && supportsGoogleInputTools(code)) ? 1 : 0;

    AksharPillarInfo aiInfo = getAiPillarStatus(code, pack->ai.get());
    if (aiInfo.state == AKSHAR_PILLAR_READY) {
        outMetrics.ai_tier = 3;
    } else if (aiInfo.state == AKSHAR_PILLAR_BASIC) {
        outMetrics.ai_tier = 1;
    } else {
        outMetrics.ai_tier = 0;
    }

    const bool isNonCldr = (code == "brx" || code == "doi" || code == "gom" || code == "ks" ||
                            code == "mai" || code == "mni" || code == "sa" || code == "sat");
    bool hasEmojiDict = (pack->emojiDict && pack->emojiDict->isBinaryLoaded());
    if (!hasEmojiDict && code != "en") {
        auto enPack = getOrLoad("en");
        hasEmojiDict = (enPack && enPack->emojiDict && enPack->emojiDict->isBinaryLoaded());
    }
    outMetrics.emoji_tier = hasEmojiDict ? (isNonCldr ? 1 : 2) : 0;
    outMetrics.has_native_digits = (code == "en") ? 0 : 1;
    return true;
}

} // namespace akshar
