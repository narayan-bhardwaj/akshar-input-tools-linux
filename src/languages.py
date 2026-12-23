"""
Supported 24-language metadata and Google Input Tools coverage set.
Keep this table in exact parity with core/src/languages.cpp.
"""

LANGUAGES = [
    {"id": "hi-t-i0-und",  "code": "hi",  "name": "Hindi (हिंदी)",               "native_name": "हिंदी",       "short": "HI"},
    {"id": "as-t-i0-und",  "code": "as",  "name": "Assamese (অসমীয়া)",          "native_name": "অসমীয়া",    "short": "AS"},
    {"id": "bn-t-i0-und",  "code": "bn",  "name": "Bengali (বাংলা)",             "native_name": "বাংলা",      "short": "BN"},
    {"id": "brx-t-i0-und", "code": "brx", "name": "Bodo (बड़ो)",                 "native_name": "बड़ो",        "short": "BRX"},
    {"id": "doi-t-i0-und", "code": "doi", "name": "Dogri (डोगरी)",               "native_name": "डोगरी",      "short": "DOI"},
    {"id": "en-t-i0-und",  "code": "en",  "name": "English (English)",           "native_name": "English",     "short": "EN"},
    {"id": "gu-t-i0-und",  "code": "gu",  "name": "Gujarati (ગુજરાતી)",          "native_name": "ગુજરાતી",    "short": "GU"},
    {"id": "kn-t-i0-und",  "code": "kn",  "name": "Kannada (ಕನ್ನಡ)",             "native_name": "ಕನ್ನಡ",      "short": "KN"},
    {"id": "ks-t-i0-und",  "code": "ks",  "name": "Kashmiri (کٲشُر)",            "native_name": "کٲشُر",      "short": "KS"},
    {"id": "gom-t-i0-und", "code": "gom", "name": "Konkani (कोंकणी)",            "native_name": "कोंकणी",     "short": "GOM"},
    {"id": "mai-t-i0-und", "code": "mai", "name": "Maithili (मैथिली)",           "native_name": "मैथिली",     "short": "MAI"},
    {"id": "ml-t-i0-und",  "code": "ml",  "name": "Malayalam (മലയാളം)",          "native_name": "മലയാളം",     "short": "ML"},
    {"id": "mni-t-i0-und", "code": "mni", "name": "Manipuri / Meitei (মৈতৈলোন্)", "native_name": "মৈতৈলোন্",   "short": "MNI"},
    {"id": "mr-t-i0-und",  "code": "mr",  "name": "Marathi (मराठी)",             "native_name": "मराठी",      "short": "MR"},
    {"id": "ne-t-i0-und",  "code": "ne",  "name": "Nepali (नेपाली)",             "native_name": "नेपाली",     "short": "NE"},
    {"id": "or-t-i0-und",  "code": "or",  "name": "Odia (ଓଡ଼ିଆ)",                "native_name": "ଓଡ଼ିଆ",       "short": "OR"},
    {"id": "pa-t-i0-und",  "code": "pa",  "name": "Punjabi (ਪੰਜਾਬੀ)",            "native_name": "ਪੰਜਾਬੀ",     "short": "PA"},
    {"id": "sa-t-i0-und",  "code": "sa",  "name": "Sanskrit (संस्कृतम्)",        "native_name": "संस्कृतम्",  "short": "SA"},
    {"id": "sat-t-i0-und", "code": "sat", "name": "Santali (ᱥᱟᱱᱛᱟᱲᱤ)",          "native_name": "ᱥᱟᱱᱛᱟᱲᱤ",    "short": "SAT"},
    {"id": "sd-t-i0-und",  "code": "sd",  "name": "Sindhi (سنڌي)",               "native_name": "سنڌي",       "short": "SD"},
    {"id": "si-t-i0-und",  "code": "si",  "name": "Sinhala (සිංහල)",             "native_name": "සිංහල",      "short": "SI"},
    {"id": "ta-t-i0-und",  "code": "ta",  "name": "Tamil (தமிழ்)",               "native_name": "தமிழ்",      "short": "TA"},
    {"id": "te-t-i0-und",  "code": "te",  "name": "Telugu (తెలుగు)",             "native_name": "తెలుగు",     "short": "TE"},
    {"id": "ur-t-i0-und",  "code": "ur",  "name": "Urdu (اردو)",                 "native_name": "اردو",       "short": "UR"},
]

GOOGLE_SUPPORTED_CODES = frozenset({
    "hi", "mr", "gu", "bn", "pa", "ta", "te", "kn", "ml", "ur", "ne", "sa", "or"
})

DEFAULT_LANGUAGE_ID = "hi-t-i0-und"
DEFAULT_LANGUAGE_CODE = "hi"

LANGUAGES_BY_CODE = {lang["code"]: lang for lang in LANGUAGES}
LANGUAGES_BY_ID = {lang["id"]: lang for lang in LANGUAGES}
VALID_LANG_CODES = tuple(lang["code"] for lang in LANGUAGES)


def get_language_by_code(code: str):
    if not code:
        return None
    clean = code.strip().lower().split("-", 1)[0]
    return LANGUAGES_BY_CODE.get(clean)


def get_language_by_id(lang_id: str):
    if not lang_id:
        return None
    if lang_id in LANGUAGES_BY_ID:
        return LANGUAGES_BY_ID[lang_id]
    return get_language_by_code(lang_id)
