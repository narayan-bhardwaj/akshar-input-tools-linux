#include "akshar_state.h"
#include "akshar_engine.h"
#include <fcitx/inputpanel.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/keysymgen.h>
#include <cctype>
#include <iostream>
#include <algorithm>

namespace akshar {

static bool isAllAscii(const std::string &s) {
    for (unsigned char c : s) {
        if (c >= 0x80) return false;
    }
    return true;
}

static bool isDisallowedCandidate(const std::string &cand, const std::string &inputBuf) {
    if (cand.empty()) return true;
    if (!isAllAscii(cand)) return false;
    bool candAllDigits = std::all_of(cand.begin(), cand.end(),
                                     [](unsigned char c) { return std::isdigit(c); });
    bool bufAllDigits = !inputBuf.empty() && std::all_of(inputBuf.begin(), inputBuf.end(),
                                                         [](unsigned char c) { return std::isdigit(c); });
    return !(candAllDigits && bufAllDigits);
}

AksharCandidateWord::AksharCandidateWord(AksharState *state, std::string text, std::string comment, std::string label)
    : state_(state), textStr_(std::move(text)) {
    setText(fcitx::Text(textStr_));
    if (!comment.empty()) {
        setComment(fcitx::Text(comment));
    }
    if (!label.empty()) {
        setCustomLabel(fcitx::Text(label));
    }
}

void AksharCandidateWord::select(fcitx::InputContext *inputContext) const {
    inputContext->commitString(textStr_ + " ");
    state_->reset();
}

AksharState::AksharState(AksharEngine *engine, fcitx::InputContext *ic)
    : engine_(engine),
      ic_(ic),
      buffer_(""),
      currentLang_("hi"),
      requestSeq_(0),
      isEnabled_(true) {}

AksharState::~AksharState() = default;

void AksharState::reset() {
    buffer_.clear();
    cacheCandidates_.clear();
    dictCandidates_.clear();
    ruleCandidates_.clear();
    currentCandidates_.clear();
    requestSeq_++;

    if (ic_) {
        ic_->inputPanel().reset();
        ic_->updatePreedit();
        ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
    }
}

void AksharState::commitSelected(const std::string &trailing) {
    if (buffer_.empty()) {
        reset();
        return;
    }

    std::string chosen = buffer_;
    bool hasChosenCandidate = false;
    auto candList = ic_->inputPanel().candidateList();
    if (candList && candList->size() > 0) {
        int cursorIdx = candList->cursorIndex();
        if (cursorIdx >= 0 && cursorIdx < static_cast<int>(currentCandidates_.size())) {
            chosen = currentCandidates_[cursorIdx];
            hasChosenCandidate = true;
        } else if (!currentCandidates_.empty()) {
            chosen = currentCandidates_[0];
            hasChosenCandidate = true;
        }
    } else if (!currentCandidates_.empty()) {
        chosen = currentCandidates_[0];
        hasChosenCandidate = true;
    }

    if (hasChosenCandidate && chosen != buffer_ && !isAllAscii(chosen)) {
        akshar_learn_word(engine_->rawCore(), currentLang_.c_str(), buffer_.c_str(), chosen.c_str());
    }

    ic_->commitString(chosen + trailing);
    reset();
}

void AksharState::commitCandidate(size_t index, const std::string &trailing) {
    if (index < currentCandidates_.size()) {
        std::string chosen = currentCandidates_[index];
        if (chosen != buffer_ && !isAllAscii(chosen)) {
            akshar_learn_word(engine_->rawCore(), currentLang_.c_str(), buffer_.c_str(), chosen.c_str());
        }
        ic_->commitString(chosen + trailing);
    } else {
        ic_->commitString(buffer_ + trailing);
    }
    reset();
}

void AksharState::setCandidates(const std::vector<std::string> &cacheCandidates,
                                const std::vector<std::string> &dictCandidates,
                                const std::vector<std::string> &ruleCandidates,
                                const std::vector<std::string> &googleCandidates) {
    cacheCandidates_ = cacheCandidates;
    dictCandidates_ = dictCandidates;
    ruleCandidates_ = ruleCandidates;
    currentCandidates_.clear();

    auto candList = std::make_unique<fcitx::CommonCandidateList>();
    candList->setLayoutHint(fcitx::CandidateLayoutHint::Vertical);
    candList->setPageSize(10);
    candList->setLabels({"1.   ", "2.   ", "3.   ", "4.   ", "5.   ", "6.   ", "7.   ", "8.   ", "9.   ", "0.   "});

    auto appendCandidates = [&](const std::vector<std::string> &sourceList) {
        for (const auto &candText : sourceList) {
            if (isDisallowedCandidate(candText, buffer_)) {
                continue;
            }
            if (std::find(currentCandidates_.begin(), currentCandidates_.end(), candText) == currentCandidates_.end()) {
                currentCandidates_.push_back(candText);
                size_t idx = currentCandidates_.size();
                std::string label = (idx <= 9) ? (std::to_string(idx) + ".   ") : "0.   ";
                candList->append(std::make_unique<AksharCandidateWord>(this, candText, "", label));
            }
        }
    };

    // 1. Recents (Pillar 3: SQLite Cache / Learned History)
    appendCandidates(cacheCandidates);
    // 2. Trie Dictionary (Pillar 2: 2.4 Lakh Word MARISA Trie)
    appendCandidates(dictCandidates);
    // 3. Algorithmic Rules (Pillar 1: Pure Barahkhadi Rules)
    appendCandidates(ruleCandidates);
    // 4. Google API (Pillar 4: Cloud Network API)
    appendCandidates(googleCandidates);

    if (!currentCandidates_.empty()) {
        candList->setGlobalCursorIndex(0);
    }

    ic_->inputPanel().setCandidateList(std::move(candList));
    ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
}

struct AsyncContext {
    AksharState *state;
    AksharEngine *engine;
    std::string word;
    std::string lang;
    uint64_t seq;
};

static void on_async_google_candidates(AksharCandidates *res, void *user_data) {
    auto *ctx = static_cast<AsyncContext *>(user_data);
    std::vector<std::string> results;
    if (res) {
        for (size_t i = 0; i < res->count; ++i) {
            results.push_back(res->items[i]);
        }
        akshar_free_candidates(res);
    }

    ctx->engine->instance()->eventDispatcher().schedule([ctx, results]() {
        if (ctx->seq == ctx->state->requestSeq() && ctx->word == ctx->state->buffer()) {
            if (!results.empty()) {
                ctx->state->setCandidates(ctx->state->cacheCandidates(),
                                          ctx->state->dictCandidates(),
                                          ctx->state->ruleCandidates(),
                                          results);
            }
        }
        delete ctx;
    });
}

void AksharState::updateUI() {
    if (buffer_.empty()) {
        reset();
        return;
    }

    fcitx::Text preedit(buffer_, fcitx::TextFormatFlag::Underline);
    ic_->inputPanel().setPreedit(preedit);
    ic_->updatePreedit();

    // 1. Recents (Pillar 3: SQLite Cache)
    AksharCandidates *cacheRes = akshar_get_cached_candidates(engine_->rawCore(), currentLang_.c_str(), buffer_.c_str(), 4);
    std::vector<std::string> cacheCands;
    if (cacheRes) {
        for (size_t i = 0; i < cacheRes->count; ++i) {
            cacheCands.push_back(cacheRes->items[i]);
        }
        akshar_free_candidates(cacheRes);
    }

    // 2. Trie Dictionary (Pillar 2: 2.4 Lakh Word MARISA Trie)
    AksharCandidates *dictRes = akshar_dictionary_lookup(engine_->rawCore(), currentLang_.c_str(), buffer_.c_str(), 10);
    std::vector<std::string> dictCands;
    if (dictRes) {
        for (size_t i = 0; i < dictRes->count; ++i) {
            dictCands.push_back(dictRes->items[i]);
        }
        akshar_free_candidates(dictRes);
    }

    // 3. Pure Algorithmic Rules (Pillar 1: Barahkhadi)
    AksharCandidates *ruleRes = akshar_transliterate_rules(engine_->rawCore(), currentLang_.c_str(), buffer_.c_str(), 10);
    std::vector<std::string> ruleCands;
    if (ruleRes) {
        for (size_t i = 0; i < ruleRes->count; ++i) {
            ruleCands.push_back(ruleRes->items[i]);
        }
        akshar_free_candidates(ruleRes);
    }

    setCandidates(cacheCands, dictCands, ruleCands, {});

    // 4. Asynchronously fetch Google API suggestions in background (Pillar 4)
    auto *ctx = new AsyncContext{this, engine_, buffer_, currentLang_, requestSeq_};
    akshar_fetch_google_api_async(engine_->rawCore(), currentLang_.c_str(), buffer_.c_str(), 10, on_async_google_candidates, ctx);
}

static bool isWordKey(const fcitx::Key &key) {
    if (key.isModifier()) {
        return false;
    }
    if (key.states().test(fcitx::KeyState::Ctrl) ||
        key.states().test(fcitx::KeyState::Alt) ||
        key.states().test(fcitx::KeyState::Super)) {
        return false;
    }
    return (key.sym() >= 'a' && key.sym() <= 'z') ||
           (key.sym() >= 'A' && key.sym() <= 'Z') ||
           key.sym() == '_' || key.sym() == '\'';
}

static bool isDigitKey(const fcitx::Key &key) {
    if (key.isModifier()) return false;
    if (key.states().test(fcitx::KeyState::Ctrl) ||
        key.states().test(fcitx::KeyState::Alt) ||
        key.states().test(fcitx::KeyState::Super)) {
        return false;
    }
    return (key.sym() >= '0' && key.sym() <= '9') ||
           (key.sym() >= FcitxKey_KP_0 && key.sym() <= FcitxKey_KP_9);
}

static char getDigitChar(const fcitx::Key &key) {
    if (key.sym() >= '0' && key.sym() <= '9') {
        return static_cast<char>(key.sym());
    }
    if (key.sym() >= FcitxKey_KP_0 && key.sym() <= FcitxKey_KP_9) {
        return static_cast<char>('0' + (key.sym() - FcitxKey_KP_0));
    }
    return '0';
}

void AksharState::keyEvent(const fcitx::InputMethodEntry &entry, fcitx::KeyEvent &keyEvent) {
    if (keyEvent.isRelease()) {
        return;
    }

    const auto &key = keyEvent.key();

    // Check Ctrl+G or F12 toggle shortcut
    bool isCtrl = key.states().test(fcitx::KeyState::Ctrl);
    if ((isCtrl && (key.sym() == FcitxKey_g || key.sym() == FcitxKey_G)) || key.sym() == FcitxKey_F12) {
        isEnabled_ = !isEnabled_;
        reset();
        keyEvent.filterAndAccept();
        return;
    }

    if (!isEnabled_) {
        return;
    }

    if (key.isModifier()) {
        return;
    }

    bool hasCtrlAltSuper = key.states().test(fcitx::KeyState::Ctrl) ||
                           key.states().test(fcitx::KeyState::Alt) ||
                           key.states().test(fcitx::KeyState::Super);
    if (hasCtrlAltSuper) {
        if (!buffer_.empty()) {
            commitSelected("");
        }
        return;
    }

    // When buffer is empty
    if (buffer_.empty()) {
        if (isWordKey(key)) {
            currentLang_ = AksharEngine::getGoogleLangCode(entry.uniqueName(), entry.languageCode());
            char ch = static_cast<char>(std::tolower(static_cast<int>(key.sym())));
            buffer_ += ch;
            requestSeq_++;
            updateUI();
            keyEvent.filterAndAccept();
            return;
        }
        if (isDigitKey(key)) {
            currentLang_ = AksharEngine::getGoogleLangCode(entry.uniqueName(), entry.languageCode());
            char ch = getDigitChar(key);
            buffer_ += ch;
            requestSeq_++;
            updateUI();
            keyEvent.filterAndAccept();
            return;
        }
        return;
    }

    // When buffer is NOT empty
    bool isNumericBuffer = !buffer_.empty() && std::all_of(buffer_.begin(), buffer_.end(), ::isdigit);

    // If buffer is purely numeric and user types another digit, append to number buffer
    if (isNumericBuffer && isDigitKey(key)) {
        char ch = getDigitChar(key);
        buffer_ += ch;
        requestSeq_++;
        updateUI();
        keyEvent.filterAndAccept();
        return;
    }

    // 1. Backspace: delete last character
    if (key.check(FcitxKey_BackSpace)) {
        buffer_.pop_back();
        requestSeq_++;
        if (buffer_.empty()) {
            reset();
        } else {
            updateUI();
        }
        keyEvent.filterAndAccept();
        return;
    }

    // 2. Escape: dismiss suggestions and commit raw English buffer + trailing space (without storing in recents)
    if (key.check(FcitxKey_Escape)) {
        ic_->commitString(buffer_ + " ");
        reset();
        keyEvent.filterAndAccept();
        return;
    }

    // 3. Space: commit currently selected candidate (or #1) + space
    if (key.check(FcitxKey_space)) {
        commitSelected(" ");
        keyEvent.filterAndAccept();
        return;
    }

    // 4. Enter / KP_Enter: commit currently selected candidate
    if (key.check(FcitxKey_Return) || key.check(FcitxKey_KP_Enter)) {
        commitSelected("");
        keyEvent.filterAndAccept();
        return;
    }

    // 5. Number keys 1-9 and 0: select corresponding candidate directly + space
    if (!isNumericBuffer) {
        int digitSel = key.digitSelection();
        if (digitSel >= 0 && digitSel < static_cast<int>(currentCandidates_.size())) {
            commitCandidate(digitSel, " ");
            keyEvent.filterAndAccept();
            return;
        }
        if ((key.check(FcitxKey_0) || key.check(FcitxKey_KP_0)) && currentCandidates_.size() >= 10) {
            commitCandidate(9, " ");
            keyEvent.filterAndAccept();
            return;
        }
    }

    // 6. Arrow Down: navigate down suggestions
    if (key.check(FcitxKey_Down)) {
        auto candList = ic_->inputPanel().candidateList();
        if (candList) {
            if (auto *movable = candList->toCursorMovable()) {
                movable->nextCandidate();
                ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
                keyEvent.filterAndAccept();
                return;
            }
        }
    }

    // 7. Arrow Up: navigate up suggestions
    if (key.check(FcitxKey_Up)) {
        auto candList = ic_->inputPanel().candidateList();
        if (candList) {
            if (auto *movable = candList->toCursorMovable()) {
                movable->prevCandidate();
                ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
                keyEvent.filterAndAccept();
                return;
            }
        }
    }

    // 8. Word characters: a-z, A-Z, _, '
    if (isWordKey(key)) {
        char ch = static_cast<char>(std::tolower(static_cast<int>(key.sym())));
        buffer_ += ch;
        requestSeq_++;
        updateUI();
        keyEvent.filterAndAccept();
        return;
    }

    // 9. Other keys (punctuation, symbols, tab, etc.)
    commitSelected("");
}

} // namespace akshar
