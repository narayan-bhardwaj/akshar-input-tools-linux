#ifndef CORE_LEXICONS_HI_LEXICON_H
#define CORE_LEXICONS_HI_LEXICON_H

namespace akshar {
class DictionaryTrie;
}

namespace akshar::lexicons {

/**
 * Load the bundled 583-word Hindi fallback lexicon into a DictionaryTrie.
 */
void loadHindiFallbackLexicon(DictionaryTrie &dict);

} // namespace akshar::lexicons

#endif // CORE_LEXICONS_HI_LEXICON_H
