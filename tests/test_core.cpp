#include "../core/include/akshar.h"
#include "../core/headers/languages.h"
#include "../core/headers/lexicons/hi_lexicon.h"
#include "../core/headers/pillars/ai_provider.h"
#include "../core/headers/pillars/cache.h"
#include "../core/headers/pillars/dictionary.h"
#include "../core/headers/pillars/fetcher.h"
#include "../core/headers/pillars/rule_provider.h"
#include "../core/headers/rules/hi_rules.h"
#include "../core/headers/util/json_util.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sqlite3.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

static fs::path makeUniqueTempPath(const std::string &tag) {
    static std::atomic<uint64_t> counter{0};
    return fs::temp_directory_path() /
           ("akshar_test_" + tag + "_" + std::to_string(getpid()) + "_" + std::to_string(++counter));
}

static void check(bool cond, const char *msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        std::exit(1);
    }
}

static void testJsonUtil() {
    std::vector<std::string> input = {
        "नमस्ते",
        "say \"hi\"",
        "path\\to\\file",
        "line1\nline2\t!",
        "bracket]inside"
    };
    std::string serialized = akshar::json::serializeStringArray(input);
    std::vector<std::string> roundtrip;
    check(akshar::json::parseStringArray(serialized, roundtrip), "json roundtrip parse");
    check(roundtrip == input, "json roundtrip equality");

    // Unicode surrogate pair (😀 U+1F600) & \u0928\u092e
    std::vector<std::string> uni;
    check(akshar::json::parseStringArray(R"(["\u0928\u092e","\uD83D\uDE00"])", uni), "json unicode escapes");
    check(uni.size() == 2 && uni[0] == "नम" && uni[1] == "😀", "json surrogate pair value");

    // Google Input Tools response with escaped quotes and ']' inside candidate
    std::vector<std::string> g;
    std::string raw = R"(["SUCCESS",[["word",["नमस्ते","\"quote\"","a]b","english"],[],{}]]])";
    check(akshar::json::parseGoogleInputToolsResponse(raw, g), "google json parse");
    check(g.size() == 4 && g[0] == "नमस्ते" && g[1] == "\"quote\"" && g[2] == "a]b", "google json values");

    auto filtered = akshar::HttpFetcher::parseGoogleResponse(raw, "word", 5);
    check(filtered.size() == 1 && filtered[0] == "नमस्ते", "fetcher parse filters ASCII candidates");
    std::string rawMulti = R"(["SUCCESS",[["word",["नमस्ते","नामस्ते","नमसते","english"],[],{}]]])";
    auto limited = akshar::HttpFetcher::parseGoogleResponse(rawMulti, "word", 2);
    check(limited.size() == 2 && limited[0] == "नमस्ते" && limited[1] == "नामस्ते", "fetcher parse respects num");
    check(akshar::HttpFetcher::parseGoogleResponse(raw, "word", 0).empty(), "fetcher parse num<=0 returns empty");

    // Embedded NUL (\u0000) must be rejected
    std::vector<std::string> nulOut;
    check(!akshar::json::parseStringArray(R"(["a\u0000b"])", nulOut), "json rejects embedded NUL in array");
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["a\u0000b"],[],{}]]])", nulOut),
          "json rejects embedded NUL in Google response");

    // Truncated / mismatched outer JSON brackets must be rejected
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["नमस्ते"])", nulOut),
          "google json rejects truncated outer brackets");
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["नमस्ते"}]]])", nulOut),
          "google json rejects mismatched outer brackets");
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["नमस्ते"]]]]trailing)", nulOut),
          "google json rejects trailing garbage");
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["नमस्ते"],[],garbage]]])", nulOut),
          "google json rejects garbage literal");
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["नमस्ते"]][]]])", nulOut),
          "google json rejects missing comma between brackets");
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["नमस्ते"],,,]]])", nulOut),
          "google json rejects repeated commas");
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["नमस्ते"],[1,]]]])", nulOut),
          "google json rejects trailing comma in nested array");
    check(!akshar::json::parseGoogleInputToolsResponse(R"(["SUCCESS",[["w",["नमस्ते"],[01]]]])", nulOut),
          "google json rejects leading zero number");
    check(akshar::json::parseGoogleInputToolsResponse(
              R"(["SUCCESS",[["w",["नमस्ते"],[],{"a":1,"b":true,"c":null,"d":-2.5e+3}],["w2",["ख"]]]])", nulOut),
          "google json accepts valid nested metadata and multiple tuples");
}

static void testHindiRules() {
    auto hiProvider = akshar::createRuleProviderForLang("hi");
    check(hiProvider != nullptr && hiProvider->status().state == AKSHAR_PILLAR_READY,
          "hi rule provider ready");

    // English has no rule provider; the other 22 non-Hindi languages provide native digit mappings (BASIC)
    check(akshar::createRuleProviderForLang("en") == nullptr, "en returns nullptr rule provider");
    for (const char *code : {"as", "bn", "brx", "doi", "gu", "kn", "ks", "gom", "mai",
                             "ml", "mni", "mr", "ne", "or", "pa", "sa", "sat", "sd", "si", "ta", "te", "ur"}) {
        auto prov = akshar::createRuleProviderForLang(code);
        check(prov != nullptr && prov->status().state == AKSHAR_PILLAR_BASIC,
              "non-Hindi Indic/Sinhala lang returns BASIC rule provider");
        auto digits = prov->transliterate("0123456789", 5);
        check(!digits.empty() && digits[0] != "0123456789", "native digits mapped");
    }

    // maxCandidates respected across allDigits, halant, and 0
    check(akshar::rules::transliterateHindi("123", 1).size() == 1, "digits maxCandidates=1");
    check(akshar::rules::transliterateHindi("sat.", 1).size() == 1, "halant maxCandidates=1");
    check(akshar::rules::transliterateHindi("namaste", 0).empty(), "maxCandidates=0 returns empty");
    check(akshar::rules::transliterateHindi("namaste", 2).size() <= 2, "normal maxCandidates=2");

    // Sentence-case & ALL-CAPS stay natural (not treated as retroflex/uppercase markers)
    auto cap = akshar::rules::transliterateHindi("Namaste", 3);
    auto low = akshar::rules::transliterateHindi("namaste", 3);
    check(cap == low, "sentence-case matches lowercase transliteration");

    // Internal 'h' before consonant must not turn into visarga (ः)
    for (const char *w : {"lahsun", "mahsoos", "ahsas", "sahkar"}) {
        auto cands = akshar::rules::transliterateHindi(w, 10);
        check(!cands.empty(), "internal-h word non-empty");
        for (const auto &c : cands) {
            check(c.find("ः") == std::string::npos, "internal-h word must not emit visarga");
        }
    }
    auto hasCand = [&](const char *w, const std::string &expected, bool mustBeFirst) {
        auto cands = akshar::rules::transliterateHindi(w, 10);
        if (mustBeFirst) return !cands.empty() && cands[0] == expected;
        for (const auto &c : cands) {
            if (c == expected) return true;
        }
        return false;
    };
    check(hasCand("lahsun", "लहसुन", true), "lahsun produces लहसुन");
    check(hasCand("mahsoos", "महसूस", true), "mahsoos produces महसूस");
    check(hasCand("ahsas", "अहसस", true), "ahsas produces अहसस without visarga");
    check(hasCand("sahkar", "सहकर", true), "sahkar produces सहकर without visarga");

    // Hindustani / Urdu-loanword nukta rules preserved in Hindi rules
    bool hasZ = false, hasF = false, hasQ = false;
    for (const auto &c : akshar::rules::transliterateHindi("zindagi", 5)) if (c.find("ज़") != std::string::npos) hasZ = true;
    for (const auto &c : akshar::rules::transliterateHindi("fasal", 5)) if (c.find("फ़") != std::string::npos) hasF = true;
    for (const auto &c : akshar::rules::transliterateHindi("qadam", 5)) if (c.find("क़") != std::string::npos) hasQ = true;
    check(hasZ && hasF && hasQ, "Hindi rules preserve nukta z/f/q");

    // Word-final single-vowel + 'n' prefers plain न over anusvara, while diphthongs keep anusvara first
    check(hasCand("din", "दिन", true), "din prefers दिन");
    check(hasCand("sun", "सुन", true), "sun prefers सुन");
    check(hasCand("gun", "गुन", true), "gun prefers गुन");
    check(hasCand("bin", "बिन", true), "bin prefers बिन");
    check(hasCand("son", "सोन", true), "son prefers सोन");
    check(hasCand("don", "दोन", true), "don prefers दोन");
    check(hasCand("pun", "पुन", true), "pun prefers पुन");
    check(hasCand("main", "मैं", true), "main keeps मैं first");
    check(hasCand("hain", "हैं", true), "hain keeps हैं first");
    check(hasCand("shrestha", "श्रेष्ठ", false) && hasCand("shrestha", "श्रेष्ठा", false),
          "shrestha emits both श्रेष्ठ and श्रेष्ठा");
}

static void testCache() {
    fs::path tmpDir = makeUniqueTempPath("cache");
    fs::remove_all(tmpDir);
    fs::create_directories(tmpDir);
    fs::path dbPath = tmpDir / "cache.sqlite3";

    {
        akshar::CacheManager cache(dbPath.string());
        std::vector<std::string> items = {"नमस्ते", "उद्धरण \"भारत\"", "स्लैश\\टेस्ट"};
        check(cache.set("hi-t-i0-und", "namaste", items), "cache set escaped");

        std::vector<std::string> got;
        check(cache.get("hi-t-i0-und", "namaste", got), "cache get escaped");
        check(got == items, "cache roundtrip preserves quotes and backslashes");

        // Learn empty word must fail
        check(!cache.learn("hi-t-i0-und", "", "नमस्ते"), "cache learn rejects empty word");

        // Learn reorders chosen candidate first and increments hit_count once (not twice)
        check(cache.learn("hi-t-i0-und", "testw", "नमस्ते"), "cache learn insert");
        check(cache.learn("hi-t-i0-und", "testw", "भारत"), "cache learn reorder");
        check(cache.learn("hi-t-i0-und", "testw", "भारत"), "cache learn repeat bharat");
        std::vector<std::string> learned;
        std::unordered_map<std::string, uint32_t> hitMap;
        check(cache.getWithHits("hi-t-i0-und", "testw", learned, hitMap), "cache getWithHits learned");
        check(learned.size() == 2 && learned[0] == "भारत" && learned[1] == "नमस्ते", "cache learn order");
        check(hitMap["भारत"] == 2 && hitMap["नमस्ते"] == 1, "candidate_hits tracks per-candidate picks");

        // Calling get() must not bump hit_count
        check(cache.get("hi-t-i0-und", "testw", learned), "cache get second read");

        sqlite3 *db = nullptr;
        check(sqlite3_open(dbPath.c_str(), &db) == SQLITE_OK, "open db for hit_count check");
        sqlite3_stmt *stmt = nullptr;
        check(sqlite3_prepare_v2(db, "SELECT hit_count FROM cache WHERE lang='hi-t-i0-und' AND word='testw';", -1, &stmt, nullptr) == SQLITE_OK, "prepare hit_count");
        check(sqlite3_step(stmt) == SQLITE_ROW, "step hit_count");
        int hits = sqlite3_column_int(stmt, 0);
        sqlite3_finalize(stmt);
        sqlite3_close(db);
        check(hits == 3, "hit_count must equal 3 (no double-count or read-bump)");
        check(cache.countForLang("hi") == 2, "countForLang counts hi rows");

        // mergeNetwork must preserve learned picks (hits > 0) ahead of network results without fabricating hits
        check(cache.mergeNetwork("hi-t-i0-und", "testw", {"नेटवर्क", "अन्य", "नमस्ते"}), "cache mergeNetwork");
        hitMap.clear();
        check(cache.getWithHits("hi-t-i0-und", "testw", learned, hitMap), "cache getWithHits after mergeNetwork");
        check(learned.size() == 4 && learned[0] == "भारत" && learned[1] == "नमस्ते" &&
              learned[2] == "नेटवर्क" && learned[3] == "अन्य",
              "mergeNetwork keeps learned picks ahead of network candidates");
        check(hitMap["भारत"] == 2 && hitMap["नमस्ते"] == 1 && hitMap.find("नेटवर्क") == hitMap.end(),
              "mergeNetwork does not fabricate hits for unpicked entries");

        // Learn on word with unpicked cached entry must NOT fabricate hit=1 for unpicked sibling
        check(cache.set("hi-t-i0-und", "unpickedw", {"विकल्प१", "विकल्प२"}), "cache set unpicked");
        check(cache.learn("hi-t-i0-und", "unpickedw", "विकल्प१"), "cache learn single pick");
        hitMap.clear();
        check(cache.getWithHits("hi-t-i0-und", "unpickedw", learned, hitMap), "cache getWithHits unpicked");
        check(hitMap["विकल्प१"] == 1 && hitMap.find("विकल्प२") == hitMap.end(),
              "learn does not fabricate hit=1 for unpicked cached entries");
        check(cache.countForLang("hi") == 3, "countForLang counts hi rows after unpickedw");

        // Calling set() must preserve existing candidate_hits
        check(cache.set("hi-t-i0-und", "testw", {"नमस्ते", "भारत", "अन्य"}), "cache set preserves hits");
        hitMap.clear();
        check(cache.getWithHits("hi-t-i0-und", "testw", learned, hitMap), "cache getWithHits after set");
        check(hitMap["भारत"] == 2 && hitMap["नमस्ते"] == 1, "set() preserved candidate_hits");

        // Numeric ASCII candidate can be learned for purely numeric word, non-digit ASCII still rejected
        check(cache.set("hi-t-i0-und", "123", {"१२३", "123"}), "cache set numeric");
        check(cache.learn("hi-t-i0-und", "123", "123"), "cache learn numeric ASCII");
        std::vector<std::string> numLearned;
        check(cache.get("hi-t-i0-und", "123", numLearned) && numLearned.size() == 2 &&
              numLearned[0] == "123" && numLearned[1] == "१२३", "cache numeric learn reorders 123 first");
        check(!cache.learn("hi-t-i0-und", "123", "abc"), "cache learn still rejects alpha ASCII for numeric word");
        check(cache.countForLang("hi") == 4, "countForLang reflects numeric row");

        check(cache.clear(), "cache clear");
        check(!cache.get("hi-t-i0-und", "testw", learned), "cache empty after clear");
    }
    fs::remove_all(tmpDir);
}

static void testDictionaryAndLanguages() {
    check(akshar::normalizeLangId("").empty(), "normalizeLangId empty");
    check(akshar::normalizeLangId("hi") == "hi-t-i0-und", "normalizeLangId hi");
    check(akshar::normalizeLangId("HI") == "hi-t-i0-und", "normalizeLangId lowercases HI");

    akshar::DictionaryTrie dict;
    std::vector<std::string> out;

    // Test lexicon fixes (bypass binary by querying non-existent reload path first to verify non-destructive reload too)
    bool prevLoaded = dict.isBinaryLoaded();
    check(!dict.loadBinary("/nonexistent/akshar_bad_dict.bin"), "loadBinary rejects missing file");
    check(!dict.loadBinary(fs::temp_directory_path().string()), "loadBinary rejects directory");
    check(dict.isBinaryLoaded() == prevLoaded, "failed loadBinary keeps previous state");

    // Check malformed binary rejected (overflow & unaligned)
    fs::path badBin = makeUniqueTempPath("bad_bin");
    {
        std::ofstream f(badBin, std::ios::binary);
        akshar::AksharMarisaHeader hdr{};
        std::memcpy(hdr.magic, "AKSHAR5\0", 8);
        hdr.version = 5;
        hdr.num_keys = 0xFFFFFFFFU;
        hdr.key_offsets_offset = sizeof(hdr);
        f.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    }
    check(!dict.loadBinary(badBin.string()), "loadBinary rejects overflowing num_keys");
    fs::remove(badBin);

    // Verify AKSHAR5 rejects AKSHAR4/AKSHAR3/AKSHAR2 magic
    for (const auto &legacy : std::vector<std::pair<const char *, uint32_t>>{
             {"AKSHAR4\0", 4}, {"AKSHAR3\0", 3}, {"AKSHAR2\0", 2}}) {
        fs::path badMagic = makeUniqueTempPath("bad_magic");
        {
            std::ofstream f(badMagic, std::ios::binary);
            akshar::AksharMarisaHeader hdr{};
            std::memcpy(hdr.magic, legacy.first, 8);
            hdr.version = legacy.second;
            f.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
        }
        check(!dict.loadBinary(badMagic.string()), "loadBinary rejects legacy magic");
        fs::remove(badMagic);
    }

    // Check fresh DictionaryTrie fallback entries directly (use loadFromFile with CRLF + ASCII filtering)
    fs::path tsv = makeUniqueTempPath("crlf");
    {
        std::ofstream f(tsv, std::ios::binary);
        f << "zztop\tभारत,english,नमस्ते\t500\r\n";
        f << "zzalpha\tराम\t10\r\n";
        f << "zzbadfreq\tगीता\t999abc\r\n";
        f << "zznegfreq\tसीता\t-50\r\n";
    }
    check(dict.loadFromFile(tsv.string(), "xx"), "loadFromFile CRLF");
    fs::remove(tsv);

    out = {"stale"};
    check(dict.lookup("xx", "zztop", out), "lookup custom lang");
    check(out.size() == 2 && out[0] == "भारत" && out[1] == "नमस्ते", "lookup clears stale & filters ASCII");
    std::vector<std::string> subOut;
    check(dict.lookup("XX-t-i0-und", "zztop", subOut) && subOut == out, "lookup strips subtag on fallback trie");

    auto preds = dict.predict("xx", "ZZ", 5);
    check(preds.size() == 4 && preds[0].first == "zztop" && preds[3].first == "zzalpha",
          "predict lowercases prefix, rejects bad/negative freqs to default 100, and sorts by frequency");

    // Verify seeded lexicon fixes directly with an isolated empty HOME (no binary dict)
    const char *origHome = std::getenv("HOME");
    std::string savedHome = origHome ? origHome : "";
    const char *origXdgData = std::getenv("XDG_DATA_HOME");
    std::string savedXdgData = origXdgData ? origXdgData : "";
    fs::path emptyHome = makeUniqueTempPath("empty_home");
    fs::remove_all(emptyHome);
    fs::create_directories(emptyHome);
    setenv("HOME", emptyHome.c_str(), 1);
    unsetenv("XDG_DATA_HOME");
    akshar::DictionaryTrie fresh;
    akshar::lexicons::loadHindiFallbackLexicon(fresh);
    if (!savedHome.empty()) setenv("HOME", savedHome.c_str(), 1);
    else unsetenv("HOME");
    if (!savedXdgData.empty()) setenv("XDG_DATA_HOME", savedXdgData.c_str(), 1);
    else unsetenv("XDG_DATA_HOME");
    fs::remove_all(emptyHome);

    check(!fresh.isBinaryLoaded(), "isolated HOME loads fallback lexicon without binary dict");
    std::vector<std::string> kin, jinh, suno, sirf;
    check(fresh.lookup("hi", "kinhone", kin) && kin[0] == "किन्होंने", "kinhone fixed");
    check(fresh.lookup("hi", "jinhone", jinh) && jinh[0] == "जिन्होंने", "jinhone present");
    check(fresh.lookup("hi", "suno", suno) && suno[0] == "सुनो", "suno fixed");
    check(fresh.lookup("hi", "sirf", sirf) && sirf[1] == "सिर्फ़", "sirf normalized");
}

static void testCEngineApi() {
    fs::path tmpDb = makeUniqueTempPath("capi");
    fs::remove(tmpDb);

    AksharEngine *eng = akshar_engine_create(tmpDb.c_str());
    check(eng != nullptr, "akshar_engine_create");

    // Dictionary miss returns empty struct (not NULL)
    AksharCandidates *miss = akshar_dictionary_lookup(eng, "zz", "nope", 5);
    check(miss != nullptr && miss->count == 0, "dictionary miss returns empty struct");
    akshar_free_candidates(miss);

    // Empty word rejected in akshar_learn_word
    akshar_learn_word(eng, "hi", "", "नमस्ते");
    AksharCandidates *emptyLearn = akshar_get_cached_candidates(eng, "hi", "", 5);
    check(emptyLearn == nullptr, "empty word cache lookup returns nullptr");

    // Async destroy safety: enqueue empty/local work then destroy immediately
    std::atomic<int> cbCount{0};
    akshar_fetch_google_api_async(eng, "hi", "", 3, [](AksharCandidates *res, void *ud) {
        akshar_free_candidates(res);
        static_cast<std::atomic<int> *>(ud)->fetch_add(1);
    }, &cbCount);
    check(cbCount.load() == 1, "async empty word invokes callback immediately");

    // Rules max_candidates respected
    AksharCandidates *rules = akshar_transliterate_rules(eng, "hi", "namaste", 2);
    check(rules != nullptr && rules->count <= 2 && rules->count > 0, "rules max_candidates=2");
    akshar_free_candidates(rules);

    // Single learned candidate must not short-circuit dictionary/rules in akshar_transliterate_sync
    akshar_learn_word(eng, "hi", "namaste", "नामस्ते");
    AksharCandidates *merged = akshar_transliterate_sync(eng, "hi", "namaste", 5);
    check(merged != nullptr && merged->count >= 2 && std::string(merged->items[0]) == "नामस्ते",
          "sync merges dict/rules when cache has fewer than num candidates");
    akshar_free_candidates(merged);

    // Numeric ASCII learning works via C API
    akshar_learn_word(eng, "hi", "123", "123");
    AksharCandidates *numCached = akshar_get_cached_candidates(eng, "hi", "123", 5);
    check(numCached != nullptr && numCached->count == 1 && std::string(numCached->items[0]) == "123",
          "akshar_learn_word allows numeric ASCII for numeric word");
    akshar_free_candidates(numCached);

    akshar_engine_destroy(eng);
    fs::remove(tmpDb);
    fs::remove(tmpDb.string() + "-wal");
    fs::remove(tmpDb.string() + "-shm");
}

static void testOrchestratorAndPillarStatus() {
    check(akshar::stripLangSubtag("HI-t-i0-und") == "hi", "stripLangSubtag lowercases and strips subtag");
    const AksharLanguage *mrMeta = akshar::findLanguageByCode("MR-t-i0-und");
    check(mrMeta != nullptr && std::string(mrMeta->code) == "mr", "findLanguageByCode finds mr");
    check(akshar::DictionaryTrie::candidateBinaryPaths("../evil").empty(), "candidateBinaryPaths blocks traversal");
    check(akshar::probeAiModelPath("../secret").empty(), "probeAiModelPath blocks traversal");

    // Save environment
    auto saveEnv = [](const char *name) -> std::pair<bool, std::string> {
        const char *val = std::getenv(name);
        return {val != nullptr, val ? std::string(val) : std::string()};
    };
    auto restoreEnv = [](const char *name, const std::pair<bool, std::string> &saved) {
        if (saved.first) setenv(name, saved.second.c_str(), 1);
        else unsetenv(name);
    };
    auto savedHome = saveEnv("HOME");
    auto savedXdg = saveEnv("XDG_DATA_HOME");
    auto savedDict = saveEnv("AKSHAR_DICT_PATH");

    fs::path tmpRoot = makeUniqueTempPath("orch");
    fs::remove_all(tmpRoot);
    fs::path tmpHome = tmpRoot / "home";
    fs::path tmpData = tmpRoot / "data";
    fs::create_directories(tmpHome);
    fs::create_directories(tmpData / "akshar" / "dicts");
    fs::create_directories(tmpData / "akshar" / "models");

    setenv("HOME", tmpHome.c_str(), 1);
    setenv("XDG_DATA_HOME", tmpData.c_str(), 1);
    unsetenv("AKSHAR_DICT_PATH");

    fs::path tmpDb = tmpRoot / "cache.sqlite3";

    // Scope 1: no .bin dicts, no models
    {
        AksharEngine *eng = akshar_engine_create(tmpDb.c_str());
        check(eng != nullptr, "orch engine create");

        AksharLanguageStatus st{};
        check(!akshar_get_pillar_status(eng, "xx", &st), "pillar status rejects unknown lang");

        check(akshar_get_pillar_status(eng, "hi", &st), "pillar status hi");
        check(st.cache.state == AKSHAR_PILLAR_READY, "hi cache ready");
        check(st.dict.state == AKSHAR_PILLAR_BASIC, "hi dict basic without bin");
        check(st.rules.state == AKSHAR_PILLAR_READY, "hi rules ready");
        check(st.google.state == AKSHAR_PILLAR_READY, "hi google ready");
        check(st.ai.state == AKSHAR_PILLAR_MISSING, "hi ai missing");

        check(akshar_get_pillar_status(eng, "ur", &st), "pillar status ur");
        check(st.dict.state == AKSHAR_PILLAR_MISSING, "ur dict missing");
        check(st.rules.state == AKSHAR_PILLAR_BASIC, "ur rules basic digits");

        check(akshar_get_pillar_status(eng, "mr", &st), "pillar status mr");
        check(st.dict.state == AKSHAR_PILLAR_MISSING, "mr dict missing");
        check(st.rules.state == AKSHAR_PILLAR_BASIC, "mr rules basic digits");

        check(akshar_get_pillar_status(eng, "bn", &st), "pillar status bn");
        check(st.dict.state == AKSHAR_PILLAR_MISSING, "bn dict missing");
        check(st.rules.state == AKSHAR_PILLAR_BASIC, "bn rules basic digits");

        // Verify all 24 languages registered including 3-letter ISO codes, Sinhala, and English
        size_t langCount = 0;
        const AksharLanguage *allLangs = akshar_get_supported_languages(&langCount);
        check(allLangs != nullptr && langCount == 24, "24 supported languages registered");
        check(akshar::normalizeLangId("brx") == "brx-t-i0-und", "normalizeLangId brx");
        check(akshar::normalizeLangId("gom") == "gom-t-i0-und", "normalizeLangId gom");
        check(akshar::normalizeLangId("sat") == "sat-t-i0-und", "normalizeLangId sat");
        check(akshar::normalizeLangId("si") == "si-t-i0-und", "normalizeLangId si");
        check(akshar::normalizeLangId("en") == "en-t-i0-und", "normalizeLangId en");

        check(akshar_get_pillar_status(eng, "brx", &st), "pillar status brx");
        check(st.rules.state == AKSHAR_PILLAR_BASIC, "brx rules basic digits");
        check(st.google.state == AKSHAR_PILLAR_MISSING, "brx google not marked ready");

        check(akshar_get_pillar_status(eng, "sat", &st), "pillar status sat");
        check(st.rules.state == AKSHAR_PILLAR_BASIC, "sat rules basic digits");
        check(st.google.state == AKSHAR_PILLAR_MISSING, "sat google missing");

        check(akshar_get_pillar_status(eng, "en", &st), "pillar status en");
        check(st.cache.state == AKSHAR_PILLAR_MISSING, "en cache not needed");
        check(st.rules.state == AKSHAR_PILLAR_MISSING, "en rules missing");
        check(st.google.state == AKSHAR_PILLAR_MISSING, "en google missing");

        // Unsupported Google API lang returns empty immediately (no network call)
        AksharCandidates *noGoogle = akshar_fetch_google_api(eng, "brx", "hello", 5);
        check(noGoogle != nullptr && noGoogle->count == 0, "unsupported google lang returns empty");
        akshar_free_candidates(noGoogle);

        // Emoji API returns non-NULL empty struct on missing file / bad args
        AksharCandidates *noEmoji = akshar_get_emoji_suggestions(eng, "hi", "   ", 5);
        check(noEmoji != nullptr && noEmoji->count == 0, "emoji whitespace query empty struct");
        akshar_free_candidates(noEmoji);

        // Custom TSV load via orchestrator
        fs::path customTsv = tmpRoot / "xx.tsv";
        {
            std::ofstream f(customTsv);
            f << "namo\tनमो\t100\n";
        }
        check(akshar_dictionary_load_file(eng, "xx", customTsv.c_str()), "orch load custom TSV");
        AksharCandidates *customRes = akshar_dictionary_lookup(eng, "xx", "namo", 5);
        check(customRes != nullptr && customRes->count == 1 && std::string(customRes->items[0]) == "नमो",
              "orch custom TSV lookup");
        akshar_free_candidates(customRes);

        akshar_engine_destroy(eng);
    }

    // Scope 2: auto-discover per-language dicts/mr.bin and models/multilingual.onnx
    fs::path compiler = fs::current_path() / "build" / "tools" / "marisa_dict_compiler";
    if (fs::exists(compiler)) {
        fs::path mrTsv = tmpRoot / "mr_packed.tsv";
        fs::path mrBin = tmpData / "akshar" / "dicts" / "mr.bin";
        {
            std::ofstream f(mrTsv);
            f << "namaskar\tनमस्कार" << '\x1f' << "500\n";
        }
        std::string cmd = "\"" + compiler.string() + "\" \"" + mrTsv.string() + "\" \"" + mrBin.string() + "\" >/dev/null 2>&1";
        check(std::system(cmd.c_str()) == 0, "compile synthetic mr.bin");

        {
            std::ofstream mf(tmpData / "akshar" / "models" / "multilingual.onnx");
            mf << "stub";
        }

        // Compile 65-key AKSHAR5 block boundary test (blocks 0 and 1) + synthetic emoji fallback
        fs::path b65Tsv = tmpRoot / "b65_packed.tsv";
        fs::path b65Bin = tmpData / "akshar" / "dicts" / "gu.bin";
        {
            std::ofstream f(b65Tsv);
            for (int i = 0; i < 65; ++i) {
                f << "k" << (i < 10 ? "0" : "") << i << "\tक" << i << '\x1f' << (1000 - i) << "\n";
            }
            // Add duplicate candidate on single line to confirm compiler dedup + total_entries cap
            f << "dupkey\tभारत" << '\x1f' << "100" << '\x1e' << "भारत" << '\x1f' << "200\n";
            // Verify AKSHAR5 stores exact per-key top_freq (not global max freq of shared word)
            f << "pk_low\tसमान" << '\x1f' << "60\n";
            f << "pk_high\tसमान" << '\x1f' << "500\n";
            f << "pk_mid\tअन्य" << '\x1f' << "200\n";
            // Verify AKSHAR5 stores quantized per-candidate log-frequency
            f << "scorekey\tअन्य" << '\x1f' << "50000" << '\x1e' << "समान" << '\x1f' << "50\n";
        }
        std::string b65Cmd = "\"" + compiler.string() + "\" \"" + b65Tsv.string() + "\" \"" + b65Bin.string() + "\" >/dev/null 2>&1";
        check(std::system(b65Cmd.c_str()) == 0, "compile 65-key AKSHAR5 gu.bin");

        fs::create_directories(tmpData / "akshar" / "emoji");
        fs::path emHiTsv = tmpRoot / "em_hi.tsv";
        fs::path emEnTsv = tmpRoot / "em_en.tsv";
        {
            std::ofstream f(emHiTsv);
            f << "नमस्ते\t🙏" << '\x1f' << "100\n";
            f << "खुश\t😀" << '\x1f' << "100" << '\x1e' << "😊" << '\x1f' << "90\n";
        }
        {
            std::ofstream f(emEnTsv);
            f << "namaste\t🙏" << '\x1f' << "100" << '\x1e' << "🙌" << '\x1f' << "80\n";
            f << "happy\t😀" << '\x1f' << "100\n";
        }
        check(std::system(("\"" + compiler.string() + "\" \"" + emHiTsv.string() + "\" \"" + (tmpData / "akshar" / "emoji" / "emoji_hi.bin").string() + "\" >/dev/null 2>&1").c_str()) == 0,
              "compile synthetic emoji_hi.bin");
        check(std::system(("\"" + compiler.string() + "\" \"" + emEnTsv.string() + "\" \"" + (tmpData / "akshar" / "emoji" / "emoji_en.bin").string() + "\" >/dev/null 2>&1").c_str()) == 0,
              "compile synthetic emoji_en.bin");

        AksharEngine *eng = akshar_engine_create(tmpDb.c_str());
        check(eng != nullptr, "orch engine create scope 2");

        check(akshar_dictionary_is_loaded_for_lang(eng, "mr"), "mr.bin auto-loaded lazily");
        check(!akshar_dictionary_is_loaded_for_lang(eng, "bn"), "bn has no binary dict");
        check(!akshar_dictionary_is_loaded(eng), "hi unaffected by mr.bin");

        AksharCandidates *mrRes = akshar_dictionary_lookup(eng, "mr", "namaskar", 5);
        check(mrRes != nullptr && mrRes->count == 1 && std::string(mrRes->items[0]) == "नमस्कार",
              "mr.bin lookup returns नमस्कार");
        akshar_free_candidates(mrRes);

        AksharCandidates *k64Res = akshar_dictionary_lookup(eng, "gu", "k64", 5);
        check(k64Res != nullptr && k64Res->count == 1 && std::string(k64Res->items[0]) == "क64",
              "65-key AKSHAR5 block 1 lookup");
        akshar_free_candidates(k64Res);

        AksharCandidates *dupRes = akshar_dictionary_lookup(eng, "gu", "dupkey", 5);
        check(dupRes != nullptr && dupRes->count == 1 && std::string(dupRes->items[0]) == "भारत",
              "compiler deduplicates single-line duplicate candidate");
        akshar_free_candidates(dupRes);

        // Verify per-key exact top frequency ranking and quantized per-candidate log-freq in AKSHAR5
        akshar::DictionaryTrie guTrie(/*autoLoad=*/false, "gu");
        check(guTrie.loadBinary(b65Bin.string()), "load gu.bin directly for predict test");
        check(guTrie.binaryWordCount() > 0, "binaryWordCount reports unique words");
        auto pkPreds = guTrie.predict("gu", "pk_", 5);
        check(pkPreds.size() == 3 && pkPreds[0].first == "pk_high" &&
              pkPreds[1].first == "pk_mid" && pkPreds[2].first == "pk_low",
              "AKSHAR5 predict ranks keys by exact per-key top_freq");
        std::vector<akshar::DictScoredCandidate> scored;
        check(guTrie.lookupScored("gu", "scorekey", scored) && scored.size() == 2,
              "lookupScored returns 2 entries for scorekey");
        check(scored[0].text == "अन्य" && scored[1].text == "समान" && scored[0].normFreq > scored[1].normFreq,
              "AKSHAR5 lookupScored preserves quantized log-frequency order");

        // Emoji native lookup + punctuation/whitespace normalization + en fallback + dedup + cap
        AksharCandidates *emHi = akshar_get_emoji_suggestions(eng, "hi", "  नमस्ते! ", 5);
        check(emHi != nullptr && emHi->count == 1 && std::string(emHi->items[0]) == "🙏",
              "emoji native lookup normalizes whitespace/punctuation");
        akshar_free_candidates(emHi);

        AksharCandidates *emFb = akshar_get_emoji_suggestions(eng, "hi", "  HAPPY! ", 5);
        check(emFb != nullptr && emFb->count == 1 && std::string(emFb->items[0]) == "😀",
              "emoji falls back to emoji_en.bin");
        akshar_free_candidates(emFb);

        AksharCandidates *emCap = akshar_get_emoji_suggestions(eng, "hi", "खुश", 1);
        check(emCap != nullptr && emCap->count == 1, "emoji respects max_candidates=1");
        akshar_free_candidates(emCap);

        AksharLanguageStatus st{};
        check(akshar_get_pillar_status(eng, "mr", &st) && st.dict.state == AKSHAR_PILLAR_READY,
              "mr dict ready with mr.bin");
        check(akshar_get_pillar_status(eng, "bn", &st) && st.ai.state == AKSHAR_PILLAR_BASIC,
              "bn ai basic with multilingual.onnx present");

        AksharLanguageMetrics hiM{}, mrM{}, enM{};
        check(akshar_get_language_metrics(eng, "hi", &hiM) &&
              hiM.rule_detail_tier == 3 && hiM.has_native_digits == 1 && hiM.emoji_tier == 2,
              "hi language metrics");
        check(akshar_get_language_metrics(eng, "mr", &mrM) &&
              mrM.rule_detail_tier == 1 && mrM.dict_is_binary == 1 && mrM.dict_word_count > 0,
              "mr language metrics");
        check(akshar_get_language_metrics(eng, "en", &enM) &&
              enM.rule_detail_tier == 0 && enM.has_native_digits == 0 && enM.google_supported == 0,
              "en language metrics");

        // Weighted ranking + consensus bonus + locked_first pinning
        const char *googleItems[] = {"अन्य", "नमस्ते"};
        AksharRankedCandidates *rk = akshar_rank_candidates_for_word(
            eng, "mr", "namaskar", false, true, false, googleItems, 2, nullptr, 5);
        check(rk != nullptr && rk->count >= 2, "ranked candidates returned");
        check(std::string(rk->items[0].text) == "नमस्कार" && std::string(rk->items[0].primary_source) == "dict",
              "weighted scorer puts dict top candidate first");
        akshar_free_ranked_candidates(rk);

        const char *googleAgree[] = {"नमस्कार", "अन्य"};
        AksharRankedCandidates *rkAgree = akshar_rank_candidates_for_word(
            eng, "mr", "namaskar", false, true, false, googleAgree, 2, "अन्य", 5);
        check(rkAgree != nullptr && rkAgree->count == 2 && std::string(rkAgree->items[0].text) == "अन्य",
              "locked_first pins #1 candidate during async Google arrival");
        check(std::string(rkAgree->items[1].text) == "नमस्कार" && rkAgree->items[1].agree_count == 2 &&
              std::string(rkAgree->items[1].primary_source) == "dict",
              "consensus counts distinct proposing pillars and keeps highest-weight badge");
        akshar_free_ranked_candidates(rkAgree);

        akshar_engine_destroy(eng);
    }

    restoreEnv("HOME", savedHome);
    restoreEnv("XDG_DATA_HOME", savedXdg);
    restoreEnv("AKSHAR_DICT_PATH", savedDict);
    fs::remove_all(tmpRoot);
}

int main() {
    testJsonUtil();
    testHindiRules();
    testCache();
    testDictionaryAndLanguages();
    testCEngineApi();
    testOrchestratorAndPillarStatus();
    std::cout << "ALL_CORE_TESTS_PASSED\n";
    return 0;
}
