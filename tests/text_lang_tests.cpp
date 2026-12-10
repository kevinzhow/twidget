#include "text_backend.h"

#include <hb.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

int g_failed = 0;
int g_checks = 0;

#define CHECK(cond, ...)                                               \
    do {                                                               \
        g_checks++;                                                    \
        if (!(cond)) {                                                 \
            g_failed++;                                                \
            std::printf("FAIL %s:%d: %s ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                  \
            std::printf("\n");                                         \
        }                                                              \
    } while (0)

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void test_normalize_and_effective_options() {
    using namespace twtext;
    CHECK(normalize_lang("") == "", "empty");
    CHECK(normalize_lang("   \t\n ") == "", "whitespace only");
    CHECK(normalize_lang("  zh_hans ") == "zh-Hans", "zh_hans -> zh-Hans");
    CHECK(normalize_lang("ZH-HANT-TW") == "zh-Hant-TW", "ZH-HANT-TW -> zh-Hant-TW");
    CHECK(normalize_lang("ja_jp") == "ja-JP", "ja_jp -> ja-JP");
    CHECK(normalize_lang("en-us") == "en-US", "en-us -> en-US");
    CHECK(normalize_lang("zh-Hans") == normalize_lang("zh-hans"), "case normalization matches");

    TextOptions base;
    base.language = "ja";
    base.locales = "ja-JP";
    base.generic_fallback = true;

    const TextOptions overridden = effective_options(base, "zh-Hans");
    CHECK(overridden.language == "zh-Hans", "element lang overrides language");
    CHECK(overridden.locales == "zh-Hans", "element lang overrides locales so ja-JP never wins");
    CHECK(overridden.generic_fallback == true, "other options preserved");

    const TextOptions inherited = effective_options(base, "");
    CHECK(inherited.language == "ja" && inherited.locales == "ja-JP", "empty element lang keeps base options");
}

void test_fontconfig_lang_mapping() {
    using namespace twtext;
    CHECK(fontconfig_lang("zh-Hans") == "zh-cn", "zh-Hans -> zh-cn");
    CHECK(fontconfig_lang("zh-Hans-CN") == "zh-cn", "zh-Hans-CN -> zh-cn");
    CHECK(fontconfig_lang("zh-CN") == "zh-cn", "zh-CN -> zh-cn");
    CHECK(fontconfig_lang("zh-SG") == "zh-cn", "zh-SG -> zh-cn");
    CHECK(fontconfig_lang("zh") == "zh-cn", "zh -> zh-cn");
    CHECK(fontconfig_lang("zh-Hant") == "zh-tw", "zh-Hant -> zh-tw");
    CHECK(fontconfig_lang("zh-TW") == "zh-tw", "zh-TW -> zh-tw");
    CHECK(fontconfig_lang("zh-Hant-TW") == "zh-tw", "zh-Hant-TW -> zh-tw");
    CHECK(fontconfig_lang("zh-HK") == "zh-hk", "zh-HK -> zh-hk");
    CHECK(fontconfig_lang("zh-MO") == "zh-hk", "zh-MO -> zh-hk");
    CHECK(fontconfig_lang("zh-Hant-HK") == "zh-hk", "zh-Hant-HK -> zh-hk");
    CHECK(fontconfig_lang("ja") == "ja", "ja -> ja");
    CHECK(fontconfig_lang("ja-JP") == "ja", "ja-JP -> ja");
    CHECK(fontconfig_lang("ko") == "ko", "ko -> ko");
    CHECK(fontconfig_lang("ko-KR") == "ko", "ko-KR -> ko");
    CHECK(fontconfig_lang("en-US") == "en-us", "en-US -> en-us");
    CHECK(fontconfig_lang("zh-Hans,en-US") == "zh-cn", "takes primary tag from list");
    CHECK(fontconfig_lang("") == "", "empty -> empty");
}

void test_distinct_font_handles_and_options() {
    using namespace twtext;
    TextOptions opts;
    opts.language = "ja";
    opts.locales = "ja-JP";
    opts.reuse_fonts = true;

    TextBackend backend(opts);
    twlite::FontMetrics m{};

    const int fJa = backend.create_font("sans-serif", 16, 400, false, "", m, "ja");
    const int fSc = backend.create_font("sans-serif", 16, 400, false, "", m, "zh-Hans");
    const int fScLower = backend.create_font("sans-serif", 16, 400, false, "", m, "zh-hans");
    const int fTc = backend.create_font("sans-serif", 16, 400, false, "", m, "zh-Hant");
    const int fDefault = backend.create_font("sans-serif", 16, 400, false, "", m);

    CHECK(fJa > 0 && fSc > 0 && fTc > 0 && fDefault > 0, "all fonts created");
    CHECK(fJa != fSc, "ja and zh-Hans return distinct FontIds");
    CHECK(fSc != fTc, "zh-Hans and zh-Hant return distinct FontIds");
    CHECK(fJa != fTc, "ja and zh-Hant return distinct FontIds");
    CHECK(fSc == fScLower, "zh-Hans and zh-hans share cached FontId when reuse_fonts=true");

    const auto* jaFont = backend.font(fJa);
    const auto* scFont = backend.font(fSc);
    const auto* tcFont = backend.font(fTc);
    const auto* defFont = backend.font(fDefault);
    CHECK(jaFont && scFont && tcFont && defFont, "font pointers valid");
    if (jaFont && scFont && tcFont && defFont) {
        CHECK(jaFont->optionsId != scFont->optionsId && scFont->optionsId != tcFont->optionsId,
              "distinct per-font optionsId for ja / zh-Hans / zh-Hant");
        CHECK(scFont->options.language == "zh-Hans" && scFont->options.locales == "zh-Hans",
              "zh-Hans font overrides book default ja-JP");
        CHECK(defFont->options.language == "ja" && defFont->options.locales == "ja-JP",
              "empty element lang keeps book default ja/ja-JP");
        CHECK(jaFont->hbLang != HB_LANGUAGE_INVALID && scFont->hbLang != HB_LANGUAGE_INVALID && tcFont->hbLang != HB_LANGUAGE_INVALID,
              "hbLang populated for all localized fonts");
        CHECK(jaFont->hbLang != scFont->hbLang && scFont->hbLang != tcFont->hbLang,
              "hbLang distinct across ja / zh-Hans / zh-Hant");
    }

    TextBackend::BookFonts book(backend);
    const std::vector<uint8_t> woff = read_file(TWT_FIXTURES "/Pacifico.woff");
    CHECK(!woff.empty() && book.add("BookLatin", 400, false, woff), "load fixture book font");
    const int bJa = book.create_font("\"BookLatin\", sans-serif", 16, 400, false, "", m, "ja");
    const int bSc = book.create_font("\"BookLatin\", sans-serif", 16, 400, false, "", m, "zh-Hans");
    const int bSc2 = book.create_font("\"BookLatin\", sans-serif", 16, 400, false, "", m, "zh_HANS");
    CHECK(bJa > 0 && bSc > 0 && bJa != bSc, "BookFonts::create_font distinguishes ja vs zh-Hans");
    CHECK(bSc == bSc2, "BookFonts::create_font reuses cache for normalized zh-Hans");
}

void test_cjk_face_and_locl_divergence() {
    using namespace twtext;
    const bool hasJp = font_family_available("Noto Sans CJK JP");
    const bool hasSc = font_family_available("Noto Sans CJK SC");
    const bool hasTc = font_family_available("Noto Sans CJK TC");
    if (!hasJp || !hasSc) {
        std::printf("SKIP CJK divergence checks: Noto Sans CJK JP/SC not installed on this host\n");
        return;
    }

    const std::string hanWithLocaleVariants = "\u76F4\u9AA8\u6D77";

    TextOptions opts;
    opts.language = "ja";
    opts.locales = "ja-JP";
    opts.reuse_fonts = true;
    TextBackend backend(opts);
    twlite::FontMetrics m{};

    const int panJa = backend.create_font("\"Noto Sans CJK JP\"", 16, 400, false, "", m, "ja");
    const int panSc = backend.create_font("\"Noto Sans CJK JP\"", 16, 400, false, "", m, "zh-Hans");
    const int panTc = backend.create_font("\"Noto Sans CJK JP\"", 16, 400, false, "", m, "zh-Hant");
    const auto runJa = backend.shape(panJa, hanWithLocaleVariants);
    const auto runSc = backend.shape(panSc, hanWithLocaleVariants);
    const auto runTc = backend.shape(panTc, hanWithLocaleVariants);
    CHECK(runJa.size() == 1 && runSc.size() == 1 && runTc.size() == 1, "single pan-CJK run for each locale");
    if (runJa.size() == 1 && runSc.size() == 1 && runTc.size() == 1) {
        CHECK(runJa[0].glyphs != runSc[0].glyphs,
              "HarfBuzz locl produces distinct glyph IDs for ja vs zh-Hans on Noto Sans CJK JP");
        CHECK(runSc[0].glyphs != runTc[0].glyphs,
              "HarfBuzz locl produces distinct glyph IDs for zh-Hans vs zh-Hant on Noto Sans CJK JP");
    }

    CHECK(!backend.has_vertical_form(panSc, "\u76F4"), "直 with zh-Hans locl is not mistaken for a vertical form");

    const std::vector<uint8_t> woff = read_file(TWT_FIXTURES "/Pacifico.woff");
    CHECK(!woff.empty() && backend.add_book_font("LatinOnly", 400, false, woff), "add LatinOnly fixture");
    const int fbJp = backend.create_font("\"LatinOnly\", \"Noto Sans CJK JP\"", 16, 400, false, "", m, "ja");
    const int fbSc = backend.create_font("\"LatinOnly\", \"Noto Sans CJK SC\"", 16, 400, false, "", m, "ja");
    const auto segJp = backend.segments(fbJp, "\u76F4");
    const auto segSc = backend.segments(fbSc, "\u76F4");
    CHECK(!segJp.empty() && !segSc.empty() && segJp[0].face && segSc[0].face, "fallback segments resolved");
    if (!segJp.empty() && !segSc.empty() && segJp[0].face && segSc[0].face) {
        CHECK(face_info(segJp[0].face).family != face_info(segSc[0].face).family,
              "g_glyphFallback does not collide across different CSS fallback lists (%s vs %s)",
              face_info(segJp[0].face).family.c_str(), face_info(segSc[0].face).family.c_str());
    }

    const int sysJa = backend.create_font("sans-serif", 16, 400, false, "", m, "ja");
    const int sysSc = backend.create_font("sans-serif", 16, 400, false, "", m, "zh-Hans");
    const auto sysRunJa = backend.shape(sysJa, hanWithLocaleVariants);
    const auto sysRunSc = backend.shape(sysSc, hanWithLocaleVariants);
    CHECK(!sysRunJa.empty() && !sysRunSc.empty(), "generic sans-serif shaped CJK sample");
    if (!sysRunJa.empty() && !sysRunSc.empty()) {
        const bool faceDiffers = sysRunJa[0].face != sysRunSc[0].face;
        const bool glyphsDiffer = sysRunJa[0].glyphs != sysRunSc[0].glyphs;
        CHECK(faceDiffers || glyphsDiffer,
              "generic sans-serif diverges between ja (%s) and zh-Hans (%s)",
              sysRunJa[0].face ? face_info(sysRunJa[0].face).family.c_str() : "null",
              sysRunSc[0].face ? face_info(sysRunSc[0].face).family.c_str() : "null");
    }
    if (hasTc) {
        const int sysTc = backend.create_font("sans-serif", 16, 400, false, "", m, "zh-Hant");
        const auto sysRunTc = backend.shape(sysTc, hanWithLocaleVariants);
        CHECK(!sysRunTc.empty() && !sysRunSc.empty() &&
                  (sysRunSc[0].face != sysRunTc[0].face || sysRunSc[0].glyphs != sysRunTc[0].glyphs),
              "generic sans-serif diverges between zh-Hans and zh-Hant");
    }
}

}

int main() {
    test_normalize_and_effective_options();
    test_fontconfig_lang_mapping();
    test_distinct_font_handles_and_options();
    test_cjk_face_and_locl_divergence();
    std::printf("text_lang_tests: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
