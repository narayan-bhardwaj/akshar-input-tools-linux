#ifndef AKSHAR_H
#define AKSHAR_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Opaque handle for the core transliteration engine
typedef struct AksharEngine AksharEngine;

// Candidate list returned by transliteration query
typedef struct AksharCandidates {
    char **items;
    size_t count;
} AksharCandidates;

// Callback signature for async transliteration queries
typedef void (*AksharCallback)(AksharCandidates *candidates, void *user_data);

// Language definition struct
typedef struct AksharLanguage {
    const char *id;        // e.g. "hi-t-i0-und"
    const char *code;      // e.g. "hi"
    const char *name;      // e.g. "Hindi (हिंदी)"
} AksharLanguage;

// Readiness level for each transliteration pillar
typedef enum AksharPillarState {
    AKSHAR_PILLAR_MISSING = 0,
    AKSHAR_PILLAR_BASIC   = 1,
    AKSHAR_PILLAR_READY   = 2
} AksharPillarState;

// Static status descriptor for a single pillar (do not free detail)
typedef struct AksharPillarInfo {
    AksharPillarState state;
    const char *detail;
} AksharPillarInfo;

// Runtime 5-pillar readiness status for a language (do not free strings)
typedef struct AksharLanguageStatus {
    const char *lang_code;
    AksharPillarInfo cache;
    AksharPillarInfo dict;
    AksharPillarInfo rules;
    AksharPillarInfo google;
    AksharPillarInfo ai;
} AksharLanguageStatus;

// Per-language quantitative metrics used to compute Language Readiness Score
typedef struct AksharLanguageMetrics {
    uint32_t cache_word_count;   // SQLite rows stored for this language
    uint32_t dict_word_count;    // Unique words (AKSHAR5) or fallback lexicon key count
    uint8_t dict_is_binary;      // 1 if AKSHAR5 binary dictionary loaded, else 0
    uint8_t rule_detail_tier;    // 0=none, 1=native digits only, 2=basic phonetic, 3=full rules
    uint8_t google_supported;    // 1 if supported & fetcher ready
    uint8_t ai_tier;             // 0=none, 1=model stub present, 2=small LLM, 3=full LLM
    uint8_t emoji_tier;          // 0=none, 1=curated starter TSV, 2=full Unicode CLDR
    uint8_t has_native_digits;   // 1 if language has native digit mapping
} AksharLanguageMetrics;

// Ranked candidate with highest-weight source badge and pillar agreement count (score kept internal)
typedef struct AksharRankedCandidate {
    char *text;
    char *primary_source;        // "recent", "dict", "rule", "google", or "ai"
    uint32_t agree_count;        // Number of distinct pillars proposing this word
} AksharRankedCandidate;

typedef struct AksharRankedCandidates {
    AksharRankedCandidate *items;
    size_t count;
} AksharRankedCandidates;

/**
 * Initialize a new AksharEngine instance.
 * @param custom_db_path Optional path to custom sqlite3 database.
 *                       If NULL, defaults to ~/.cache/akshar-input-tools/cache.sqlite3
 * @return AksharEngine* pointer, or NULL on failure.
 */
AksharEngine *akshar_engine_create(const char *custom_db_path);

/**
 * Destroy and free an AksharEngine instance.
 */
void akshar_engine_destroy(AksharEngine *engine);

/**
 * Transliterate purely using algorithmic Barahkhadi phonetic rules (Pillar 1).
 * 100% pure rule state machine with 0 manual whole-word mappings.
 * Caller MUST free the returned structure using akshar_free_candidates().
 */
AksharCandidates *akshar_transliterate_rules(AksharEngine *engine,
                                            const char *lang_code,
                                            const char *word,
                                            int max_candidates);

/**
 * Query the Trie-based in-memory Dictionary (Pillar 2).
 * Fast O(L) prefix tree lookup.
 * Caller MUST free the returned structure using akshar_free_candidates().
 */
AksharCandidates *akshar_dictionary_lookup(AksharEngine *engine,
                                          const char *lang_code,
                                          const char *word,
                                          int max_candidates);

/**
 * Load an external TSV lexicon / dictionary file into the Trie Dictionary (Pillar 2).
 */
bool akshar_dictionary_load_file(AksharEngine *engine,
                                 const char *lang_code,
                                 const char *file_path);

/**
 * Load MARISA trie dictionary file (e.g. hi.bin; legacy hindi_dict.bin also searched) into Pillar 2.
 * If bin_path is NULL, automatically searches standard paths (~/.local/share/akshar, etc.).
 */
bool akshar_dictionary_load_binary(AksharEngine *engine, const char *bin_path);

/**
 * Returns true if an AKSHAR5 MARISA Trie binary dictionary is loaded for Hindi.
 */
bool akshar_dictionary_is_loaded(AksharEngine *engine);

/**
 * Load a MARISA trie dictionary file for a specific language code (e.g. "hi", "mr", "ur").
 * If bin_path is NULL or empty, searches standard per-language pack paths.
 */
bool akshar_dictionary_load_binary_for_lang(AksharEngine *engine,
                                            const char *lang_code,
                                            const char *bin_path);

/**
 * Returns true if a MARISA trie dictionary is loaded for the specified language code.
 */
bool akshar_dictionary_is_loaded_for_lang(AksharEngine *engine,
                                          const char *lang_code);

/**
 * Populate runtime 5-pillar readiness status for the specified language code.
 * Returned string pointers inside out_status are static literals (do not free).
 * @return true if out_status was populated for a valid supported language.
 */
bool akshar_get_pillar_status(AksharEngine *engine,
                              const char *lang_code,
                              AksharLanguageStatus *out_status);

/**
 * Populate quantitative per-language pillar metrics for Language Readiness Score calculation.
 */
bool akshar_get_language_metrics(AksharEngine *engine,
                                 const char *lang_code,
                                 AksharLanguageMetrics *out_metrics);

/**
 * Rank candidates for a word using weighted multi-pillar frequency scoring + consensus bonus.
 * When locked_first is non-empty (e.g. during async Google API arrival), that candidate stays
 * pinned at index 0 while indices 1..N-1 are ranked. Caller must free with akshar_free_ranked_candidates().
 */
AksharRankedCandidates *akshar_rank_candidates_for_word(AksharEngine *engine,
                                                        const char *lang_code,
                                                        const char *word,
                                                        bool use_cache,
                                                        bool use_dict,
                                                        bool use_rules,
                                                        const char *const *google_items,
                                                        size_t google_count,
                                                        const char *locked_first,
                                                        int max_candidates);

void akshar_free_ranked_candidates(AksharRankedCandidates *candidates);

/**
 * Unified offline transliteration (Pillar 2 Dictionary Trie + Pillar 1 Pure Rules).
 * Runs with 0ms latency directly on the local CPU (no network, no delays).
 * Caller MUST free the returned structure using akshar_free_candidates().
 *
 * @param engine Pointer to AksharEngine instance
 * @param lang_code Language code (e.g. "hi", "mr", "gu", etc.)
 * @param word Raw English input word (e.g. "namaste")
 * @param max_candidates Maximum number of candidates to return (e.g. 3-5)
 * @return AksharCandidates* or NULL on error.
 */
AksharCandidates *akshar_transliterate_barahkhadi(AksharEngine *engine,
                                                 const char *lang_code,
                                                 const char *word,
                                                 int max_candidates);

/**
 * Query the local SQLite cache for previously learned or cached candidates (Pillar 3).
 * Returns instantly (0ms latency).
 * Caller MUST free the returned structure using akshar_free_candidates().
 */
AksharCandidates *akshar_get_cached_candidates(AksharEngine *engine,
                                               const char *lang_code,
                                               const char *word,
                                               int max_candidates);

/**
 * Query the Google Input Tools API synchronously (Pillar 4).
 * Checks local cache first; if not present, queries Google network endpoint.
 *
 * @param engine Pointer to AksharEngine instance
 * @param lang_code Language code or ID
 * @param word Raw English input word
 * @param max_candidates Maximum number of candidates
 * @return AksharCandidates* or NULL on error.
 */
AksharCandidates *akshar_fetch_google_api(AksharEngine *engine,
                                         const char *lang_code,
                                         const char *word,
                                         int max_candidates);

/**
 * Query Google Input Tools API asynchronously on a background worker thread.
 * Invokes callback when results arrive.
 *
 * @param engine Pointer to AksharEngine instance
 * @param lang_code Language code
 * @param word Raw input word
 * @param max_candidates Maximum candidates
 * @param callback Callback invoked on worker thread with results
 * @param user_data Arbitrary pointer forwarded to callback
 */
void akshar_fetch_google_api_async(AksharEngine *engine,
                                   const char *lang_code,
                                   const char *word,
                                   int max_candidates,
                                   AksharCallback callback,
                                   void *user_data);

/**
 * Transliterate a word synchronously (Cache -> Dictionary Trie + Pure Rules + Google API fallback).
 * Caller MUST free the returned structure using akshar_free_candidates().
 */
AksharCandidates *akshar_transliterate_sync(AksharEngine *engine,
                                           const char *lang_code,
                                           const char *word,
                                           int max_candidates);

/**
 * Transliterate a word asynchronously on a background worker thread.
 * Invokes callback on completion with the candidates.
 */
void akshar_transliterate_async(AksharEngine *engine,
                               const char *lang_code,
                               const char *word,
                               int max_candidates,
                               AksharCallback callback,
                               void *user_data);

/**
 * Learn/record a word selection to cache (Pillar 3).
 * Increases hit count or inserts the chosen transliteration at the top.
 */
void akshar_learn_word(AksharEngine *engine,
                      const char *lang_code,
                      const char *word,
                      const char *chosen_candidate);

/**
 * Clear all learned recents and cached suggestions from the shared SQLite cache.
 * Safe to invoke while other Akshar processes (e.g. Fcitx 5 daemon) have the DB open.
 * @return true if the cache table was cleared successfully.
 */
bool akshar_clear_cache(AksharEngine *engine);

/**
 * Free memory allocated for AksharCandidates.
 */
void akshar_free_candidates(AksharCandidates *candidates);

/**
 * Query per-language emoji dictionary (AKSHAR5 emoji_<code>.bin with emoji_en.bin fallback).
 * Returns instant offline emoji suggestions for a Roman or native word.
 * Always returns a non-NULL AksharCandidates* (empty struct on invalid/empty input or max_candidates <= 0,
 * unless memory allocation fails).
 * Caller MUST free the returned structure using akshar_free_candidates().
 */
AksharCandidates *akshar_get_emoji_suggestions(AksharEngine *engine,
                                               const char *lang_code,
                                               const char *word,
                                               int max_candidates);

/**
 * Get the list of all supported Indic languages.
 * @param count Output parameter receiving the number of languages.
 * @return Array of AksharLanguage structs (statically allocated, do not free).
 */
const AksharLanguage *akshar_get_supported_languages(size_t *count);

#ifdef __cplusplus
}
#endif

#endif // AKSHAR_H
