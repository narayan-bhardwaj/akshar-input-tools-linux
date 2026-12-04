#ifndef AKSHAR_H
#define AKSHAR_H

#include <stddef.h>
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
 * Load MARISA trie dictionary file (e.g. hindi_dict.bin) into Pillar 2.
 * If bin_path is NULL, automatically searches standard paths (~/.local/share/akshar, etc.).
 */
bool akshar_dictionary_load_binary(AksharEngine *engine, const char *bin_path);

/**
 * Returns true if the 2.4 Lakh word MARISA Trie is active and loaded.
 */
bool akshar_dictionary_is_loaded(AksharEngine *engine);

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
 * Free memory allocated for AksharCandidates.
 */
void akshar_free_candidates(AksharCandidates *candidates);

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
