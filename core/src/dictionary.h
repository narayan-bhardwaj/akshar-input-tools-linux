#ifndef CORE_DICTIONARY_H
#define CORE_DICTIONARY_H

#include <string>
#include <vector>
#include <memory>
#include <unordered_map>
#include <cstdint>

namespace marisa {
class Trie;
}

namespace akshar {

#pragma pack(push, 1)
struct AksharMarisaHeader {
    char magic[8];             // "AKSHAR2\0"
    uint32_t version;          // 2
    uint32_t num_keys;         // Unique Latin keys stored in MARISA trie
    uint32_t marisa_size;      // Serialized marisa::Trie size in bytes
    uint32_t offsets_offset;   // Byte offset to uint32_t offsets[num_keys + 1]
    uint32_t string_pool_size; // Candidate payload pool size in bytes
    uint32_t total_words;      // Total (key, candidate) word entries
    uint8_t reserved[32];
};
#pragma pack(pop)

struct TrieNode {
    std::unordered_map<char, std::unique_ptr<TrieNode>> children;
    bool isEndOfWord = false;
    std::vector<std::string> candidates;
    int frequency = 0;
};

/**
 * Pillar 2: High-Performance In-Memory & Memory-Mapped MARISA Trie Dictionary
 * Loads 2.4 Lakh word MARISA succinct trie with instant O(L) lookup and predictive prefix search.
 */
class DictionaryTrie {
public:
    DictionaryTrie();
    ~DictionaryTrie();

    /**
     * Load MARISA-backed binary dictionary file (e.g. hindi_dict.bin) using zero-copy mmap.
     * If binPath is empty, automatically searches standard paths.
     */
    bool loadBinary(const std::string &binPath = "");

    /**
     * True if the MARISA Trie dictionary is loaded and active.
     */
    bool isBinaryLoaded() const { return marisaTrie_ != nullptr && binOffsets_ != nullptr; }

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
     * Prefix prediction: find words starting with given Latin prefix.
     */
    std::vector<std::pair<std::string, std::vector<std::string>>> predict(
        const std::string &lang,
        const std::string &prefix,
        size_t maxResults = 5) const;

    /**
     * Number of entries in dictionary for a language.
     */
    size_t size(const std::string &lang) const;

    /**
     * Load default bundled lexicon for Hindi, Urdu, etc.
     */
    void loadDefaultLexicon();

    /**
     * Load an external TSV lexicon file: "latin_word\tcandidate1,candidate2\tfreq"
     */
    bool loadFromFile(const std::string &filePath, const std::string &lang = "hi");

private:
    // Dynamic In-Memory Fallback Trie
    std::unordered_map<std::string, std::unique_ptr<TrieNode>> roots_;

    TrieNode *getOrCreateRoot(const std::string &lang);
    const TrieNode *getRoot(const std::string &lang) const;

    // MARISA MMap Trie State
    void *mmapPtr_ = nullptr;
    size_t mmapLength_ = 0;
    std::unique_ptr<marisa::Trie> marisaTrie_;
    const uint32_t *binOffsets_ = nullptr;
    const uint8_t *binStringPool_ = nullptr;
    uint32_t binStringPoolSize_ = 0;
    uint32_t binNumKeys_ = 0;
    uint32_t binTotalWords_ = 0;

    void unloadBinary();
    void decodeCandidatesAtId(uint32_t keyId, std::vector<std::string> &outCandidates) const;
    bool lookupBinary(const std::string &latinWord, std::vector<std::string> &outCandidates) const;
};

} // namespace akshar

#endif // CORE_DICTIONARY_H
