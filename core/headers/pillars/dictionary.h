#ifndef CORE_DICTIONARY_H
#define CORE_DICTIONARY_H

#include <string>
#include <vector>
#include <memory>
#include <shared_mutex>
#include <unordered_map>
#include <cstdint>

namespace marisa {
class Trie;
}

namespace akshar {

constexpr uint32_t AKSHAR5_DELTA_BLOCK_SIZE = 64;
constexpr uint32_t AKSHAR5_MAX_WORD_ID = 0x00FFFFFFU;

#pragma pack(push, 1)
// Note: Header, AksharDeltaBlock64, key_freqs, and marisa::Trie use host
// little-endian layout; cand_pool stores (uint24 LE word_id, uint8 log_freq) per candidate.
struct AksharMarisaHeader {
    char magic[8];                // "AKSHAR5\0"
    uint32_t version;             // 5
    uint32_t num_keys;            // Unique Roman keys stored in MARISA trie
    uint32_t num_words;           // Unique native words (<= 0x00FFFFFF)
    uint32_t total_entries;       // Total (key, candidate) entries (capped at 10 per key)
    uint32_t marisa_size;         // Serialized marisa::Trie size in bytes
    uint32_t key_offsets_offset;  // 4-byte aligned AksharDeltaBlock64[] for (num_keys + 1) offsets
    uint32_t key_freqs_offset;    // 4-byte aligned uint32_t key_freqs[num_keys] (exact top-candidate freq per key)
    uint32_t cand_pool_offset;    // Offset to candidate lists (uint8 count + count * (uint24 LE word_id + uint8 qfreq))
    uint32_t cand_pool_size;      // Size of cand_pool in bytes
    uint32_t word_offsets_offset; // 4-byte aligned AksharDeltaBlock64[] for (num_words + 1) offsets
    uint32_t word_pool_offset;    // Offset to contiguous raw UTF-8 unique native words
    uint32_t word_pool_size;      // Size of word_pool in bytes
    uint8_t reserved[8];
};

struct AksharDeltaBlock64 {
    uint32_t base;
    uint16_t deltas[AKSHAR5_DELTA_BLOCK_SIZE];
};
#pragma pack(pop)

struct DictScoredCandidate {
    std::string text;
    double normFreq = 0.0; // [0.0, 1.0] quantized log-freq (AKSHAR5) or rank fallback
};

static_assert(sizeof(AksharMarisaHeader) == 64, "AksharMarisaHeader must be 64 bytes");
static_assert(sizeof(AksharDeltaBlock64) == 132, "AksharDeltaBlock64 must be 132 bytes");

struct TrieNode {
    std::unordered_map<char, std::unique_ptr<TrieNode>> children;
    bool isEndOfWord = false;
    std::vector<std::string> candidates;
    int frequency = 0;
};

/**
 * Pillar 2: In-memory fallback trie & zero-copy mmap AKSHAR5 MARISA Trie reader.
 * Supports O(L) exact lookups, per-candidate quantized log-frequency scoring,
 * and prefix prediction ranked by exact per-key top-candidate frequency.
 */
class DictionaryTrie {
public:
    explicit DictionaryTrie(bool autoLoad = true, std::string primaryLang = "hi");
    ~DictionaryTrie();

    /**
     * Load MARISA-backed binary dictionary file (e.g. hi.bin; legacy hindi_dict.bin also searched) using zero-copy mmap.
     * If binPath is empty, automatically searches standard paths for primaryLang_.
     */
    bool loadBinary(const std::string &binPath = "");

    /**
     * Load MARISA-backed binary dictionary file for an explicit language code (e.g. "hi", "mr", "ur").
     */
    bool loadBinaryForLang(const std::string &langCode, const std::string &binPath = "");

    /**
     * Candidate search paths for a language's MARISA binary dictionary.
     */
    static std::vector<std::string> candidateBinaryPaths(const std::string &langCode);

    /**
     * True if the MARISA Trie dictionary is loaded and active.
     */
    bool isBinaryLoaded() const {
        std::shared_lock<std::shared_mutex> lock(binMutex_);
        return marisaTrie_ != nullptr && keyOffsets_ != nullptr && wordPool_ != nullptr;
    }

    /**
     * Insert into dynamic fallback trie.
     */
    void insert(const std::string &lang,
                const std::string &latinWord,
                const std::vector<std::string> &candidates,
                int frequency = 100);

    /**
     * Exact dictionary lookup. Returns true if found and populates outCandidates.
     */
    bool lookup(const std::string &lang,
                const std::string &latinWord,
                std::vector<std::string> &outCandidates) const;

    /**
     * Exact dictionary lookup returning per-candidate normalized log-frequency [0.0, 1.0].
     */
    bool lookupScored(const std::string &lang,
                      const std::string &latinWord,
                      std::vector<DictScoredCandidate> &outCandidates) const;

    /**
     * Unique native word count in loaded AKSHAR5 binary dictionary (0 if not loaded).
     */
    uint32_t binaryWordCount() const {
        std::shared_lock<std::shared_mutex> lock(binMutex_);
        return marisaTrie_ ? binNumWords_ : 0;
    }

    /**
     * Number of fallback trie keys for lang (used when binary dict is absent).
     */
    uint32_t fallbackKeyCount(const std::string &lang) const;

    /**
     * Prefix prediction: find words starting with given Latin prefix.
     */
    std::vector<std::pair<std::string, std::vector<std::string>>> predict(
        const std::string &lang,
        const std::string &prefix,
        size_t maxResults = 5) const;

    /**
     * True if dynamic fallback entries have been loaded for lang.
     */
    bool hasFallbackEntries(const std::string &lang) const;

    /**
     * Load an external TSV lexicon file: "latin_word\tcandidate1,candidate2\tfreq"
     */
    bool loadFromFile(const std::string &filePath, const std::string &lang = "hi");

private:
    bool matchesPrimaryLang(const std::string &lang) const;
    std::string primaryLang_;
    // Dynamic In-Memory Fallback Trie
    std::unordered_map<std::string, std::unique_ptr<TrieNode>> roots_;

    TrieNode *getOrCreateRoot(const std::string &lang);
    const TrieNode *getRoot(const std::string &lang) const;
    void insertLocked(const std::string &lang,
                      const std::string &latinWord,
                      const std::vector<std::string> &candidates,
                      int frequency);

    // MARISA MMap Trie State (AKSHAR5)
    mutable std::shared_mutex binMutex_;
    void *mmapPtr_ = nullptr;
    size_t mmapLength_ = 0;
    std::unique_ptr<marisa::Trie> marisaTrie_;
    const AksharDeltaBlock64 *keyOffsets_ = nullptr;
    uint32_t keyOffsetBlockCount_ = 0;
    const uint32_t *keyFreqs_ = nullptr;
    const uint8_t *candPool_ = nullptr;
    uint32_t candPoolSize_ = 0;
    const AksharDeltaBlock64 *wordOffsets_ = nullptr;
    uint32_t wordOffsetBlockCount_ = 0;
    const uint8_t *wordPool_ = nullptr;
    uint32_t wordPoolSize_ = 0;
    uint32_t binNumKeys_ = 0;
    uint32_t binNumWords_ = 0;

    void unloadBinary();
    void decodeCandidatesAtId(uint32_t keyId,
                              std::vector<std::string> &outCandidates,
                              uint32_t *outTopFreq = nullptr,
                              std::vector<uint8_t> *outQFreqs = nullptr) const;
    bool lookupBinary(const std::string &latinWord,
                      std::vector<std::string> &outCandidates,
                      std::vector<uint8_t> *outQFreqs = nullptr) const;
};

} // namespace akshar

#endif // CORE_DICTIONARY_H
