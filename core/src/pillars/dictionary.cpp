#include "pillars/dictionary.h"
#include "languages.h"
#include <marisa.h>
#include <algorithm>
#include <cctype>
#include <climits>
#include <fstream>
#include <limits>
#include <mutex>
#include <sstream>
#include <string_view>
#include <unordered_set>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <cstdlib>

namespace akshar {

DictionaryTrie::DictionaryTrie(bool autoLoad, std::string primaryLang)
    : primaryLang_(stripLangSubtag(primaryLang)) {
    if (primaryLang_.empty()) primaryLang_ = "hi";
    mmapPtr_ = nullptr;
    mmapLength_ = 0;
    keyOffsets_ = nullptr;
    keyOffsetBlockCount_ = 0;
    keyFreqs_ = nullptr;
    candPool_ = nullptr;
    candPoolSize_ = 0;
    wordOffsets_ = nullptr;
    wordOffsetBlockCount_ = 0;
    wordPool_ = nullptr;
    wordPoolSize_ = 0;
    binNumKeys_ = 0;
    binNumWords_ = 0;

    if (autoLoad) {
        loadBinaryForLang(primaryLang_, "");
    }
}

bool DictionaryTrie::matchesPrimaryLang(const std::string &lang) const {
    std::string clean = stripLangSubtag(lang);
    return (clean == primaryLang_) || (primaryLang_ == "hi" && clean == "hin");
}

std::vector<std::string> DictionaryTrie::candidateBinaryPaths(const std::string &langCode) {
    std::string code = stripLangSubtag(langCode);
    std::vector<std::string> candidatePaths;
    if (code.empty() ||
        code.find('/') != std::string::npos ||
        code.find('\\') != std::string::npos ||
        code.find("..") != std::string::npos) {
        return candidatePaths;
    }

    const char *xdgData = std::getenv("XDG_DATA_HOME");
    const char *home = std::getenv("HOME");
    if (code == "hi") {
        const char *envPath = std::getenv("AKSHAR_DICT_PATH");
        if (envPath && envPath[0] != '\0') {
            candidatePaths.emplace_back(envPath);
        }
    }
    if (xdgData && xdgData[0] != '\0') {
        candidatePaths.push_back(std::string(xdgData) + "/akshar/dicts/" + code + ".bin");
    }
    if (home && home[0] != '\0') {
        candidatePaths.push_back(std::string(home) + "/.local/share/akshar/dicts/" + code + ".bin");
    }
    if (code == "hi") {
        if (xdgData && xdgData[0] != '\0') {
            candidatePaths.push_back(std::string(xdgData) + "/akshar/hindi_dict.bin");
        }
        if (home && home[0] != '\0') {
            candidatePaths.push_back(std::string(home) + "/.local/share/akshar/hindi_dict.bin");
        }
        candidatePaths.emplace_back("/usr/local/share/akshar/hindi_dict.bin");
        candidatePaths.emplace_back("/usr/share/akshar/hindi_dict.bin");
    }
    candidatePaths.push_back("/usr/local/share/akshar/dicts/" + code + ".bin");
    candidatePaths.push_back("/usr/share/akshar/dicts/" + code + ".bin");
    candidatePaths.push_back("build/data/dicts/" + code + ".bin");
    candidatePaths.push_back("../build/data/dicts/" + code + ".bin");
    candidatePaths.push_back("../../build/data/dicts/" + code + ".bin");
    if (code == "hi") {
        candidatePaths.emplace_back("build/data/hindi_dict.bin");
        candidatePaths.emplace_back("../build/data/hindi_dict.bin");
        candidatePaths.emplace_back("../../build/data/hindi_dict.bin");
    }
    return candidatePaths;
}

DictionaryTrie::~DictionaryTrie() {
    std::unique_lock<std::shared_mutex> lock(binMutex_);
    unloadBinary();
}

void DictionaryTrie::unloadBinary() {
    marisaTrie_.reset();
    if (mmapPtr_ && mmapPtr_ != MAP_FAILED) {
        munmap(mmapPtr_, mmapLength_);
    }
    mmapPtr_ = nullptr;
    mmapLength_ = 0;
    keyOffsets_ = nullptr;
    keyOffsetBlockCount_ = 0;
    keyFreqs_ = nullptr;
    candPool_ = nullptr;
    candPoolSize_ = 0;
    wordOffsets_ = nullptr;
    wordOffsetBlockCount_ = 0;
    wordPool_ = nullptr;
    wordPoolSize_ = 0;
    binNumKeys_ = 0;
    binNumWords_ = 0;
}

bool DictionaryTrie::loadBinary(const std::string &binPath) {
    return loadBinaryForLang(primaryLang_, binPath);
}

bool DictionaryTrie::loadBinaryForLang(const std::string &langCode, const std::string &binPath) {
    auto tryLoadPath = [this](const std::string &path) -> bool {
        if (path.empty()) {
            return false;
        }

        int fd = open(path.c_str(), O_RDONLY);
        if (fd < 0) {
            return false;
        }

        struct stat st;
        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
            st.st_size < static_cast<off_t>(sizeof(AksharMarisaHeader)) ||
            static_cast<uint64_t>(st.st_size) > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
            close(fd);
            return false;
        }

        const size_t fileSize = static_cast<size_t>(st.st_size);
        void *addr = mmap(nullptr, fileSize, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);

        if (addr == MAP_FAILED || !addr) {
            return false;
        }

        struct MmapGuard {
            void *ptr;
            size_t len;
            ~MmapGuard() {
                if (ptr && len > 0) munmap(ptr, len);
            }
            void release() {
                ptr = nullptr;
                len = 0;
            }
        } guard{addr, fileSize};

        const AksharMarisaHeader *hdr = reinterpret_cast<const AksharMarisaHeader *>(addr);
        if (std::memcmp(hdr->magic, "AKSHAR5\0", 8) != 0 || hdr->version != 5) {
            return false;
        }

        if (hdr->num_words > AKSHAR5_MAX_WORD_ID + 1 ||
            hdr->num_keys == std::numeric_limits<uint32_t>::max()) {
            return false;
        }

        const uint64_t fileSize64 = static_cast<uint64_t>(fileSize);
        const uint64_t keyOffsetCount64 = static_cast<uint64_t>(hdr->num_keys) + 1ULL;
        const uint64_t keyOffsetBlocks64 = (keyOffsetCount64 + AKSHAR5_DELTA_BLOCK_SIZE - 1ULL) / AKSHAR5_DELTA_BLOCK_SIZE;
        const uint64_t keyOffsetsBytes64 = keyOffsetBlocks64 * sizeof(AksharDeltaBlock64);
        const uint64_t keyFreqsBytes64 = static_cast<uint64_t>(hdr->num_keys) * sizeof(uint32_t);

        const uint64_t wordOffsetCount64 = static_cast<uint64_t>(hdr->num_words) + 1ULL;
        const uint64_t wordOffsetBlocks64 = (wordOffsetCount64 + AKSHAR5_DELTA_BLOCK_SIZE - 1ULL) / AKSHAR5_DELTA_BLOCK_SIZE;
        const uint64_t wordOffsetsBytes64 = wordOffsetBlocks64 * sizeof(AksharDeltaBlock64);

        if (keyOffsetBlocks64 > std::numeric_limits<uint32_t>::max() ||
            wordOffsetBlocks64 > std::numeric_limits<uint32_t>::max()) {
            return false;
        }

        auto validSpan = [&](uint64_t off, uint64_t len, uint64_t align) {
            return (align <= 1 || (off % align) == 0) &&
                   off >= sizeof(AksharMarisaHeader) &&
                   off <= fileSize64 &&
                   len <= fileSize64 - off;
        };

        if (!validSpan(sizeof(AksharMarisaHeader), hdr->marisa_size, 1) ||
            !validSpan(hdr->key_offsets_offset, keyOffsetsBytes64, alignof(uint32_t)) ||
            !validSpan(hdr->key_freqs_offset, keyFreqsBytes64, alignof(uint32_t)) ||
            !validSpan(hdr->cand_pool_offset, hdr->cand_pool_size, 1) ||
            !validSpan(hdr->word_offsets_offset, wordOffsetsBytes64, alignof(uint32_t)) ||
            !validSpan(hdr->word_pool_offset, hdr->word_pool_size, 1) ||
            sizeof(AksharMarisaHeader) + static_cast<uint64_t>(hdr->marisa_size) > hdr->key_offsets_offset ||
            static_cast<uint64_t>(hdr->key_offsets_offset) + keyOffsetsBytes64 > hdr->key_freqs_offset ||
            static_cast<uint64_t>(hdr->key_freqs_offset) + keyFreqsBytes64 > hdr->cand_pool_offset ||
            static_cast<uint64_t>(hdr->cand_pool_offset) + static_cast<uint64_t>(hdr->cand_pool_size) > hdr->word_offsets_offset ||
            static_cast<uint64_t>(hdr->word_offsets_offset) + wordOffsetsBytes64 > hdr->word_pool_offset) {
            return false;
        }

        auto trie = std::make_unique<marisa::Trie>();
        const uint8_t *base = reinterpret_cast<const uint8_t *>(addr);
        try {
            trie->map(base + sizeof(AksharMarisaHeader), hdr->marisa_size);
        } catch (...) {
            return false;
        }
        if (trie->num_keys() != hdr->num_keys) {
            return false;
        }

        std::unique_lock<std::shared_mutex> lock(binMutex_);
        unloadBinary();
        guard.release();
        mmapPtr_ = addr;
        mmapLength_ = fileSize;
        marisaTrie_ = std::move(trie);
        keyOffsets_ = reinterpret_cast<const AksharDeltaBlock64 *>(base + hdr->key_offsets_offset);
        keyOffsetBlockCount_ = static_cast<uint32_t>(keyOffsetBlocks64);
        keyFreqs_ = reinterpret_cast<const uint32_t *>(base + hdr->key_freqs_offset);
        candPool_ = base + hdr->cand_pool_offset;
        candPoolSize_ = hdr->cand_pool_size;
        wordOffsets_ = reinterpret_cast<const AksharDeltaBlock64 *>(base + hdr->word_offsets_offset);
        wordOffsetBlockCount_ = static_cast<uint32_t>(wordOffsetBlocks64);
        wordPool_ = base + hdr->word_pool_offset;
        wordPoolSize_ = hdr->word_pool_size;
        binNumKeys_ = hdr->num_keys;
        binNumWords_ = hdr->num_words;

        return true;
    };

    if (!binPath.empty()) {
        return tryLoadPath(binPath);
    }
    for (const auto &cp : candidateBinaryPaths(langCode)) {
        if (tryLoadPath(cp)) {
            return true;
        }
    }
    return false;
}

static inline bool decodeDeltaOffset64(const AksharDeltaBlock64 *blocks,
                                       uint32_t blockCount,
                                       uint32_t idx,
                                       uint32_t poolSize,
                                       uint32_t &outOffset) {
    const uint32_t b = idx >> 6;
    if (!blocks || b >= blockCount) return false;
    const uint64_t sum = static_cast<uint64_t>(blocks[b].base) + static_cast<uint64_t>(blocks[b].deltas[idx & 63U]);
    if (sum > poolSize) return false;
    outOffset = static_cast<uint32_t>(sum);
    return true;
}

void DictionaryTrie::decodeCandidatesAtId(uint32_t keyId,
                                          std::vector<std::string> &outCandidates,
                                          uint32_t *outTopFreq,
                                          std::vector<uint8_t> *outQFreqs) const {
    if (outTopFreq) *outTopFreq = 0;
    if (outQFreqs) outQFreqs->clear();
    if (!keyOffsets_ || !keyFreqs_ || !candPool_ || !wordOffsets_ || !wordPool_ || keyId >= binNumKeys_) {
        return;
    }

    uint32_t offset = 0;
    uint32_t endOffset = 0;
    if (!decodeDeltaOffset64(keyOffsets_, keyOffsetBlockCount_, keyId, candPoolSize_, offset) ||
        !decodeDeltaOffset64(keyOffsets_, keyOffsetBlockCount_, keyId + 1, candPoolSize_, endOffset) ||
        endOffset <= offset) {
        return;
    }

    const uint8_t candCount = candPool_[offset++];
    // AKSHAR5 entry layout: uint24 LE word_id (3 bytes) + uint8 quantized log-freq (1 byte)
    for (uint8_t i = 0; i < candCount && (endOffset - offset) >= 4; ++i) {
        const uint32_t wordId = static_cast<uint32_t>(candPool_[offset]) |
                                (static_cast<uint32_t>(candPool_[offset + 1]) << 8) |
                                (static_cast<uint32_t>(candPool_[offset + 2]) << 16);
        const uint8_t qfreq = candPool_[offset + 3];
        offset += 4;
        if (wordId >= binNumWords_) continue;

        uint32_t wStart = 0;
        uint32_t wEnd = 0;
        if (!decodeDeltaOffset64(wordOffsets_, wordOffsetBlockCount_, wordId, wordPoolSize_, wStart) ||
            !decodeDeltaOffset64(wordOffsets_, wordOffsetBlockCount_, wordId + 1, wordPoolSize_, wEnd) ||
            wEnd <= wStart) {
            continue;
        }

        std::string_view wordView(reinterpret_cast<const char *>(wordPool_ + wStart), wEnd - wStart);
        std::string word(wordView);
        if (word.find('\0') == std::string::npos &&
            !isDisallowedAsciiCandidate(word) &&
            std::find(outCandidates.begin(), outCandidates.end(), word) == outCandidates.end()) {
            if (i == 0 && outTopFreq) {
                // Exact per-key top-candidate frequency stored in AKSHAR5 key_freqs[keyId]
                *outTopFreq = keyFreqs_[keyId];
            }
            outCandidates.push_back(std::move(word));
            if (outQFreqs) outQFreqs->push_back(qfreq);
        }
    }
}

bool DictionaryTrie::lookupBinary(const std::string &latinWord,
                                  std::vector<std::string> &outCandidates,
                                  std::vector<uint8_t> *outQFreqs) const {
    if (!marisaTrie_ || !keyOffsets_ || !candPool_ || binNumKeys_ == 0 || latinWord.empty()) {
        return false;
    }

    std::string lowerKey = latinWord;
    for (char &c : lowerKey) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    marisa::Agent agent;
    agent.set_query(lowerKey.data(), lowerKey.size());
    try {
        if (!marisaTrie_->lookup(agent)) {
            return false;
        }
    } catch (...) {
        return false;
    }

    std::size_t keyId = agent.key().id();
    if (keyId >= binNumKeys_) {
        return false;
    }

    decodeCandidatesAtId(static_cast<uint32_t>(keyId), outCandidates, nullptr, outQFreqs);
    return !outCandidates.empty();
}

TrieNode *DictionaryTrie::getOrCreateRoot(const std::string &lang) {
    auto it = roots_.find(lang);
    if (it == roots_.end()) {
        auto node = std::make_unique<TrieNode>();
        TrieNode *ptr = node.get();
        roots_[lang] = std::move(node);
        return ptr;
    }
    return it->second.get();
}

const TrieNode *DictionaryTrie::getRoot(const std::string &lang) const {
    auto it = roots_.find(lang);
    if (it != roots_.end()) {
        return it->second.get();
    }
    return nullptr;
}

void DictionaryTrie::insertLocked(const std::string &lang,
                                  const std::string &latinWord,
                                  const std::vector<std::string> &candidates,
                                  int frequency) {
    if (latinWord.empty() || candidates.empty()) return;

    TrieNode *current = getOrCreateRoot(stripLangSubtag(lang));
    for (char c : latinWord) {
        char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (current->children.find(lc) == current->children.end()) {
            current->children[lc] = std::make_unique<TrieNode>();
        }
        current = current->children[lc].get();
    }

    current->isEndOfWord = true;
    current->candidates = candidates;
    current->frequency = frequency;
}

void DictionaryTrie::insert(const std::string &lang,
                            const std::string &latinWord,
                            const std::vector<std::string> &candidates,
                            int frequency) {
    if (latinWord.empty() || candidates.empty()) return;

    std::unique_lock<std::shared_mutex> lock(binMutex_);
    insertLocked(lang, latinWord, candidates, frequency);
}

bool DictionaryTrie::lookup(const std::string &lang,
                            const std::string &latinWord,
                            std::vector<std::string> &outCandidates) const {
    outCandidates.clear();
    if (latinWord.empty()) return false;

    std::shared_lock<std::shared_mutex> lock(binMutex_);
    // Check memory-mapped MARISA Trie for this dictionary's primary language
    if (matchesPrimaryLang(lang)) {
        if (marisaTrie_ && lookupBinary(latinWord, outCandidates)) {
            return true;
        }
    }

    const TrieNode *root = getRoot(stripLangSubtag(lang));
    if (!root) return false;

    const TrieNode *current = root;
    for (char c : latinWord) {
        char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto it = current->children.find(lc);
        if (it == current->children.end()) {
            return false;
        }
        current = it->second.get();
    }

    if (current->isEndOfWord && !current->candidates.empty()) {
        for (const auto &c : current->candidates) {
            if (!isDisallowedAsciiCandidate(c)) {
                outCandidates.push_back(c);
            }
        }
        return !outCandidates.empty();
    }
    return false;
}

bool DictionaryTrie::lookupScored(const std::string &lang,
                                  const std::string &latinWord,
                                  std::vector<DictScoredCandidate> &outCandidates) const {
    outCandidates.clear();
    if (latinWord.empty()) return false;

    std::shared_lock<std::shared_mutex> lock(binMutex_);
    if (matchesPrimaryLang(lang) && marisaTrie_) {
        std::vector<std::string> texts;
        std::vector<uint8_t> qfreqs;
        if (lookupBinary(latinWord, texts, &qfreqs)) {
            outCandidates.reserve(texts.size());
            for (size_t i = 0; i < texts.size(); ++i) {
                const double norm = (i < qfreqs.size())
                    ? (static_cast<double>(qfreqs[i]) / 255.0)
                    : (1.0 / (1.0 + 0.35 * static_cast<double>(i)));
                outCandidates.push_back({std::move(texts[i]), norm});
            }
            return !outCandidates.empty();
        }
    }

    const TrieNode *root = getRoot(stripLangSubtag(lang));
    if (!root) return false;
    const TrieNode *current = root;
    for (char c : latinWord) {
        char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto it = current->children.find(lc);
        if (it == current->children.end()) return false;
        current = it->second.get();
    }
    if (current->isEndOfWord && !current->candidates.empty()) {
        size_t rank = 0;
        for (const auto &c : current->candidates) {
            if (!isDisallowedAsciiCandidate(c)) {
                outCandidates.push_back({c, 1.0 / (1.0 + 0.35 * static_cast<double>(rank++))});
            }
        }
        return !outCandidates.empty();
    }
    return false;
}

static uint32_t countFallbackTrieKeys(const TrieNode *node) {
    if (!node) return 0;
    uint32_t total = node->isEndOfWord ? 1U : 0U;
    for (const auto &kv : node->children) {
        total += countFallbackTrieKeys(kv.second.get());
    }
    return total;
}

uint32_t DictionaryTrie::fallbackKeyCount(const std::string &lang) const {
    std::shared_lock<std::shared_mutex> lock(binMutex_);
    return countFallbackTrieKeys(getRoot(stripLangSubtag(lang)));
}

struct RankedPrediction {
    uint64_t frequency;
    std::string key;
    std::vector<std::string> candidates;
};

static void collectPredictions(const TrieNode *node,
                               const std::string &currentPrefix,
                               std::vector<RankedPrediction> &results) {
    if (!node) return;

    if (node->isEndOfWord && !node->candidates.empty()) {
        std::vector<std::string> filtered;
        filtered.reserve(node->candidates.size());
        for (const auto &c : node->candidates) {
            if (!isDisallowedAsciiCandidate(c)) {
                filtered.push_back(c);
            }
        }
        if (!filtered.empty()) {
            uint64_t freq = node->frequency > 0 ? static_cast<uint64_t>(node->frequency) : 0;
            results.push_back({freq, currentPrefix, std::move(filtered)});
        }
    }

    for (const auto &pair : node->children) {
        collectPredictions(pair.second.get(), currentPrefix + pair.first, results);
    }
}

std::vector<std::pair<std::string, std::vector<std::string>>> DictionaryTrie::predict(
    const std::string &lang,
    const std::string &prefix,
    size_t maxResults) const {
    std::vector<std::pair<std::string, std::vector<std::string>>> results;
    if (prefix.empty() || maxResults == 0) return results;

    std::string lowerPrefix = prefix;
    for (char &c : lowerPrefix) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    std::vector<RankedPrediction> ranked;
    std::unordered_set<std::string> seenKeys;

    std::shared_lock<std::shared_mutex> lock(binMutex_);
    if (matchesPrimaryLang(lang)) {
        if (marisaTrie_ && keyOffsets_ && candPool_) {
            const size_t scanLimit = maxResults >= 32 ? 512 : std::max<size_t>(maxResults * 16, 128);
            size_t scanned = 0;
            marisa::Agent agent;
            agent.set_query(lowerPrefix.data(), lowerPrefix.size());
            try {
                while (scanned < scanLimit && marisaTrie_->predictive_search(agent)) {
                    ++scanned;
                    std::size_t keyId = agent.key().id();
                    if (keyId >= binNumKeys_) continue;
                    std::string matchedKey(agent.key().ptr(), agent.key().length());
                    std::vector<std::string> cands;
                    uint32_t topFreq = 0;
                    decodeCandidatesAtId(static_cast<uint32_t>(keyId), cands, &topFreq);
                    if (!cands.empty() && seenKeys.insert(matchedKey).second) {
                        ranked.push_back({static_cast<uint64_t>(topFreq), std::move(matchedKey), std::move(cands)});
                    }
                }
            } catch (...) {}
        }
    }

    const TrieNode *root = getRoot(stripLangSubtag(lang));
    if (root) {
        const TrieNode *current = root;
        for (char lc : lowerPrefix) {
            auto it = current->children.find(lc);
            if (it == current->children.end()) {
                current = nullptr;
                break;
            }
            current = it->second.get();
        }
        if (current) {
            std::vector<RankedPrediction> fallbackRanked;
            collectPredictions(current, lowerPrefix, fallbackRanked);
            for (auto &item : fallbackRanked) {
                if (seenKeys.insert(item.key).second) {
                    ranked.push_back(std::move(item));
                }
            }
        }
    }

    std::stable_sort(ranked.begin(), ranked.end(), [](const RankedPrediction &a, const RankedPrediction &b) {
        if (a.frequency != b.frequency) return a.frequency > b.frequency;
        return a.key < b.key;
    });

    for (auto &item : ranked) {
        if (results.size() >= maxResults) break;
        results.emplace_back(std::move(item.key), std::move(item.candidates));
    }
    return results;
}

bool DictionaryTrie::hasFallbackEntries(const std::string &lang) const {
    std::shared_lock<std::shared_mutex> lock(binMutex_);
    const TrieNode *root = getRoot(stripLangSubtag(lang));
    return root != nullptr && !root->children.empty();
}

bool DictionaryTrie::loadFromFile(const std::string &filePath, const std::string &lang) {
    std::ifstream file(filePath);
    if (!file.is_open()) return false;

    std::unique_lock<std::shared_mutex> lock(binMutex_);
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') continue;

        std::stringstream ss(line);
        std::string latinWord;
        std::string candStr;
        int freq = 100;

        if (std::getline(ss, latinWord, '\t') && std::getline(ss, candStr, '\t')) {
            std::string freqStr;
            if (std::getline(ss, freqStr, '\t')) {
                try {
                    size_t parsedPos = 0;
                    long parsed = std::stol(freqStr, &parsedPos);
                    if (parsedPos == freqStr.size() && parsed >= 0 && parsed <= INT_MAX) {
                        freq = static_cast<int>(parsed);
                    }
                } catch (...) {
                    freq = 100;
                }
            }

            std::vector<std::string> candidates;
            std::stringstream candSS(candStr);
            std::string c;
            while (std::getline(candSS, c, ',')) {
                if (!c.empty() && !isDisallowedAsciiCandidate(c) &&
                    std::find(candidates.begin(), candidates.end(), c) == candidates.end()) {
                    candidates.push_back(c);
                }
            }

            if (!candidates.empty()) {
                insertLocked(lang, latinWord, candidates, freq);
            }
        }
    }
    return true;
}

} // namespace akshar
