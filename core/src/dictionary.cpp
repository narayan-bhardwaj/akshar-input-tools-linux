#include "dictionary.h"
#include "languages.h"
#include <marisa.h>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>
#include <cstdlib>

namespace akshar {

DictionaryTrie::DictionaryTrie() {
    mmapPtr_ = nullptr;
    mmapLength_ = 0;
    binOffsets_ = nullptr;
    binStringPool_ = nullptr;
    binStringPoolSize_ = 0;
    binNumKeys_ = 0;
    binTotalWords_ = 0;

    loadDefaultLexicon();
    loadBinary("");
}

DictionaryTrie::~DictionaryTrie() {
    unloadBinary();
}

void DictionaryTrie::unloadBinary() {
    marisaTrie_.reset();
    if (mmapPtr_ && mmapPtr_ != MAP_FAILED) {
        munmap(mmapPtr_, mmapLength_);
    }
    mmapPtr_ = nullptr;
    mmapLength_ = 0;
    binOffsets_ = nullptr;
    binStringPool_ = nullptr;
    binStringPoolSize_ = 0;
    binNumKeys_ = 0;
    binTotalWords_ = 0;
}

bool DictionaryTrie::loadBinary(const std::string &binPath) {
    std::string path = binPath;
    if (path.empty()) {
        const char *envPath = std::getenv("AKSHAR_DICT_PATH");
        if (envPath && access(envPath, R_OK) == 0) {
            path = envPath;
        } else {
            const char *home = std::getenv("HOME");
            std::vector<std::string> candidatePaths;
            if (home) {
                candidatePaths.push_back(std::string(home) + "/.local/share/akshar/hindi_dict.bin");
            }
            candidatePaths.push_back("/usr/local/share/akshar/hindi_dict.bin");
            candidatePaths.push_back("/usr/share/akshar/hindi_dict.bin");
            candidatePaths.push_back("build/data/hindi_dict.bin");
            candidatePaths.push_back("../build/data/hindi_dict.bin");
            candidatePaths.push_back("../../build/data/hindi_dict.bin");

            for (const auto &cp : candidatePaths) {
                if (access(cp.c_str(), R_OK) == 0) {
                    path = cp;
                    break;
                }
            }
        }
    }

    if (path.empty() || access(path.c_str(), R_OK) != 0) {
        return false;
    }

    unloadBinary();

    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return false;
    }

    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < static_cast<off_t>(sizeof(AksharMarisaHeader))) {
        close(fd);
        return false;
    }

    void *addr = mmap(nullptr, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);

    if (addr == MAP_FAILED || !addr) {
        return false;
    }

    const AksharMarisaHeader *hdr = reinterpret_cast<const AksharMarisaHeader *>(addr);
    if (std::memcmp(hdr->magic, "AKSHAR2\0", 8) != 0 || hdr->version != 2) {
        munmap(addr, st.st_size);
        return false;
    }

    size_t offsetsEnd = static_cast<size_t>(hdr->offsets_offset) +
                        static_cast<size_t>(hdr->num_keys + 1) * sizeof(uint32_t);
    size_t expectedMinSize = offsetsEnd + hdr->string_pool_size;
    if (hdr->offsets_offset < sizeof(AksharMarisaHeader) + hdr->marisa_size ||
        static_cast<size_t>(st.st_size) < expectedMinSize) {
        munmap(addr, st.st_size);
        return false;
    }

    auto trie = std::make_unique<marisa::Trie>();
    try {
        const uint8_t *base = reinterpret_cast<const uint8_t *>(addr);
        trie->map(base + sizeof(AksharMarisaHeader), hdr->marisa_size);
    } catch (...) {
        munmap(addr, st.st_size);
        return false;
    }

    const uint8_t *base = reinterpret_cast<const uint8_t *>(addr);
    mmapPtr_ = addr;
    mmapLength_ = st.st_size;
    marisaTrie_ = std::move(trie);
    binOffsets_ = reinterpret_cast<const uint32_t *>(base + hdr->offsets_offset);
    binStringPool_ = base + offsetsEnd;
    binStringPoolSize_ = hdr->string_pool_size;
    binNumKeys_ = hdr->num_keys;
    binTotalWords_ = hdr->total_words;

    return true;
}

void DictionaryTrie::decodeCandidatesAtId(uint32_t keyId, std::vector<std::string> &outCandidates) const {
    if (!binOffsets_ || !binStringPool_ || keyId >= binNumKeys_) {
        return;
    }

    uint32_t offset = binOffsets_[keyId];
    uint32_t endOffset = binOffsets_[keyId + 1];
    if (endOffset <= offset + 2 || endOffset > binStringPoolSize_) {
        return;
    }

    uint16_t candCount = 0;
    std::memcpy(&candCount, binStringPool_ + offset, 2);
    offset += 2;

    for (uint16_t i = 0; i < candCount && offset + 5 <= endOffset; ++i) {
        offset += 4; // skip uint32_t freq (candidates are pre-sorted)
        uint8_t strLen = binStringPool_[offset++];
        if (offset + strLen > endOffset) break;

        std::string word(reinterpret_cast<const char *>(binStringPool_ + offset), strLen);
        offset += strLen;

        if (!isDisallowedAsciiCandidate(word) &&
            std::find(outCandidates.begin(), outCandidates.end(), word) == outCandidates.end()) {
            outCandidates.push_back(word);
        }
    }
}

bool DictionaryTrie::lookupBinary(const std::string &latinWord, std::vector<std::string> &outCandidates) const {
    if (!marisaTrie_ || !binOffsets_ || binNumKeys_ == 0 || latinWord.empty()) {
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

    decodeCandidatesAtId(static_cast<uint32_t>(keyId), outCandidates);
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

void DictionaryTrie::insert(const std::string &lang,
                            const std::string &latinWord,
                            const std::vector<std::string> &candidates,
                            int frequency) {
    if (latinWord.empty() || candidates.empty()) return;

    TrieNode *current = getOrCreateRoot(lang);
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

bool DictionaryTrie::lookup(const std::string &lang,
                            const std::string &latinWord,
                            std::vector<std::string> &outCandidates) const {
    if (latinWord.empty()) return false;

    // 1. Check 2.4 Lakh word MARISA Trie for Hindi
    if ((lang == "hi" || lang == "hin") && marisaTrie_) {
        if (lookupBinary(latinWord, outCandidates)) {
            return true;
        }
    }

    const TrieNode *root = getRoot(lang);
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
        outCandidates.clear();
        for (const auto &c : current->candidates) {
            if (!isDisallowedAsciiCandidate(c)) {
                outCandidates.push_back(c);
            }
        }
        return !outCandidates.empty();
    }
    return false;
}

static void collectPredictions(const TrieNode *node,
                               const std::string &currentPrefix,
                               std::vector<std::pair<std::string, std::vector<std::string>>> &results,
                               size_t maxResults) {
    if (!node || results.size() >= maxResults) return;

    if (node->isEndOfWord && !node->candidates.empty()) {
        results.push_back({currentPrefix, node->candidates});
    }

    for (const auto &pair : node->children) {
        if (results.size() >= maxResults) break;
        collectPredictions(pair.second.get(), currentPrefix + pair.first, results, maxResults);
    }
}

std::vector<std::pair<std::string, std::vector<std::string>>> DictionaryTrie::predict(
    const std::string &lang,
    const std::string &prefix,
    size_t maxResults) const {
    std::vector<std::pair<std::string, std::vector<std::string>>> results;
    if (prefix.empty() || maxResults == 0) return results;

    if ((lang == "hi" || lang == "hin") && marisaTrie_ && binOffsets_) {
        std::string lowerPrefix = prefix;
        for (char &c : lowerPrefix) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        marisa::Agent agent;
        agent.set_query(lowerPrefix.data(), lowerPrefix.size());
        try {
            while (results.size() < maxResults && marisaTrie_->predictive_search(agent)) {
                std::string matchedKey(agent.key().ptr(), agent.key().length());
                std::vector<std::string> cands;
                decodeCandidatesAtId(static_cast<uint32_t>(agent.key().id()), cands);
                if (!cands.empty()) {
                    results.emplace_back(std::move(matchedKey), std::move(cands));
                }
            }
        } catch (...) {}
    }

    const TrieNode *root = getRoot(lang);
    if (!root || results.size() >= maxResults) return results;

    const TrieNode *current = root;
    for (char c : prefix) {
        char lc = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        auto it = current->children.find(lc);
        if (it == current->children.end()) {
            return results;
        }
        current = it->second.get();
    }

    collectPredictions(current, prefix, results, maxResults);
    return results;
}

static size_t countNodes(const TrieNode *node) {
    if (!node) return 0;
    size_t count = node->isEndOfWord ? 1 : 0;
    for (const auto &child : node->children) {
        count += countNodes(child.second.get());
    }
    return count;
}

size_t DictionaryTrie::size(const std::string &lang) const {
    size_t count = 0;
    if ((lang == "hi" || lang == "hin") && marisaTrie_) {
        count += binTotalWords_;
    }
    const TrieNode *root = getRoot(lang);
    count += countNodes(root);
    return count;
}

bool DictionaryTrie::loadFromFile(const std::string &filePath, const std::string &lang) {
    std::ifstream file(filePath);
    if (!file.is_open()) return false;

    std::string line;
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#') continue;

        std::stringstream ss(line);
        std::string latinWord;
        std::string candStr;
        int freq = 100;

        if (std::getline(ss, latinWord, '\t') && std::getline(ss, candStr, '\t')) {
            std::string freqStr;
            if (std::getline(ss, freqStr, '\t')) {
                try {
                    freq = std::stoi(freqStr);
                } catch (...) {
                    freq = 100;
                }
            }

            std::vector<std::string> candidates;
            std::stringstream candSS(candStr);
            std::string c;
            while (std::getline(candSS, c, ',')) {
                if (!c.empty()) candidates.push_back(c);
            }

            if (!candidates.empty()) {
                insert(lang, latinWord, candidates, freq);
            }
        }
    }
    return true;
}

void DictionaryTrie::loadDefaultLexicon() {
    // 1. Hindi Default Seeded Lexicon (611 high-frequency words)
    static const std::unordered_map<std::string, std::vector<std::string>> HINDI_LEXICON = {
        {"namaste", {"नमस्ते", "नमस्तें", "नामस्ते"}},
        {"namaskar", {"नमस्कार"}},
        {"namaskaram", {"नमस्कारम्", "नमस्कारम"}},
        {"pranam", {"प्रणाम", "प्रनाम"}},
        {"dhanyawad", {"धन्यवाद"}},
        {"dhanyavad", {"धन्यवाद"}},
        {"shukriya", {"शुक्रिया"}},
        {"alvida", {"अलविदा"}},
        {"kripya", {"कृपया"}},
        {"swagat", {"स्वागत"}},
        {"badhai", {"बधाई"}},
        {"badhaiyan", {"बधाइयाँ", "बधाइयां"}},
        {"mubarak", {"मुबारक"}},
        {"khudahafiz", {"ख़ुदा हाफ़िज़", "खुदा हाफिज"}},
        {"ram", {"राम"}},
        {"rama", {"राम", "रामा"}},
        {"radhe", {"राधे"}},
        {"krishna", {"कृष्ण", "कृष्णा"}},
        {"shiva", {"शिव", "शिवा"}},
        {"yoga", {"योग", "योगा"}},
        {"karma", {"कर्म", "कर्मा"}},
        {"dharma", {"धर्म", "धर्मा"}},
        {"ashoka", {"अशोक", "अशोका"}},
        {"arjuna", {"अर्जुन", "अर्जुना"}},
        {"ravana", {"रावण", "रावणा"}},
        {"veda", {"वेद", "वेदा"}},
        {"bharata", {"भारत", "भारता"}},
        {"shri", {"श्री"}},
        {"shree", {"श्री"}},
        {"jai", {"जय"}},
        {"vande", {"वन्दे", "वंदे"}},
        {"mataram", {"मातरम्", "मातरम"}},
        {"om", {"ॐ", "ओम", "ओम्", "ओं"}},
        {"aum", {"ॐ", "ओम्", "औम"}},
        {"o3m", {"ॐ"}},
        {"ohm", {"ॐ", "ओम"}},
        {"swastik", {"卐", "स्वस्तिक", "स्वास्तिक", "卍"}},
        {"swastika", {"卐", "स्वस्तिका", "स्वास्तिका", "स्वस्तिक", "卍"}},
        {"svastik", {"卐", "स्वस्तिक", "स्वास्तिक", "卍"}},
        {"svastika", {"卐", "स्वस्तिका", "स्वास्तिका", "स्वस्तिक", "卍"}},
        {"swasti", {"स्वस्ति"}},
        {"namah", {"नमः", "नमह"}},
        {"atah", {"अतः", "अतह"}},
        {"punah", {"पुनः", "पुनह"}},
        {"pratah", {"प्रातः", "प्रातह"}},
        {"swatah", {"स्वतः", "स्वतह"}},
        {"antatah", {"अंततः", "अन्ततः"}},
        {"falatah", {"फलतः"}},
        {"phalatah", {"फलतः"}},
        {"moolatah", {"मूलतः"}},
        {"visheshatah", {"विशेषतः"}},
        {"sadharanatah", {"साधारणतः"}},
        {"kramashah", {"क्रमशः"}},
        {"sambhavatah", {"संभवतः"}},
        {"mukhyatah", {"मुख्यतः"}},
        {"vastutah", {"वस्तुतः"}},
        {"duhkh", {"दुःख", "दुख"}},
        {"duhkha", {"दुःख", "दुख"}},
        {"dukh", {"दुख", "दुःख"}},
        {"antahkaran", {"अन्तःकरण", "अंतःकरण"}},
        {"shriman", {"श्रीमान्", "श्रीमान"}},
        {"shreeman", {"श्रीमान्", "श्रीमान"}},
        {"bhagwan", {"भगवान्", "भगवान"}},
        {"vidwan", {"विद्वान्", "विद्वान"}},
        {"mahan", {"महान्", "महान"}},
        {"sat", {"सत्", "सत"}},
        {"tat", {"तत्", "तत"}},
        {"chit", {"चित्", "चित"}},
        {"jagat", {"जगत्", "जगत"}},
        {"vidyut", {"विद्युत्", "विद्युत"}},
        {"swayam", {"स्वयं", "स्वयम्", "स्वयम"}},
        {"evam", {"एवं", "एवम्"}},
        {"aham", {"अहम्", "अहम", "अहं"}},
        {"satyam", {"सत्यं", "सत्यम्", "सत्यम"}},
        {"shivam", {"शिवं", "शिवम", "शिवम्"}},
        {"sundaram", {"सुन्दरम्", "सुंदरम", "सुन्दरम"}},
        {"halant", {"हलन्त", "हलंत", "्"}},
        {"viram", {"विराम", "।", "्"}},
        {"purnaviram", {"।"}},
        {"shunya", {"शून्य", "०"}},
        {"zero", {"०", "ज़ीरो", "जीरो"}},
        {"ek", {"एक", "१"}},
        {"do", {"दो", "२"}},
        {"teen", {"तीन", "३"}},
        {"char", {"चार", "४"}},
        {"paanch", {"पाँच", "पांच", "५"}},
        {"panch", {"पांच", "पाँच", "५"}},
        {"chhah", {"छह", "६"}},
        {"chhe", {"छह", "६"}},
        {"saat", {"सात", "७"}},
        {"aath", {"आठ", "८"}},
        {"nau", {"नौ", "९"}},
        {"das", {"दस", "१०"}},
        {"gyarah", {"ग्यारह", "११"}},
        {"baarah", {"बारह", "१२"}},
        {"terah", {"तेरह", "१३"}},
        {"chaudah", {"चौदह", "१४"}},
        {"pandrah", {"पंद्रह", "१५"}},
        {"solah", {"सोलह", "१६"}},
        {"satrah", {"सत्रह", "१७"}},
        {"athaarah", {"अठारह", "१८"}},
        {"unnis", {"उन्नीस", "१९"}},
        {"bees", {"बीस", "२०"}},
        {"sau", {"सौ", "१००"}},
        {"hazaar", {"हज़ार", "हजार", "१०००"}},
        {"hazar", {"हज़ार", "हजार", "१०००"}},
        {"lakh", {"लाख", "१०००००"}},
        {"crore", {"करोड़", "करोड"}},
        {"main", {"मैं", "मेन"}},
        {"mai", {"मैं", "मई"}},
        {"hum", {"हम"}},
        {"ham", {"हम"}},
        {"humein", {"हमें"}},
        {"humko", {"हमको"}},
        {"hamko", {"हमको"}},
        {"tum", {"तुम"}},
        {"tumhein", {"तुम्हें", "तुम्हे"}},
        {"tumhe", {"तुम्हें", "तुम्हे"}},
        {"tumko", {"तुमको"}},
        {"aap", {"आप"}},
        {"aapko", {"आपको"}},
        {"aapka", {"आपका"}},
        {"aapki", {"आपकी"}},
        {"aapke", {"आपके"}},
        {"mera", {"मेरा"}},
        {"meri", {"मेरी"}},
        {"mere", {"मेरे"}},
        {"tera", {"तेरा"}},
        {"teri", {"तेरी"}},
        {"tere", {"तेरे"}},
        {"hamara", {"हमारा"}},
        {"hamari", {"हमारी"}},
        {"hamare", {"हमारे"}},
        {"tumhara", {"तुम्हारा"}},
        {"tumhari", {"तुम्हारी"}},
        {"tumhare", {"तुम्हारे"}},
        {"apna", {"अपना"}},
        {"apni", {"अपनी"}},
        {"apne", {"अपने"}},
        {"yeh", {"यह", "ये"}},
        {"ye", {"ये", "यह"}},
        {"woh", {"वह", "वो"}},
        {"wo", {"वो", "वह"}},
        {"iska", {"इसका"}},
        {"iski", {"इसकी"}},
        {"iske", {"इसके"}},
        {"uska", {"उसका"}},
        {"uski", {"उसकी"}},
        {"uske", {"उसके"}},
        {"inka", {"इनका"}},
        {"inki", {"इनकी"}},
        {"inke", {"इनके"}},
        {"unka", {"उनका"}},
        {"unki", {"उनकी"}},
        {"unke", {"उनके"}},
        {"isne", {"इसने"}},
        {"usne", {"उसने"}},
        {"inhone", {"इन्होंने"}},
        {"unhone", {"उन्होंने"}},
        {"kisne", {"किसने"}},
        {"kinhone", {"जिन्होंने"}},
        {"kya", {"क्या"}},
        {"kyun", {"क्यों"}},
        {"kyon", {"क्यों"}},
        {"kaise", {"कैसे"}},
        {"kaisa", {"कैसा"}},
        {"kaisi", {"कैसी"}},
        {"kaun", {"कौन"}},
        {"koi", {"कोई"}},
        {"kuch", {"कुछ"}},
        {"kaha", {"कहा", "कहाँ"}},
        {"kahan", {"कहाँ", "कहां"}},
        {"kidhar", {"किधर"}},
        {"idhar", {"इधर"}},
        {"udhar", {"उधर"}},
        {"jahan", {"जहाँ", "जहां"}},
        {"jidhar", {"जिधर"}},
        {"kab", {"कब"}},
        {"jab", {"जब"}},
        {"tab", {"तब"}},
        {"ab", {"अब"}},
        {"sab", {"सब"}},
        {"sabhi", {"सभी"}},
        {"hai", {"है", "हैं"}},
        {"hain", {"हैं", "है"}},
        {"ho", {"हो"}},
        {"hoon", {"हूँ", "हूं"}},
        {"hun", {"हूँ", "हूं"}},
        {"tha", {"था"}},
        {"thi", {"थी"}},
        {"the", {"थे"}},
        {"hoga", {"होगा"}},
        {"hogi", {"होगी"}},
        {"hoge", {"होगे", "होंगे"}},
        {"honge", {"होंगे", "होगे"}},
        {"hona", {"होना"}},
        {"hue", {"हुए"}},
        {"hui", {"हुई"}},
        {"hua", {"हुआ"}},
        {"hota", {"होता"}},
        {"hoti", {"होती"}},
        {"hote", {"होते"}},
        {"karna", {"करना"}},
        {"karta", {"करता"}},
        {"karti", {"करती"}},
        {"karte", {"करते"}},
        {"kiya", {"किया"}},
        {"kiye", {"किए", "कीये"}},
        {"ki", {"की", "कि"}},
        {"kar", {"कर"}},
        {"karo", {"करो"}},
        {"kro", {"करो"}},
        {"karein", {"करें", "करे"}},
        {"raha", {"रहा"}},
        {"rha", {"रहा"}},
        {"rahi", {"रही"}},
        {"rhi", {"रही"}},
        {"rahe", {"रहे"}},
        {"rhe", {"रहे"}},
        {"gaya", {"गया"}},
        {"gya", {"गया"}},
        {"gayi", {"गयी", "गई"}},
        {"gyi", {"गयी", "गई"}},
        {"gaye", {"गये", "गए"}},
        {"gye", {"गये", "गए"}},
        {"jaana", {"जाना"}},
        {"jao", {"जाओ"}},
        {"jaate", {"जाते"}},
        {"jaati", {"जाती"}},
        {"jaata", {"जाता"}},
        {"aana", {"आना"}},
        {"aao", {"आओ"}},
        {"aaya", {"आया"}},
        {"aayi", {"आयी", "आई"}},
        {"aaye", {"आये", "आए"}},
        {"aata", {"आता"}},
        {"aati", {"आती"}},
        {"aate", {"आते"}},
        {"lena", {"लेना"}},
        {"lo", {"लो"}},
        {"liya", {"लिया"}},
        {"liye", {"लिये", "लिए"}},
        {"leti", {"लेती"}},
        {"leta", {"लेता"}},
        {"lete", {"लेते"}},
        {"dena", {"देना"}},
        {"do", {"दो"}},
        {"diya", {"दिया"}},
        {"diye", {"दिये", "दिए"}},
        {"deta", {"देता"}},
        {"deti", {"देती"}},
        {"dete", {"देते"}},
        {"bolna", {"बोलना"}},
        {"bolo", {"बोलो"}},
        {"bola", {"बोला"}},
        {"boli", {"बोली"}},
        {"bole", {"बोले"}},
        {"kehna", {"कहना"}},
        {"kaho", {"कहो"}},
        {"kahi", {"कही"}},
        {"kahe", {"कहे"}},
        {"sunna", {"सुनना"}},
        {"suno", {"सुनों", "सुनो"}},
        {"suna", {"सुना"}},
        {"dekhna", {"देखना"}},
        {"dekho", {"देखो"}},
        {"dekha", {"देखा"}},
        {"dekhi", {"देखी"}},
        {"dekhe", {"देखे"}},
        {"sochna", {"सोचना"}},
        {"socho", {"सोचो"}},
        {"socha", {"सोचा"}},
        {"samajhna", {"समझना"}},
        {"smjh", {"समझ"}},
        {"samjho", {"समझो"}},
        {"smjho", {"समझो"}},
        {"samjha", {"समझा"}},
        {"smjha", {"समझा"}},
        {"samjhe", {"समझे"}},
        {"smjhe", {"समझे"}},
        {"pata", {"पता"}},
        {"pta", {"पता"}},
        {"chahiye", {"चाहिए", "चाहिये"}},
        {"chahie", {"चाहिए"}},
        {"sakta", {"सकता"}},
        {"sakti", {"सकती"}},
        {"sakte", {"सकते"}},
        {"milna", {"मिलना"}},
        {"milo", {"मिलो"}},
        {"mila", {"मिला"}},
        {"mili", {"मिली"}},
        {"mile", {"मिले"}},
        {"paana", {"पाना"}},
        {"pao", {"पाओ"}},
        {"paaya", {"पाया"}},
        {"chhodna", {"छोड़ना"}},
        {"chhorna", {"छोड़ना"}},
        {"rakhna", {"रखना"}},
        {"rakho", {"रखो"}},
        {"rakha", {"रखा"}},
        {"batana", {"बताना"}},
        {"batao", {"बताओ"}},
        {"btao", {"बताओ"}},
        {"bataya", {"बताया"}},
        {"lagna", {"लगना"}},
        {"laga", {"लगा"}},
        {"lga", {"लगा"}},
        {"lagi", {"लगी"}},
        {"lgi", {"लगी"}},
        {"lage", {"लगे"}},
        {"lge", {"लगे"}},
        {"chalta", {"चलता"}},
        {"chalti", {"चलती"}},
        {"chalte", {"चलते"}},
        {"chalna", {"चलना"}},
        {"chalo", {"चलो"}},
        {"chlo", {"चलो"}},
        {"chal", {"चल"}},
        {"rukna", {"रुकना"}},
        {"ruko", {"रुको"}},
        {"ruka", {"रुका"}},
        {"padhna", {"पढ़ना"}},
        {"padho", {"पढ़ो"}},
        {"padha", {"पढ़ा"}},
        {"padhe", {"पढ़े"}},
        {"likhna", {"लिखना"}},
        {"likho", {"लिखो"}},
        {"likha", {"लिखा"}},
        {"likhe", {"लिखे"}},
        {"khana", {"खाना"}},
        {"khao", {"खाओ"}},
        {"khaya", {"खाया"}},
        {"peena", {"पीना"}},
        {"peeo", {"पीओ"}},
        {"peeya", {"पीया"}},
        {"sona", {"सोना"}},
        {"so", {"सो"}},
        {"soya", {"सोया"}},
        {"uthna", {"उठना"}},
        {"utho", {"उठो"}},
        {"utha", {"उठा"}},
        {"baithna", {"बैठना"}},
        {"baitho", {"बैठो"}},
        {"baitha", {"बैठा"}},
        {"aur", {"और"}},
        {"tatha", {"तथा"}},
        {"lekin", {"लेकिन"}},
        {"magar", {"मगर"}},
        {"kintu", {"किन्तु", "किंतु"}},
        {"parantu", {"परन्तु", "परंतु"}},
        {"par", {"पर"}},
        {"pe", {"पे", "पर"}},
        {"se", {"से"}},
        {"me", {"में", "मे"}},
        {"mein", {"में"}},
        {"ko", {"को"}},
        {"ka", {"का"}},
        {"bhi", {"भी"}},
        {"to", {"तो"}},
        {"toh", {"तो"}},
        {"tak", {"तक"}},
        {"bina", {"बिना"}},
        {"saath", {"साथ"}},
        {"baad", {"बाद"}},
        {"pehle", {"पहले"}},
        {"aage", {"आगे"}},
        {"piche", {"पीछे"}},
        {"upar", {"ऊपर"}},
        {"niche", {"नीचे"}},
        {"andar", {"अंदर"}},
        {"bahar", {"बाहर"}},
        {"beech", {"बीच"}},
        {"kyunki", {"क्योंकि"}},
        {"chunki", {"चूंकि", "चूँकि"}},
        {"isliye", {"इसलिए", "इसलिये"}},
        {"taki", {"ताकि", "ताकी"}},
        {"ya", {"या"}},
        {"athva", {"अथवा"}},
        {"nahi", {"नहीं", "नहि"}},
        {"nahin", {"नहीं"}},
        {"na", {"ना", "न"}},
        {"mat", {"मत"}},
        {"haan", {"हाँ", "हां"}},
        {"ha", {"हाँ", "हा"}},
        {"sirf", {"सिर्फ", "सिर्फ़"}},
        {"keval", {"केवल"}},
        {"lagbhag", {"लगभग"}},
        {"shayad", {"शायद"}},
        {"achha", {"अच्छा"}},
        {"accha", {"अच्छा"}},
        {"achhi", {"अच्छी"}},
        {"acchi", {"अच्छी"}},
        {"achhe", {"अच्छे"}},
        {"acche", {"अच्छे"}},
        {"bahut", {"बहुत"}},
        {"bohot", {"बहुत", "बोहोत"}},
        {"zyada", {"ज़्यादा", "ज्यादा"}},
        {"jyada", {"ज्यादा", "ज़्यादा"}},
        {"kam", {"कम"}},
        {"thoda", {"थोड़ा"}},
        {"thodi", {"थोड़ी"}},
        {"thode", {"थोड़े"}},
        {"sahi", {"सही"}},
        {"galat", {"गलत", "ग़लत"}},
        {"zaruri", {"ज़रूरी", "जरूरी"}},
        {"jaruri", {"जरूरी", "ज़रूरी"}},
        {"asli", {"असली"}},
        {"nakli", {"नकली"}},
        {"naya", {"नया"}},
        {"nayi", {"नयी", "नई"}},
        {"naye", {"नये", "नए"}},
        {"purana", {"पुराना"}},
        {"purani", {"पुरानी"}},
        {"purane", {"पुराने"}},
        {"bada", {"बड़ा", "बडा"}},
        {"badi", {"बड़ी", "बडी"}},
        {"bade", {"बड़े", "बडे"}},
        {"chota", {"छोटा"}},
        {"choti", {"छोटी"}},
        {"chote", {"छोटे"}},
        {"saaf", {"साफ़", "साफ"}},
        {"ganda", {"गंदा"}},
        {"sundar", {"सुंदर", "सुन्दर"}},
        {"theek", {"ठीक"}},
        {"thik", {"ठीक"}},
        {"seedha", {"सीधा"}},
        {"sidha", {"सीधा"}},
        {"ulta", {"उल्टा"}},
        {"meetha", {"मीठा"}},
        {"mitha", {"मीठा"}},
        {"kadwa", {"कड़वा"}},
        {"tez", {"तेज़", "तेज"}},
        {"dhire", {"धीरे"}},
        {"jaldi", {"जल्दी"}},
        {"hamesha", {"हमेशा"}},
        {"kabhi", {"कभी"}},
        {"roj", {"रोज़", "रोज"}},
        {"aaj", {"आज"}},
        {"kal", {"कल"}},
        {"parso", {"परसों", "परसो"}},
        {"subah", {"सुबह"}},
        {"shaam", {"शाम"}},
        {"dopahar", {"दोपहर"}},
        {"raat", {"रात"}},
        {"aasan", {"आसान"}},
        {"mushkil", {"मुश्किल"}},
        {"kareeb", {"करीब"}},
        {"door", {"दूर"}},
        {"khush", {"खुश"}},
        {"udaas", {"उदास"}},
        {"chup", {"चुप"}},
        {"pagal", {"पागल"}},
        {"halka", {"हल्का"}},
        {"bhaari", {"भारी"}},
        {"ghar", {"घर"}},
        {"kamra", {"कमरा"}},
        {"makaan", {"मकान"}},
        {"desh", {"देश"}},
        {"videsh", {"विदेश"}},
        {"bharat", {"भारत", "भरत"}},
        {"hindustan", {"हिन्दुस्तान", "हिंदुस्तान"}},
        {"india", {"इंडिया"}},
        {"shehar", {"शहर"}},
        {"shahar", {"शहर"}},
        {"gaon", {"गाँव", "गांव"}},
        {"gaav", {"गाँव", "गांव"}},
        {"sadak", {"सड़क"}},
        {"rasta", {"रास्ता"}},
        {"dost", {"दोस्त"}},
        {"mitra", {"मित्र"}},
        {"yaar", {"यार"}},
        {"bhai", {"भाई"}},
        {"behen", {"बहन"}},
        {"bahen", {"बहन"}},
        {"maa", {"माँ", "मां"}},
        {"mata", {"माता"}},
        {"pita", {"पिता"}},
        {"baap", {"बाप"}},
        {"papa", {"पापा"}},
        {"beta", {"बेटा"}},
        {"beti", {"बेटी"}},
        {"bachha", {"बच्चा"}},
        {"baccha", {"बच्चा"}},
        {"bachhe", {"बच्चे"}},
        {"bacche", {"बच्चे"}},
        {"pati", {"पति"}},
        {"patni", {"पत्नी"}},
        {"log", {"लोग"}},
        {"duniya", {"दुनिया"}},
        {"zindagi", {"ज़िंदगी", "जिंदगी"}},
        {"waqt", {"वक़्त", "वक्त"}},
        {"samay", {"समय"}},
        {"din", {"दिन"}},
        {"saal", {"साल"}},
        {"mahina", {"महीना"}},
        {"bhojan", {"भोजन"}},
        {"pani", {"पानी"}},
        {"jal", {"जल"}},
        {"chai", {"चाय"}},
        {"coffee", {"कॉफ़ी", "कॉफी"}},
        {"doodh", {"दूध"}},
        {"roti", {"रोटी"}},
        {"chawal", {"चावल"}},
        {"sabzi", {"सब्ज़ी", "सब्जी"}},
        {"dal", {"दाल"}},
        {"fal", {"फल"}},
        {"kitab", {"किताब"}},
        {"pustak", {"पुस्तक"}},
        {"kalam", {"कलम"}},
        {"kagaz", {"कागज़", "कागज"}},
        {"paisa", {"पैसा"}},
        {"rupaye", {"रुपये"}},
        {"kaam", {"काम"}},
        {"naam", {"नाम"}},
        {"dil", {"दिल"}},
        {"man", {"मन"}},
        {"pyar", {"प्यार", "प्यारा"}},
        {"prem", {"प्रेम"}},
        {"shanti", {"शांति", "शान्ति"}},
        {"sukoon", {"सुकून"}},
        {"khushi", {"ख़ुशी", "खुशी"}},
        {"dard", {"दर्द"}},
        {"aankh", {"आँख", "आंख"}},
        {"haath", {"हाथ"}},
        {"pair", {"पैर"}},
        {"sar", {"सर", "सिर"}},
        {"sir", {"सिर", "सर"}},
        {"chehra", {"चेहरा"}},
        {"kan", {"कान"}},
        {"naak", {"नाक"}},
        {"school", {"स्कूल"}},
        {"college", {"कॉलेज"}},
        {"vidyalaya", {"विद्यालय"}},
        {"gaadi", {"गाड़ी"}},
        {"gadi", {"गाड़ी"}},
        {"train", {"ट्रेन"}},
        {"bus", {"बस"}},
        {"cycle", {"साइकिल"}},
        {"motar", {"मोटर"}},
        {"office", {"ऑफ़िस", "ऑफिस"}},
        {"dukan", {"दुकान"}},
        {"bazar", {"बाज़ार", "बाजार"}},
        {"mandir", {"मंदिर", "मन्दिर"}},
        {"masjid", {"मस्जिद"}},
        {"gurudwara", {"गुरुद्वारा"}},
        {"church", {"चर्च"}},
        {"ishwar", {"ईश्वर"}},
        {"allah", {"अल्लाह"}},
        {"khuda", {"ख़ुदा", "खुदा"}},
        {"prakriti", {"प्रकृति"}},
        {"hawa", {"हवा"}},
        {"aag", {"आग"}},
        {"mitti", {"मिट्टी"}},
        {"aakash", {"आकाश"}},
        {"suraj", {"सूरज"}},
        {"chanda", {"चंदा"}},
        {"chand", {"चाँद", "चांद"}},
        {"tare", {"तारे"}},
        {"doctor", {"डॉक्टर"}},
        {"tamatar", {"टमाटर"}},
        {"topi", {"टोपी"}},
        {"ladka", {"लड़का"}},
        {"ladki", {"लड़की"}},
        {"ped", {"पेड़"}},
        {"ghazal", {"ग़ज़ल", "गजल"}},
        {"khas", {"ख़ास", "खास"}},
        {"khabar", {"ख़बर", "खबर"}},
        {"narayan", {"नारायण", "नारायन"}},
        {"naaraayan", {"नारायण"}},
        {"kulsrehstha", {"कुलश्रेष्ठ", "कुलश्रेष्ठा"}},
        {"kulshreshtha", {"कुलश्रेष्ठ", "कुलश्रेष्ठा"}},
        {"kulsreshtha", {"कुलश्रेष्ठ", "कुलश्रेष्ठा"}},
        {"shreshtha", {"श्रेष्ठ", "श्रेष्ठा"}},
        {"srehstha", {"श्रेष्ठ", "श्रेष्ठा"}},
        {"sreshtha", {"श्रेष्ठ", "श्रेष्ठा"}},
        {"shrestha", {"श्रेष्ठ", "श्रेष्ठा"}},
        {"jyeshtha", {"ज्येष्ठ", "ज्येष्ठा"}},
        {"varishtha", {"वरिष्ठ", "वरिष्ठा"}},
        {"pratishtha", {"प्रतिष्ठा"}},
        {"anushthan", {"अनुष्ठान"}},
        {"drishti", {"दृष्टि"}},
        {"kashta", {"कष्ट"}},
        {"kasht", {"कष्ट"}}
    };

    for (const auto &entry : HINDI_LEXICON) {
        insert("hi", entry.first, entry.second, 100);
    }

    // 2. Urdu Default Seeded Lexicon (51 high-frequency words)
    static const std::unordered_map<std::string, std::vector<std::string>> URDU_LEXICON = {
        {"shukriya", {"شکریہ"}},
        {"aap", {"آپ"}},
        {"hain", {"ہیں"}},
        {"hai", {"ہے"}},
        {"hum", {"ہم"}},
        {"tum", {"تم"}},
        {"mera", {"میرا"}},
        {"meri", {"میری"}},
        {"mere", {"میرے"}},
        {"khuda", {"خدا"}},
        {"hafiz", {"حافظ"}},
        {"alvida", {"الوداع"}},
        {"zindagi", {"زندگی"}},
        {"duniya", {"دنیا"}},
        {"dil", {"دل"}},
        {"ishq", {"عشق"}},
        {"pyar", {"پیار"}},
        {"mohabbat", {"محبت"}},
        {"kitab", {"کتاب"}},
        {"dost", {"دوست"}},
        {"bhai", {"بھائی"}},
        {"salam", {"سلام"}},
        {"walekum", {"وعلیکم"}},
        {"shab", {"شب"}},
        {"khair", {"خیر"}},
        {"inshallah", {"انشاءاللہ"}},
        {"mashallah", {"ماشاءاللہ"}},
        {"subah", {"صبح"}},
        {"shaam", {"شام"}},
        {"waqt", {"وقت"}},
        {"chahiye", {"چاہیے"}},
        {"karna", {"کرنا"}},
        {"karo", {"کرو"}},
        {"bohot", {"بہت"}},
        {"bahut", {"بہت"}},
        {"accha", {"اچھا"}},
        {"achha", {"اچھا"}},
        {"theek", {"ٹھیک"}},
        {"thik", {"ٹھیک"}},
        {"sahi", {"صحیح"}},
        {"galat", {"غلط"}},
        {"aur", {"اور"}},
        {"lekin", {"لیکن"}},
        {"magar", {"مگر"}},
        {"kya", {"کیا"}},
        {"kyun", {"کیوں"}},
        {"kaise", {"کیسے"}},
        {"kahan", {"کہاں"}},
        {"kab", {"کب"}},
        {"namaste", {"نمستے"}}
    };

    for (const auto &entry : URDU_LEXICON) {
        insert("ur", entry.first, entry.second, 100);
    }
}

} // namespace akshar
