/**
 * Akshar MARISA Trie Compiler (AKSHAR5)
 * Compiles packed phonetic key/candidate records into a deduplicated, zero-copy AKSHAR5 binary dictionary:
 *  - 64-byte header ("AKSHAR5\0", version 5)
 *  - Serialized marisa::Trie (Roman keys)
 *  - 64-key block-delta key_offsets
 *  - Per-key exact top-candidate uint32_t key_freqs[]
 *  - Deduplicated cand_pool (uint8 count + count * (uint24 LE word_id + uint8 log_freq))
 *  - 64-entry block-delta word_offsets
 *  - Contiguous raw UTF-8 word_pool (zero-copy mmap std::string_view slicing)
 */

#include <marisa.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

static constexpr uint32_t AKSHAR5_DELTA_BLOCK_SIZE = 64;
static constexpr uint32_t AKSHAR5_MAX_WORD_ID = 0x00FFFFFFU;

static uint8_t quantizeLogFreq(uint32_t freq) {
    if (freq == 0) return 0;
    constexpr double kMaxLog = 13.815511557963774; // std::log1p(1000000.0)
    const double capped = std::min<double>(static_cast<double>(freq), 1000000.0);
    const long q = std::lround(255.0 * (std::log1p(capped) / kMaxLog));
    return static_cast<uint8_t>(std::clamp<long>(q, 1L, 255L));
}

#pragma pack(push, 1)
struct AksharMarisaHeader {
    char magic[8];                // "AKSHAR5\0"
    uint32_t version;             // 5
    uint32_t num_keys;
    uint32_t num_words;
    uint32_t total_entries;
    uint32_t marisa_size;
    uint32_t key_offsets_offset;
    uint32_t key_freqs_offset;
    uint32_t cand_pool_offset;
    uint32_t cand_pool_size;
    uint32_t word_offsets_offset;
    uint32_t word_pool_offset;
    uint32_t word_pool_size;
    uint8_t reserved[8];
};

struct AksharDeltaBlock64 {
    uint32_t base;
    uint16_t deltas[AKSHAR5_DELTA_BLOCK_SIZE];
};
#pragma pack(pop)

static_assert(sizeof(AksharMarisaHeader) == 64, "AksharMarisaHeader must be 64 bytes");
static_assert(sizeof(AksharDeltaBlock64) == 132, "AksharDeltaBlock64 must be 132 bytes");

struct KeyRecord {
    std::string key;
    uint32_t max_freq = 0;
    std::vector<std::pair<std::string, uint32_t>> candidates;
};

struct TempFileGuard {
    std::string path;
    ~TempFileGuard() {
        if (!path.empty()) {
            std::remove(path.c_str());
        }
    }
};

static size_t align4(size_t value) {
    return (value + 3U) & ~size_t(3U);
}

static bool encodeDeltaBlocks64(const std::vector<uint32_t> &offsets,
                                 std::vector<AksharDeltaBlock64> &outBlocks) {
    outBlocks.clear();
    if (offsets.empty()) return true;
    const size_t blockCount = (offsets.size() + AKSHAR5_DELTA_BLOCK_SIZE - 1) / AKSHAR5_DELTA_BLOCK_SIZE;
    outBlocks.resize(blockCount);
    for (size_t b = 0; b < blockCount; ++b) {
        const size_t startIdx = b * AKSHAR5_DELTA_BLOCK_SIZE;
        const uint32_t base = offsets[startIdx];
        AksharDeltaBlock64 &blk = outBlocks[b];
        blk.base = base;
        std::memset(blk.deltas, 0, sizeof(blk.deltas));
        for (size_t j = 0; j < AKSHAR5_DELTA_BLOCK_SIZE; ++j) {
            const size_t idx = startIdx + j;
            if (idx >= offsets.size()) break;
            if (offsets[idx] < base) return false;
            const uint32_t delta = offsets[idx] - base;
            if (delta > std::numeric_limits<uint16_t>::max()) {
                std::cerr << "Error: Delta offset exceeds uint16_t max (" << delta << ") at index " << idx << "\n";
                return false;
            }
            blk.deltas[j] = static_cast<uint16_t>(delta);
        }
    }
    return true;
}

static void writePadding(std::ofstream &outFile, size_t &currentPos, size_t targetPos) {
    if (targetPos > currentPos) {
        std::vector<uint8_t> pad(targetPos - currentPos, 0);
        outFile.write(reinterpret_cast<const char *>(pad.data()), static_cast<std::streamsize>(pad.size()));
        currentPos = targetPos;
    }
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::cerr << "Usage: " << argv[0] << " <input_packed.tsv> <output_dict.bin>\n";
        return 1;
    }

    const std::string inputPath = argv[1];
    const std::string outputPath = argv[2];

    std::ifstream inFile(inputPath);
    if (!inFile.is_open()) {
        std::cerr << "Failed to open input file: " << inputPath << "\n";
        return 1;
    }

    std::vector<KeyRecord> records;
    std::unordered_map<std::string, size_t> keyToIndex;
    uint64_t totalEntries = 0;
    std::string line;

    while (std::getline(inFile, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) continue;
        size_t tab1 = line.find('\t');
        if (tab1 == std::string::npos) continue;

        KeyRecord rec;
        rec.key = line.substr(0, tab1);
        std::string payload = line.substr(tab1 + 1);
        if (rec.key.empty() || rec.key.find('\0') != std::string::npos || payload.empty()) continue;

        size_t start = 0;
        while (start < payload.size()) {
            size_t end = payload.find('\x1e', start);
            std::string entry = (end == std::string::npos) ? payload.substr(start) : payload.substr(start, end - start);
            size_t sep = entry.find('\x1f');
            if (sep != std::string::npos) {
                std::string word = entry.substr(0, sep);
                std::string freqStr = entry.substr(sep + 1);
                uint32_t freq = 100;
                if (!freqStr.empty() && freqStr[0] == '-') {
                    freq = 0;
                } else if (!freqStr.empty() &&
                           std::all_of(freqStr.begin(), freqStr.end(),
                                       [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
                    try {
                        size_t parsedPos = 0;
                        unsigned long long parsed = std::stoull(freqStr, &parsedPos);
                        if (parsedPos == freqStr.size()) {
                            freq = parsed > std::numeric_limits<uint32_t>::max()
                                       ? std::numeric_limits<uint32_t>::max()
                                       : static_cast<uint32_t>(parsed);
                        }
                    } catch (...) {}
                }
                if (!word.empty() && word.find('\0') == std::string::npos) {
                    rec.candidates.emplace_back(std::move(word), freq);
                    if (freq > rec.max_freq) rec.max_freq = freq;
                }
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }

        if (!rec.candidates.empty()) {
            auto dedupAndSort = [](std::vector<std::pair<std::string, uint32_t>> &cands) {
                std::unordered_map<std::string, uint32_t> best;
                best.reserve(cands.size());
                for (const auto &p : cands) {
                    auto bit = best.find(p.first);
                    if (bit == best.end() || p.second > bit->second) {
                        best[p.first] = p.second;
                    }
                }
                cands.clear();
                cands.reserve(best.size());
                for (auto &kv : best) {
                    cands.emplace_back(kv.first, kv.second);
                }
                std::sort(cands.begin(), cands.end(),
                          [](const auto &a, const auto &b) {
                              if (a.second != b.second) return a.second > b.second;
                              return a.first < b.first;
                          });
            };
            auto it = keyToIndex.find(rec.key);
            if (it == keyToIndex.end()) {
                dedupAndSort(rec.candidates);
                keyToIndex.emplace(rec.key, records.size());
                records.push_back(std::move(rec));
            } else {
                KeyRecord &existing = records[it->second];
                for (auto &cand : rec.candidates) {
                    if (cand.second > existing.max_freq) existing.max_freq = cand.second;
                    existing.candidates.push_back(std::move(cand));
                }
                dedupAndSort(existing.candidates);
            }
        }
    }
    inFile.close();

    if (records.empty()) {
        std::cerr << "Error: No valid dictionary records found.\n";
        return 1;
    }

    // 1. Build Unique Native Word Table (word_id -> word)
    std::vector<std::string> uniqueWords;
    std::unordered_map<std::string, uint32_t> wordToId;

    for (const auto &rec : records) {
        const size_t cap = std::min<size_t>(rec.candidates.size(), 10);
        for (size_t i = 0; i < cap; ++i) {
            const auto &w = rec.candidates[i].first;
            auto it = wordToId.find(w);
            if (it == wordToId.end()) {
                if (uniqueWords.size() > AKSHAR5_MAX_WORD_ID) {
                    std::cerr << "Error: Unique word count exceeds 24-bit uint24 limit.\n";
                    return 1;
                }
                const uint32_t id = static_cast<uint32_t>(uniqueWords.size());
                wordToId.emplace(w, id);
                uniqueWords.push_back(w);
            }
        }
        totalEntries += cap;
    }

    // 2. Build contiguous raw UTF-8 word_pool & word_offsets
    std::vector<uint32_t> rawWordOffsets(uniqueWords.size() + 1, 0);
    std::string wordPool;
    for (size_t id = 0; id < uniqueWords.size(); ++id) {
        if (wordPool.size() > std::numeric_limits<uint32_t>::max() - uniqueWords[id].size()) {
            std::cerr << "Error: word_pool exceeds 32-bit AKSHAR5 limit.\n";
            return 1;
        }
        rawWordOffsets[id] = static_cast<uint32_t>(wordPool.size());
        wordPool.append(uniqueWords[id]);
    }
    rawWordOffsets[uniqueWords.size()] = static_cast<uint32_t>(wordPool.size());

    std::vector<AksharDeltaBlock64> wordOffsetBlocks;
    if (!encodeDeltaBlocks64(rawWordOffsets, wordOffsetBlocks)) {
        return 1;
    }

    // 3. Build MARISA Trie for Roman keys
    marisa::Keyset keyset;
    for (const auto &rec : records) {
        keyset.push_back(rec.key.c_str(), rec.key.size(), static_cast<float>(rec.max_freq > 0 ? rec.max_freq : 1));
    }

    marisa::Trie trie;
    try {
        trie.build(keyset);
    } catch (const std::exception &e) {
        std::cerr << "Failed to build MARISA trie: " << e.what() << "\n";
        return 1;
    }

    std::string marisaTmpPattern = outputPath + ".marisa.XXXXXX";
    std::vector<char> marisaTmpBuf(marisaTmpPattern.begin(), marisaTmpPattern.end());
    marisaTmpBuf.push_back('\0');
    int marisaFd = mkstemp(marisaTmpBuf.data());
    if (marisaFd < 0) {
        std::cerr << "Failed to create temporary MARISA trie file.\n";
        return 1;
    }
    TempFileGuard tmpGuard{std::string(marisaTmpBuf.data())};
    try {
        trie.write(marisaFd);
    } catch (const std::exception &e) {
        close(marisaFd);
        std::cerr << "Failed to save temporary MARISA trie: " << e.what() << "\n";
        return 1;
    }
    close(marisaFd);

    std::ifstream mFile(tmpGuard.path, std::ios::binary | std::ios::ate);
    if (!mFile.is_open()) {
        std::cerr << "Failed to read serialized MARISA trie.\n";
        return 1;
    }
    std::streamoff rawSize = mFile.tellg();
    if (rawSize < 0) {
        std::cerr << "Failed to determine serialized MARISA trie size.\n";
        return 1;
    }
    const size_t marisaSize = static_cast<size_t>(rawSize);
    mFile.seekg(0);
    std::vector<uint8_t> marisaBlob(marisaSize);
    if (marisaSize > 0 && !mFile.read(reinterpret_cast<char *>(marisaBlob.data()), rawSize)) {
        std::cerr << "Failed to read MARISA trie contents.\n";
        return 1;
    }
    mFile.close();

    // 4. Map every MARISA key_id -> compact candidate list (uint8 count + count * uint24 LE word_id)
    const size_t numKeys = trie.num_keys();
    if (numKeys > std::numeric_limits<uint32_t>::max() - 1 ||
        uniqueWords.size() > AKSHAR5_MAX_WORD_ID + 1 ||
        totalEntries > std::numeric_limits<uint32_t>::max()) {
        std::cerr << "Error: Dictionary exceeds AKSHAR5 format limits.\n";
        return 1;
    }

    std::vector<std::vector<uint8_t>> perKeyBlobs(numKeys);
    std::vector<uint32_t> keyFreqs(numKeys, 0);
    marisa::Agent agent;

    for (const auto &rec : records) {
        agent.set_query(rec.key.c_str(), rec.key.size());
        if (trie.lookup(agent)) {
            std::size_t keyId = agent.key().id();
            if (keyId < numKeys && perKeyBlobs[keyId].empty()) {
                const uint8_t count = static_cast<uint8_t>(std::min<size_t>(rec.candidates.size(), 10));
                if (count > 0) {
                    keyFreqs[keyId] = rec.candidates[0].second;
                }
                auto &blob = perKeyBlobs[keyId];
                blob.reserve(1 + static_cast<size_t>(count) * 4);
                blob.push_back(count);
                for (uint8_t i = 0; i < count; ++i) {
                    const uint32_t wid = wordToId.at(rec.candidates[i].first);
                    const uint8_t qfreq = quantizeLogFreq(rec.candidates[i].second);
                    blob.push_back(static_cast<uint8_t>(wid & 0xFFU));
                    blob.push_back(static_cast<uint8_t>((wid >> 8) & 0xFFU));
                    blob.push_back(static_cast<uint8_t>((wid >> 16) & 0xFFU));
                    blob.push_back(qfreq);
                }
            }
        }
    }

    std::vector<uint32_t> rawKeyOffsets(numKeys + 1, 0);
    std::vector<uint8_t> candPool;
    for (size_t id = 0; id < numKeys; ++id) {
        if (candPool.size() > std::numeric_limits<uint32_t>::max() - perKeyBlobs[id].size()) {
            std::cerr << "Error: cand_pool exceeds 32-bit AKSHAR5 limit.\n";
            return 1;
        }
        rawKeyOffsets[id] = static_cast<uint32_t>(candPool.size());
        candPool.insert(candPool.end(), perKeyBlobs[id].begin(), perKeyBlobs[id].end());
    }
    rawKeyOffsets[numKeys] = static_cast<uint32_t>(candPool.size());

    std::vector<AksharDeltaBlock64> keyOffsetBlocks;
    if (!encodeDeltaBlocks64(rawKeyOffsets, keyOffsetBlocks)) {
        return 1;
    }

    // 5. Compute 4-byte aligned section offsets (uint64_t overflow-safe)
    const uint64_t keyOffsetsOffset64 = align4(sizeof(AksharMarisaHeader) + marisaSize);
    const uint64_t keyOffsetsBytes64 = static_cast<uint64_t>(keyOffsetBlocks.size()) * sizeof(AksharDeltaBlock64);
    const uint64_t keyFreqsOffset64 = align4(keyOffsetsOffset64 + keyOffsetsBytes64);
    const uint64_t keyFreqsBytes64 = static_cast<uint64_t>(keyFreqs.size()) * sizeof(uint32_t);
    const uint64_t candPoolOffset64 = align4(keyFreqsOffset64 + keyFreqsBytes64);
    const uint64_t wordOffsetsOffset64 = align4(candPoolOffset64 + candPool.size());
    const uint64_t wordOffsetsBytes64 = static_cast<uint64_t>(wordOffsetBlocks.size()) * sizeof(AksharDeltaBlock64);
    const uint64_t wordPoolOffset64 = align4(wordOffsetsOffset64 + wordOffsetsBytes64);
    const uint64_t totalFileSize64 = wordPoolOffset64 + wordPool.size();

    if (totalFileSize64 > std::numeric_limits<uint32_t>::max()) {
        std::cerr << "Error: Output AKSHAR5 file exceeds 32-bit offset limits.\n";
        return 1;
    }
    const size_t keyOffsetsOffset = static_cast<size_t>(keyOffsetsOffset64);
    const size_t keyOffsetsBytes = static_cast<size_t>(keyOffsetsBytes64);
    const size_t keyFreqsOffset = static_cast<size_t>(keyFreqsOffset64);
    const size_t keyFreqsBytes = static_cast<size_t>(keyFreqsBytes64);
    const size_t candPoolOffset = static_cast<size_t>(candPoolOffset64);
    const size_t wordOffsetsOffset = static_cast<size_t>(wordOffsetsOffset64);
    const size_t wordOffsetsBytes = static_cast<size_t>(wordOffsetsBytes64);
    const size_t wordPoolOffset = static_cast<size_t>(wordPoolOffset64);
    const size_t totalFileSize = static_cast<size_t>(totalFileSize64);

    AksharMarisaHeader hdr;
    std::memset(&hdr, 0, sizeof(hdr));
    std::memcpy(hdr.magic, "AKSHAR5\0", 8);
    hdr.version = 5;
    hdr.num_keys = static_cast<uint32_t>(numKeys);
    hdr.num_words = static_cast<uint32_t>(uniqueWords.size());
    hdr.total_entries = static_cast<uint32_t>(totalEntries);
    hdr.marisa_size = static_cast<uint32_t>(marisaSize);
    hdr.key_offsets_offset = static_cast<uint32_t>(keyOffsetsOffset);
    hdr.key_freqs_offset = static_cast<uint32_t>(keyFreqsOffset);
    hdr.cand_pool_offset = static_cast<uint32_t>(candPoolOffset);
    hdr.cand_pool_size = static_cast<uint32_t>(candPool.size());
    hdr.word_offsets_offset = static_cast<uint32_t>(wordOffsetsOffset);
    hdr.word_pool_offset = static_cast<uint32_t>(wordPoolOffset);
    hdr.word_pool_size = static_cast<uint32_t>(wordPool.size());

    std::string outTmpPattern = outputPath + ".tmp.XXXXXX";
    std::vector<char> outTmpBuf(outTmpPattern.begin(), outTmpPattern.end());
    outTmpBuf.push_back('\0');
    int outFd = mkstemp(outTmpBuf.data());
    if (outFd < 0) {
        std::cerr << "Failed to create temporary output file for: " << outputPath << "\n";
        return 1;
    }
    (void)fchmod(outFd, 0644);
    close(outFd);
    TempFileGuard outGuard{std::string(outTmpBuf.data())};

    std::ofstream outFile(outGuard.path, std::ios::binary | std::ios::trunc);
    if (!outFile.is_open()) {
        std::cerr << "Failed to open temporary output file: " << outGuard.path << "\n";
        return 1;
    }

    size_t pos = 0;
    outFile.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    pos += sizeof(hdr);

    if (marisaSize > 0) {
        outFile.write(reinterpret_cast<const char *>(marisaBlob.data()), static_cast<std::streamsize>(marisaSize));
        pos += marisaSize;
    }

    writePadding(outFile, pos, keyOffsetsOffset);
    if (keyOffsetsBytes > 0) {
        outFile.write(reinterpret_cast<const char *>(keyOffsetBlocks.data()), static_cast<std::streamsize>(keyOffsetsBytes));
        pos += keyOffsetsBytes;
    }

    writePadding(outFile, pos, keyFreqsOffset);
    if (keyFreqsBytes > 0) {
        outFile.write(reinterpret_cast<const char *>(keyFreqs.data()), static_cast<std::streamsize>(keyFreqsBytes));
        pos += keyFreqsBytes;
    }

    writePadding(outFile, pos, candPoolOffset);
    if (!candPool.empty()) {
        outFile.write(reinterpret_cast<const char *>(candPool.data()), static_cast<std::streamsize>(candPool.size()));
        pos += candPool.size();
    }

    writePadding(outFile, pos, wordOffsetsOffset);
    if (wordOffsetsBytes > 0) {
        outFile.write(reinterpret_cast<const char *>(wordOffsetBlocks.data()), static_cast<std::streamsize>(wordOffsetsBytes));
        pos += wordOffsetsBytes;
    }

    writePadding(outFile, pos, wordPoolOffset);
    if (!wordPool.empty()) {
        outFile.write(wordPool.data(), static_cast<std::streamsize>(wordPool.size()));
        pos += wordPool.size();
    }

    outFile.flush();
    if (!outFile.good()) {
        std::cerr << "Error: Failed while writing output dictionary: " << outputPath << "\n";
        return 1;
    }
    outFile.close();
    if (!outFile.good() || std::rename(outGuard.path.c_str(), outputPath.c_str()) != 0) {
        std::cerr << "Error: Failed to atomically commit output dictionary: " << outputPath << "\n";
        return 1;
    }
    outGuard.path.clear();

    double sizeMb = static_cast<double>(totalFileSize) / (1024.0 * 1024.0);
    std::cout << "✓ AKSHAR5 MARISA Trie written to " << outputPath << ":\n"
              << "  • Total Entries: " << totalEntries << "\n"
              << "  • MARISA Keys: " << numKeys << " (Trie Size: " << (marisaSize / 1024.0) << " KB)\n"
              << "  • Unique Words: " << uniqueWords.size() << " (Word Pool: " << (wordPool.size() / 1024.0) << " KB)\n"
              << "  • Candidate Pool: " << (candPool.size() / 1024.0) << " KB\n"
              << "  • Total Binary Size: " << sizeMb << " MB\n";
    return 0;
}
