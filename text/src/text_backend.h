// twidget::text: fonts and text measurement for TwidgetCore's Backend, shared by twidget_flutter's cards and hosts
// that lay out documents of their own (an EPUB reader). The system font matcher (fontconfig on Linux; on Android the
// NDK's AFontMatcher and /system/etc/fonts.xml, the files Flutter's Skia also gets), the font tables (metrics) and
// HarfBuzz (shaping, unhinted advances), plus a book's own fonts (@font-face), which come first.
//
// Also provides book fonts (@font-face), per-byte advances, the fallback extents of `line-height: normal`, shaped
// glyph runs and a font cache. Images and canvases are a host's:
// load_image refuses and the canvas calls do nothing here; twidget_flutter's card backend overrides them.
#pragma once

#include "backend.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct hb_font_t;
struct hb_feature_t;
typedef const struct hb_language_impl_t* hb_language_t;

namespace twtext {

/// One font file (or font in memory) at one weight / slant, shared by every document (immutable once made).
struct Face;

/// A face's identity for a painter: an id for this process, the file (and collection index) it was made from, or no
/// file for a book's font (face_bytes has it), the variation coordinates it is set to, and the weight class and italic
/// flag of the file itself.
struct FaceInfo {
    int id = 0;
    std::string file;
    int index = 0;
    std::vector<std::pair<std::string, float>> axes;  // every axis of a variable font, at the face's coordinates
    int weightClass = 400;
    bool italic = false;
    std::string family;  // what the font matcher (or the book's @font-face) calls it
};
const FaceInfo& face_info(const Face* face);
/// The face's font as one OpenType file (a collection's member taken out of it). Empty when unknown or unreadable.
std::vector<uint8_t> face_bytes(int faceId);
/// The HarfBuzz font of a face, at a scale of its units per em (for a painter that shapes, as the reader's tools do).
hb_font_t* face_hb_font(const Face* face);
float face_upem(const Face* face);

/// A glyph's outline encoded for HarfBuzz's GPU rasterizer (hb-gpu): the blob its fragment shader reads (hb_gpu_draw's
/// encoding: 8-byte texels of four int16), and the glyph's ink box in font units (y up). An empty blob: no ink.
struct GlyphOutline {
    std::vector<uint8_t> blob;
    int32_t minX = 0, minY = 0, maxX = 0, maxY = 0;
};
/// Whether this build encodes outlines (HarfBuzz with hb-gpu: 14.2 or later).
bool glyph_outlines_available();
/// Glyph `glyph` of face `faceId` (FaceInfo::id) as encode_glyph_outline sees it: at the face's variation coordinates,
/// in its units per em (face_upem_of). False when the face is unknown (or gone), or without hb-gpu. Thread-safe.
bool encode_glyph_outline(int faceId, uint32_t glyph, GlyphOutline& out);
/// A face's units per em by id; 0 when unknown.
float face_upem_of(int faceId);

/// A CSS family name resolves to a system font of its own: a generic name, or a family or alias the system knows.
bool font_family_available(const std::string& family);

/// Android's fonts.xml: a font of a fallback family (one with no name) that stands in for the family's others when
/// the text's family is `fallbackFor` (e.g. NotoSerifCJK, fallbackFor="serif", in the family of NotoSansCJK). Skia's
/// font manager (Flutter, Chromium's WebView) honours it; the NDK's AFontMatcher does not (observed on API 36: serif
/// Japanese text matched NotoSansCJK), so the fallback below substitutes it itself.
struct FallbackFor {
    std::string file;  // as fonts.xml writes it (a file name in /system/fonts)
    int index = 0;
    int weight = 400;
    bool italic = false;
    std::vector<std::pair<std::string, float>> axes;  // its axis tags and style values
};
/// A fonts.xml fallback family: its fonts (file, collection index) and those standing in for named families.
struct FallbackFamily {
    std::vector<std::pair<std::string, int>> fonts;
    std::map<std::string, std::vector<FallbackFor>> fallbackFor;  // by lower-case family
};
/// The fallback families of a fonts.xml text, in its order.
std::vector<FallbackFamily> parse_fallback_families(const std::string& xml);
/// The font that stands in for `file` (a path or a file name; collection `index`) when the text's family is `family`:
/// the fallbackFor font of the fallback family holding `file`, closest in style, then weight. False when none does.
bool fallback_for(const std::vector<FallbackFamily>& families, const std::string& file, int index, const std::string& family,
                  int weight, bool italic, FallbackFor& out);

/// CoreText face traits used for deterministic style/weight/width ranking on Apple platforms.
struct AppleFaceTraits {
    int weight = 400;
    bool italic = false;
    bool condensed = false;
    bool expanded = false;
    float width = 0.0f;
};
/// Ordered Apple system font families for a CSS generic family and BCP-47 language tag.
std::vector<std::string> apple_generic_families(const std::string& generic, const std::string& language);
/// Deduplicated, ordered BCP-47 language list for CoreText cascade fallback from `locales` and `language`.
std::vector<std::string> apple_fallback_languages(const std::string& language, const std::string& locales);
/// Deterministic face mismatch score (lower is better): style mismatch, non-normal width, then weight distance.
int apple_score_face(const AppleFaceTraits& face, int wantWeight, bool wantItalic);
/// Piecewise linear mapping from CoreText weight trait [-0.8, 0.62] to CSS weight [100, 900].
int apple_ct_weight_to_css(float ctWeight);
/// 0-based collection index matching `postscriptName` (or `fullName` fallback) in font data; 0 when single-face or absent.
int find_ttc_face_index(const uint8_t* data, size_t size, const std::string& postscriptName, const std::string& fullName = "");

/// What a backend matches fonts for. Faces, matches and fallbacks are cached process-wide per these options, so
/// backends with different options can share a process.
struct TextOptions {
    /// The language generic families and fallbacks prefer fonts for: fontconfig's FC_LANG on Linux ("ja": the Japanese
    /// fonts, as Chromium matches for lang="ja"). Empty: none.
    std::string language;
    /// Android: the locale list of the NDK's font matcher for characters the list's fonts lack ("ja-JP": the JP forms
    /// of Han characters). Empty: the system's.
    std::string locales;
    /// Android: those characters fall back through the list's generic family (serif: the serif CJK fonts), as Skia
    /// does for a TextStyle with that family; false: always through sans-serif.
    bool generic_fallback = false;
    /// create_font with the same arguments gives the font made before (its id and its widths); false: a new font each
    /// time.
    bool reuse_fonts = false;
};

/// Canonicalizes a BCP-47 language tag (trims ASCII whitespace, '_' -> '-', canonical subtag casing).
std::string normalize_lang(std::string_view lang);
/// Effective TextOptions when an element declares `elem_lang`: non-empty `elem_lang` overrides both `language` and
/// `locales` so a book-wide default never masks an element's own language.
TextOptions effective_options(const TextOptions& base, const std::string& elem_lang);
/// Maps a BCP-47 language tag to the Fontconfig FC_LANG tag expected by CJK .orth tables (e.g. zh-Hans -> zh-cn).
std::string fontconfig_lang(std::string_view bcp47);

/// Milliseconds spent in the font matcher and face setup so far, every backend (diagnostics).
double font_setup_ms();

class TextBackend : public twlite::Backend {
public:
    /// Embedded @font-face registrations shared by the documents of one book. System fonts and their caches
    /// belong to the backend. Keep this scope alive while any document or display list using its fonts is in use.
    /// Like the backend, this scope is used under the host's layout lock and must be destroyed before the backend.
    class BookFonts {
    public:
        explicit BookFonts(TextBackend& backend);
        ~BookFonts();
        BookFonts(const BookFonts&) = delete;
        BookFonts& operator=(const BookFonts&) = delete;

        bool add(const std::string& family, int weight, bool italic, std::vector<uint8_t> bytes);
        /// A book's font read when text first asks for its family at a weight and style it is the best face of the
        /// family for (an @font-face rule: browsers download a web font only when text uses it, CSS Fonts 4 §4.8):
        /// `load` gives its bytes, as add() takes them (none: no font). `source` says where they come from (the rule's
        /// URLs): the same family, style and source again is the same registration. A face whose bytes are no font is
        /// dropped when read, and the family's next best face taken. Called under the same lock as create_font.
        void add_lazy(const std::string& family, int weight, bool italic, const std::string& source,
                      std::function<std::vector<uint8_t>()> load);
        int create_font(const std::string& families, float size_px, int weight, bool italic, const std::string& features,
                        twlite::FontMetrics& out, const std::string& lang = "");

    private:
        friend class TextBackend;
        struct Registration {
            int weight;
            bool italic;
            Face* face;  // null until a lazy one is read
            std::string source, family;  // add_lazy's
            std::function<std::vector<uint8_t>()> load;
        };
        /// `bytes` through the OpenType Sanitizer as a face of `family` (a registration's of the same bytes when there
        /// is one); null when they are no font.
        Face* make_face(const std::string& family, int weight, bool italic, std::vector<uint8_t> bytes);
        std::vector<Face*> match(const std::string& families, int weight, bool italic);
        /// `plain` (a face of this book) made bold: a face of its own, made once (synthetic_bold in text_backend.cpp).
        Face* bold(Face* plain);

        TextBackend& backend_;
        std::map<std::string, std::vector<Registration>> registrations_;
        std::vector<std::unique_ptr<Face>> faces_;  // the registrations' faces and their bold copies
        std::map<const Face*, Face*> bold_;
        std::vector<int> fontIds_;
        std::map<std::string, std::pair<int, twlite::FontMetrics>> fontKeys_;
    };

    /// Consecutive characters of a text run that one face measured: the face and the run's UTF-16 length.
    struct Segment {
        Face* face = nullptr;
        int utf16 = 0;
    };
    struct Font {
        std::string family;                  // what the font matcher matched (the name Flutter asks Skia for)
        std::vector<std::string> fallbacks;  // the matched family of each name in the CSS list
        float size = 0;
        int weight = 400;
        bool italic = false;
        std::string features;
        std::string lang;
        TextOptions options;
        uint64_t optionsId = 0;
        uint64_t fallbacksHash = 0;
        hb_language_t hbLang = nullptr;
        Face* face = nullptr;
        std::vector<Face*> bookFaces;        // the book's faces named by the list, in its order, before the system's
        std::vector<hb_feature_t>* hbFeatures = nullptr;
        bool vertical = false;               // vert on: upright glyphs of vertical text, in their vertical forms
        std::unordered_map<std::string, float> widths;
    };
    /// A shaped run: glyphs of one face, positions in CSS px from the run's origin (y down).
    struct GlyphRun {
        Face* face = nullptr;
        std::vector<uint32_t> glyphs;
        std::vector<float> x, y;
    };

    explicit TextBackend(TextOptions options = {});
    ~TextBackend() override;
    TextBackend(const TextBackend&) = delete;
    TextBackend& operator=(const TextBackend&) = delete;

    int create_font(const std::string& families, float size_px, int weight, bool italic, const std::string& features,
                    twlite::FontMetrics& out) override;
    int create_font(const std::string& families, float size_px, int weight, bool italic, const std::string& features,
                    twlite::FontMetrics& out, const std::string& lang) override;
    void delete_font(int font) override;
    float text_width(int font, const std::string& text) override;
    /// `text` shaped as one run in `font`, split by face as text_width splits it: `prefix[b]` is the advance before
    /// byte `b` (text.size() + 1 entries), where a HarfBuzz cluster starts; NaN inside one (between a ligature's
    /// characters: no advance can be put there).
    void text_advances(int font, const std::string& text, std::vector<float>& prefix);
    /// No images here: a host loads its own (a card backend overrides this).
    bool load_image(int, const std::string&, float&, float&) override { return false; }

    /// Whether `text` (one character) has a vertical form in `font`: OpenType vert gives it another glyph (a CJK font's
    /// … is ︙; a Latin font has none) in the face it is drawn with, or in the font's CJK face (the one 一 is drawn
    /// with), which a font with vert then draws it in (Noto Serif's … before Noto Serif CJK's).
    bool has_vertical_form(int font, const std::string& text);
    /// Whether the face `text` (one punctuation mark) is drawn with in `font` has a half-width form for it: OpenType halt
    /// narrows its advance across, or (vertical) vhal its vertical form's advance down the column.
    bool has_half_width_form(int font, const std::string& text, bool vertical);
    /// The faces `text` is measured with in `font`, in order (text_width shapes each segment with its face).
    std::vector<Segment> segments(int font, const std::string& text);
    /// The dominant drawn face's ideographic centre above its horizontal baseline, in CSS px.
    bool ideographic_center(int font, const std::string& text, float& center);
    /// The ascent and descent (CSS px, unrounded) of each face other than the font's own that `text` is measured with
    /// in `font`: fallback faces, which a line of `line-height: normal` makes room for (CSS Inline 3 §4.2; Blink
    /// includes the used fonts there). Empty when the font's own face draws all of it.
    std::vector<std::pair<float, float>> fallback_extents(int font, const std::string& text);
    /// `text` shaped as text_width measures it, for a painter.
    std::vector<GlyphRun> shape(int font, const std::string& text);

    /// A book's font (@font-face): `family` at `weight` (100..900) and style, from the font file's bytes (TrueType,
    /// OpenType, a collection's first font, WOFF or WOFF2), as the OpenType Sanitizer writes them out. Fonts made after
    /// it see it. False when the bytes are no font, or one OTS rejects (as a browser would). This default scope
    /// lasts as long as the backend. Hosts sharing a backend between books use BookFonts instead.
    bool add_book_font(const std::string& family, int weight, bool italic, std::vector<uint8_t> bytes);

    const std::map<int, Font>& fonts() const { return fonts_; }
    /// Counts the fonts made: changes whenever fonts() gains one.
    int64_t fonts_version() const { return fontsVersion_; }
    const TextOptions& options() const { return options_; }
    const Font* font(int id) const {
        auto it = fonts_.find(id);
        return it == fonts_.end() ? nullptr : &it->second;
    }

private:
    TextOptions options_;
    int64_t fontsVersion_ = 0;
    std::map<int, Font> fonts_;
    std::map<std::string, std::pair<int, twlite::FontMetrics>> fontKeys_;
    std::unique_ptr<BookFonts> defaultBookFonts_;
    int create_font(const std::string& families, float size_px, int weight, bool italic, const std::string& features,
                    twlite::FontMetrics& out, const std::string& lang, BookFonts* scope);
    int create_font_uncached(const std::string& families, float size_px, int weight, bool italic, const std::string& features,
                             twlite::FontMetrics& out, const TextOptions& eff, uint64_t effOptionsId, std::vector<Face*> bookFaces);
    int nextFont_ = 0;
};

} // namespace twtext
