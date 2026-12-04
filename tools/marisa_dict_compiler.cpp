/**
 * Akshar MARISA Trie Compiler
 * Compiles packed phonetic key/candidate records into a zero-copy AKSHAR2 MARISA binary dictionary.
 */

#include <marisa.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#pragma pack(push, 1)
struct AksharMarisaHeader {
    char magic[8];
    uint32_t version;
    uint32_t num_keys;
    uint32_t marisa_size;
    uint32_t offsets_offset;
    uint32_t string_pool_size;
    uint32_t total_words;
    uint8_t reserved[32];
};
#pragma pack(pop)

struct KeyRecord {
    std::string key;
    uint32_t max_freq = 0;
    std::vector<std::pair<std::string, uint32_t>> candidates;
};

static std::vector<uint8_t> serializeCandidates(const std::vector<std::pair<std::string, uint32_t>> &cands) {
    std::vector<uint8_t> out;
    uint16_t count = static_cast<uint16_t>(std::min<size_t>(cands.size(), 10));
    out.resize(2);
    std::memcpy(out.data(), &count, 2);

    for (uint16_t i = 0; i < count; ++i) {
        const std::string &word = cands[i].first;
        uint32_t freq = cands[i].second;
        uint8_t len = static_cast<uint8_t>(std::min<size_t>(word.size(), 255));

        size_t pos = out.size();
        out.resize(pos + 5 + len);
        std::memcpy(out.data() + pos, &freq, 4);
        out[pos + 4] = len;
        if (len > 0) {
            std::memcpy(out.data() + pos + 5, word.data(), len);
        }
    }
    return out;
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
    uint64_t totalWords = 0;
    std::string line;

    while (std::getline(inFile, line)) {
        if (line.empty()) continue;
        size_t tab1 = line.find('\t');
        if (tab1 == std::string::npos) continue;

        KeyRecord rec;
        rec.key = line.substr(0, tab1);
        std::string payload = line.substr(tab1 + 1);
        if (rec.key.empty() || payload.empty()) continue;

        size_t start = 0;
        while (start < payload.size()) {
            size_t end = payload.find('\x1e', start);
            std::string entry = (end == std::string::npos) ? payload.substr(start) : payload.substr(start, end - start);
            size_t sep = entry.find('\x1f');
            if (sep != std::string::npos) {
                std::string word = entry.substr(0, sep);
                uint32_t freq = 100;
                try {
                    freq = static_cast<uint32_t>(std::stoul(entry.substr(sep + 1)));
                } catch (...) {}
                if (!word.empty()) {
                    rec.candidates.emplace_back(std::move(word), freq);
                    if (freq > rec.max_freq) rec.max_freq = freq;
                    totalWords++;
                }
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }

        if (!rec.candidates.empty()) {
            records.push_back(std::move(rec));
        }
    }
    inFile.close();

    if (records.empty()) {
        std::cerr << "Error: No valid dictionary records found.\n";
        return 1;
    }

    // 1. Build MARISA Trie
    marisa::Keyset keyset;
    for (const auto &rec : records) {
        keyset.push_back(rec.key.c_str(), rec.key.size(), static_cast<float>(rec.max_freq > 0 ? rec.max_freq : 1));
    }

    marisa::Trie trie;
    trie.build(keyset);

    const std::string tmpMarisa = outputPath + ".marisa.tmp";
    trie.save(tmpMarisa.c_str());

    std::ifstream mFile(tmpMarisa, std::ios::binary | std::ios::ate);
    if (!mFile.is_open()) {
        std::cerr << "Failed to read serialized MARISA trie.\n";
        return 1;
    }
    size_t marisaSize = static_cast<size_t>(mFile.tellg());
    mFile.seekg(0);
    std::vector<uint8_t> marisaBlob(marisaSize);
    if (marisaSize > 0) {
        mFile.read(reinterpret_cast<char *>(marisaBlob.data()), marisaSize);
    }
    mFile.close();
    std::remove(tmpMarisa.c_str());

    // 2. Map every MARISA key_id -> candidate blob in ascending key_id order
    const size_t numKeys = trie.num_keys();
    std::vector<std::vector<uint8_t>> perKeyBlobs(numKeys);
    marisa::Agent agent;

    for (const auto &rec : records) {
        agent.set_query(rec.key.c_str(), rec.key.size());
        if (trie.lookup(agent)) {
            std::size_t keyId = agent.key().id();
            if (keyId < numKeys && perKeyBlobs[keyId].empty()) {
                perKeyBlobs[keyId] = serializeCandidates(rec.candidates);
            }
        }
    }

    std::vector<uint32_t> offsets(numKeys + 1, 0);
    std::vector<uint8_t> stringPool;
    for (size_t id = 0; id < numKeys; ++id) {
        offsets[id] = static_cast<uint32_t>(stringPool.size());
        stringPool.insert(stringPool.end(), perKeyBlobs[id].begin(), perKeyBlobs[id].end());
    }
    offsets[numKeys] = static_cast<uint32_t>(stringPool.size());

    // 3. Assemble AKSHAR2 binary file
    uint32_t offsetsOffset = static_cast<uint32_t>((sizeof(AksharMarisaHeader) + marisaSize + 7) & ~size_t(7));

    AksharMarisaHeader hdr;
    std::memset(&hdr, 0, sizeof(hdr));
    std::memcpy(hdr.magic, "AKSHAR2\0", 8);
    hdr.version = 2;
    hdr.num_keys = static_cast<uint32_t>(numKeys);
    hdr.marisa_size = static_cast<uint32_t>(marisaSize);
    hdr.offsets_offset = offsetsOffset;
    hdr.string_pool_size = static_cast<uint32_t>(stringPool.size());
    hdr.total_words = static_cast<uint32_t>(totalWords);

    std::ofstream outFile(outputPath, std::ios::binary | std::ios::trunc);
    if (!outFile.is_open()) {
        std::cerr << "Failed to open output file: " << outputPath << "\n";
        return 1;
    }

    outFile.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    if (marisaSize > 0) {
        outFile.write(reinterpret_cast<const char *>(marisaBlob.data()), marisaSize);
    }

    size_t currentPos = sizeof(AksharMarisaHeader) + marisaSize;
    if (offsetsOffset > currentPos) {
        std::vector<uint8_t> pad(offsetsOffset - currentPos, 0);
        outFile.write(reinterpret_cast<const char *>(pad.data()), pad.size());
    }

    outFile.write(reinterpret_cast<const char *>(offsets.data()), offsets.size() * sizeof(uint32_t));
    if (!stringPool.empty()) {
        outFile.write(reinterpret_cast<const char *>(stringPool.data()), stringPool.size());
    }
    outFile.close();

    double sizeMb = static_cast<double>(offsetsOffset + offsets.size() * sizeof(uint32_t) + stringPool.size()) / (1024.0 * 1024.0);
    std::cout << "✓ MARISA Trie written to " << outputPath << ":\n"
              << "  • Total Entries: " << totalWords << "\n"
              << "  • MARISA Keys: " << numKeys << " (Trie Size: " << (marisaSize / 1024.0) << " KB)\n"
              << "  • String Pool: " << stringPool.size() << " bytes\n"
              << "  • Total Binary Size: " << sizeMb << " MB\n";
    return 0;
}
