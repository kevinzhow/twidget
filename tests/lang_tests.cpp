#include <litehtml.h>

#include <cstdio>
#include <map>
#include <string>
#include <vector>

using namespace litehtml;

namespace {

int g_failed = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    g_checks++;
    if (!ok) {
        g_failed++;
        std::printf("FAIL: %s\n", what.c_str());
    }
}

struct LangContainer : document_container {
    std::string default_lang = "en";
    std::string default_culture;
    uint_ptr next_font = 0;
    std::map<uint_ptr, font_description> fonts;

    uint_ptr create_font(const font_description& d, const document*, font_metrics* fm) override {
        if (fm) {
            fm->font_size = d.size;
            fm->ascent = d.size * 0.8f;
            fm->descent = d.size * 0.2f;
            fm->height = d.size;
            fm->x_height = d.size * 0.5f;
            fm->ch_width = 8;
        }
        uint_ptr id = ++next_font;
        fonts[id] = d;
        return id;
    }
    void delete_font(uint_ptr) override {}
    pixel_t text_width(const char* text, uint_ptr) override { return pixel_t(8.0f * float(std::string(text).size())); }
    void draw_text(uint_ptr, const char*, uint_ptr, web_color, const position&) override {}
    pixel_t pt_to_px(float pt) const override { return pt * 96 / 72; }
    pixel_t get_default_font_size() const override { return 16; }
    const char* get_default_font_name() const override { return "serif"; }
    void draw_list_marker(uint_ptr, const list_marker&) override {}
    void load_image(const char*, const char*, bool) override {}
    void get_image_size(const char*, const char*, size& sz) override { sz = size(10, 10); }
    void draw_image(uint_ptr, const background_layer&, const std::string&, const std::string&) override {}
    void draw_solid_fill(uint_ptr, const background_layer&, const web_color&) override {}
    void draw_linear_gradient(uint_ptr, const background_layer&, const background_layer::linear_gradient&) override {}
    void draw_radial_gradient(uint_ptr, const background_layer&, const background_layer::radial_gradient&) override {}
    void draw_conic_gradient(uint_ptr, const background_layer&, const background_layer::conic_gradient&) override {}
    void draw_borders(uint_ptr, const borders&, const position&, bool) override {}
    void set_caption(const char*) override {}
    void set_base_url(const char*) override {}
    void link(const std::shared_ptr<document>&, const element::ptr&) override {}
    void on_anchor_click(const char*, const element::ptr&) override {}
    void on_mouse_event(const element::ptr&, mouse_event) override {}
    void set_cursor(const char*) override {}
    void transform_text(std::string&, text_transform) override {}
    void import_css(std::string&, const std::string&, std::string&) override {}
    void set_clip(const position&, const border_radiuses&) override {}
    void del_clip() override {}
    void get_viewport(position& v) const override { v = position(0, 0, 300, 200); }
    element::ptr create_element(const char*, const string_map&, const std::shared_ptr<document>&) override { return nullptr; }
    void get_media_features(media_features& m) const override {
        m.type = media_type_screen;
        m.width = m.device_width = 300;
        m.height = m.device_height = 200;
    }
    void get_language(std::string& lang, std::string& culture) const override {
        lang = default_lang;
        culture = default_culture;
    }
};

void test_font_description_hash() {
    font_description base;
    base.family = "sans-serif";
    base.size = 16;
    base.weight = 400;
    base.style = font_style_normal;

    font_description ja = base;
    ja.lang = "ja";
    font_description sc = base;
    sc.lang = "zh-Hans";
    font_description scLower = base;
    scLower.lang = "zh-hans";
    font_description scUnder = base;
    scUnder.lang = "ZH_HANS";
    font_description tc = base;
    tc.lang = "zh-Hant";

    check(ja.hash() != base.hash(), "lang=ja hash differs from empty lang");
    check(ja.hash() != sc.hash(), "lang=ja hash differs from lang=zh-Hans");
    check(sc.hash() != tc.hash(), "lang=zh-Hans hash differs from lang=zh-Hant");
    check(ja.hash() != tc.hash(), "lang=ja hash differs from lang=zh-Hant");
    check(sc.hash() == scLower.hash(), "zh-Hans and zh-hans share font_description::hash()");
    check(sc.hash() == scUnder.hash(), "zh-Hans and ZH_HANS share font_description::hash()");
}

void test_resolved_lang_and_font_propagation() {
    LangContainer c;
    c.default_lang = "ja";
    c.default_culture = "JP";

    const char* html = R"HTML(
        <html>
        <body>
            <p id="fallback">default</p>
            <div lang="ja">
                <span id="ja-child">jp</span>
                <div lang="zh-Hans">
                    <span id="sc-child">sc</span>
                    <span id="reset-lang" lang="">unknown</span>
                    <span id="reset-xml" xml:lang="">unknown-xml</span>
                </div>
                <div xml:lang="zh-Hant">
                    <span id="tc-child">tc</span>
                </div>
                <div lang="zh-hans">
                    <span id="sc-lower-child">sc2</span>
                </div>
            </div>
        </body>
        </html>
    )HTML";

    auto doc = document::createFromString(html, &c);
    doc->render(300);

    auto by_id = [&](const char* id) { return doc->root()->select_one(std::string("#") + id); };

    auto fallback = by_id("fallback");
    auto jaChild = by_id("ja-child");
    auto scChild = by_id("sc-child");
    auto scLowerChild = by_id("sc-lower-child");
    auto tcChild = by_id("tc-child");
    auto resetLang = by_id("reset-lang");
    auto resetXml = by_id("reset-xml");

    check(fallback && fallback->resolved_lang() == "ja-JP", "untagged element falls back to container language-culture");
    check(jaChild && jaChild->resolved_lang() == "ja", "nested span inherits lang=ja");
    check(scChild && scChild->resolved_lang() == "zh-Hans", "nested span inherits lang=zh-Hans over ancestor lang=ja");
    check(tcChild && tcChild->resolved_lang() == "zh-Hant", "nested span inherits xml:lang=zh-Hant");
    check(resetLang && resetLang->resolved_lang().empty(), "explicit empty lang=\"\" stops ancestor walk and skips container fallback");
    check(resetXml && resetXml->resolved_lang().empty(), "explicit empty xml:lang=\"\" stops ancestor walk and skips container fallback");

    const uint_ptr fFallback = fallback->css().get_font();
    const uint_ptr fJa = jaChild->css().get_font();
    const uint_ptr fSc = scChild->css().get_font();
    const uint_ptr fScLower = scLowerChild->css().get_font();
    const uint_ptr fTc = tcChild->css().get_font();
    const uint_ptr fReset = resetLang->css().get_font();

    check(c.fonts[fFallback].lang == "ja-JP", "fallback font_description::lang == ja-JP");
    check(c.fonts[fJa].lang == "ja", "ja font_description::lang == ja");
    check(c.fonts[fSc].lang == "zh-Hans", "zh-Hans font_description::lang == zh-Hans");
    check(c.fonts[fTc].lang == "zh-Hant", "zh-Hant font_description::lang == zh-Hant");
    check(c.fonts[fReset].lang.empty(), "lang=\"\" font_description::lang is empty");

    check(fJa != fSc, "ja and zh-Hans allocate distinct document font handles");
    check(fSc != fTc, "zh-Hans and zh-Hant allocate distinct document font handles");
    check(fJa != fReset, "ja and lang=\"\" allocate distinct document font handles");
    check(fSc == fScLower, "zh-Hans and zh-hans share the cached document font handle");
}

void test_container_language_without_culture() {
    LangContainer c;
    c.default_lang = "ko";
    c.default_culture.clear();
    auto doc = document::createFromString("<html><body><p id='p'>text</p></body></html>", &c);
    doc->render(300);
    auto p = doc->root()->select_one("#p");
    check(p && p->resolved_lang() == "ko", "container language without culture omits trailing dash");
}

void test_css_lang_selector() {
    LangContainer c;
    c.default_lang = "ja";
    c.default_culture = "JP";

    const char* html = R"HTML(
        <html>
        <head>
        <style>
            p { font-size: 10px; }
            :lang(ja) { font-size: 12px; }
            :lang(zh) { font-size: 14px; }
            :lang(zh-Hans) { font-size: 16px; }
            :lang(zh-Hant) { font-size: 18px; }
        </style>
        </head>
        <body>
            <p id="doc-ja">doc default</p>
            <div lang="zh-Hans-CN"><p id="sc-cn">sc-cn</p></div>
            <div xml:lang="zh-Hant-TW"><p id="tc-tw">tc-tw</p></div>
            <div xml:lang="zh-SG"><p id="zh-sg">zh-sg</p></div>
            <div lang="ja"><p id="reset" lang="">reset</p></div>
        </body>
        </html>
    )HTML";

    auto doc = document::createFromString(html, &c);
    doc->render(300);

    auto font_px = [&](const char* id) {
        auto el = doc->root()->select_one(std::string("#") + id);
        return el ? float(el->css().get_font_size()) : -1.0f;
    };

    check(font_px("doc-ja") == 12.0f, ":lang(ja) matches container default ja-JP");
    check(font_px("sc-cn") == 16.0f, ":lang(zh-Hans) matches lang=zh-Hans-CN");
    check(font_px("tc-tw") == 18.0f, ":lang(zh-Hant) matches xml:lang=zh-Hant-TW");
    check(font_px("zh-sg") == 14.0f, ":lang(zh) matches xml:lang=zh-SG");
    check(font_px("reset") == 10.0f, "lang=\"\" blocks :lang(ja) from matching ancestor");
}

}

int main() {
    test_font_description_hash();
    test_resolved_lang_and_font_propagation();
    test_container_language_without_culture();
    test_css_lang_selector();
    std::printf("lang_tests: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
