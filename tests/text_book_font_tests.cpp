// twidget::text's book fonts (TextBackend::add_book_font, an EPUB's @font-face): OpenType, TrueType, WOFF and WOFF2
// files load, a family that names one measures with it, and the face's bytes a painter loads are a plain OpenType
// file (what Skia, FreeType and HarfBuzz read). Bytes that are no font are refused.
// Fixtures: tests/fixtures/fonts (Pacifico.woff, Macondo.woff2: SIL Open Font License, the files beside them).
#include "text_backend.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

static int g_failed = 0, g_checks = 0;
#define CHECK(cond, ...)                                  \
    do {                                                  \
        g_checks++;                                       \
        if (!(cond)) {                                    \
            g_failed++;                                   \
            std::printf("FAIL %s:%d: %s ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                     \
            std::printf("\n");                            \
        }                                                 \
    } while (0)

static std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

static bool sfnt(const std::vector<uint8_t>& b) {
    return b.size() >= 4 && ((b[0] == 0 && b[1] == 1 && b[2] == 0 && b[3] == 0) || std::memcmp(b.data(), "OTTO", 4) == 0 ||
                             std::memcmp(b.data(), "true", 4) == 0);
}

int main() {
    using namespace twtext;
    TextBackend backend;
    twlite::FontMetrics m{};

    // A plain OpenType/TrueType file: a system face's own bytes.
    const int sys = backend.create_font("sans-serif", 16, 400, false, "", m);
    const std::vector<uint8_t> plain = sys > 0 && backend.fonts().at(sys).face ? face_bytes(face_info(backend.fonts().at(sys).face).id) : std::vector<uint8_t>{};
    CHECK(sfnt(plain), "a system face's bytes are an OpenType file");

    struct Case {
        const char* family;
        std::vector<uint8_t> bytes;
    } cases[] = {
        {"Book Plain", plain},
        {"Book Woff", read_file(TWT_FIXTURES "/Pacifico.woff")},
        {"Book Woff2", read_file(TWT_FIXTURES "/Macondo.woff2")},
    };
    for (auto& c : cases) {
        CHECK(!c.bytes.empty(), "%s: fixture read", c.family);
        CHECK(backend.add_book_font(c.family, 400, false, c.bytes), "%s: loads", c.family);
        const int font = backend.create_font(std::string("\"") + c.family + "\", serif", 16, 400, false, "", m);
        const auto& f = backend.fonts().at(font);
        CHECK(!f.bookFaces.empty() && f.face == f.bookFaces.front(), "%s: the family measures with the book's face", c.family);
        if (f.bookFaces.empty()) continue;
        CHECK(sfnt(face_bytes(face_info(f.bookFaces.front()).id)), "%s: the painter gets an OpenType file", c.family);
        CHECK(!backend.shape(font, "Hello").empty(), "%s: shapes text", c.family);
    }

    // A ligature is one cluster: text_advances has no advance between its characters (NaN), so that a piece of a run
    // cut there is measured alone. Pacifico's ff, also formed across a soft hyphen (HarfBuzz skips default ignorables).
    {
        const int font = backend.create_font("\"Book Woff\", serif", 16, 400, false, "", m);
        std::vector<float> p;
        backend.text_advances(font, "aff", p);
        CHECK(p.size() == 4 && p[0] == 0 && p[1] > 0 && std::isnan(p[2]) && p[3] > p[1], "ff: one cluster");
        backend.text_advances(font, "af\xC2\xAD" "fr", p);
        CHECK(p.size() == 7 && p[1] > 0 && std::isnan(p[2]) && std::isnan(p[3]) && std::isnan(p[4]) && p[5] > p[1] && p[6] > p[5],
              "f<soft hyphen>f: one cluster");
    }

    // Not fonts: a WOFF header over garbage, and text.
    std::vector<uint8_t> bad(400, 0x5a);
    std::memcpy(bad.data(), "wOFF", 4);
    CHECK(!backend.add_book_font("Bad Woff", 400, false, bad), "a broken WOFF is refused");
    const std::string text = "<html>not a font</html>";
    CHECK(!backend.add_book_font("Bad Text", 400, false, std::vector<uint8_t>(text.begin(), text.end())), "text is refused");

    {
        TextOptions options;
        options.reuse_fonts = true;
        TextBackend shared(options);
        const std::string families = "Shared Book Face, serif";
        const int system_font = shared.create_font(families, 16, 400, false, "", m);
        int embedded_font = 0, embedded_face = 0;
        {
            TextBackend::BookFonts book(shared);
            TextBackend::BookFonts other(shared);
            CHECK(book.create_font(families, 16, 400, false, "", m) == system_font, "shares cached system fonts");
            CHECK(book.add("Shared Book Face", 400, false, cases[1].bytes), "registers a face in the book");
            embedded_font = book.create_font(families, 16, 400, false, "", m);
            embedded_face = face_info(shared.fonts().at(embedded_font).face).id;
            CHECK(embedded_font != system_font, "registration replaces the cached system match");
            CHECK(other.create_font(families, 16, 400, false, "", m) == system_font, "another open book uses the system face");
            CHECK(book.add("Shared Book Face", 400, false, cases[1].bytes), "rereads a shared stylesheet");
            CHECK(book.create_font(families, 16, 400, false, "", m) == embedded_font, "duplicate registration keeps the font handle");
        }
        CHECK(!shared.font(embedded_font) && face_bytes(embedded_face).empty(), "the closed book's font and face are released");
        CHECK(shared.create_font(families, 16, 400, false, "", m) == system_font, "system font survives closing the book");
    }

    // Synthetic bold (CSS Fonts 4 font-synthesis: weight): bold text in a book family with no bold face is drawn in its
    // regular face made bold, as browsers do (WebKit, Blink: Skia's fake bold); it was drawn regular. A face of its
    // own: the same file, weight class 700 (a painter that draws by file asks for that weight: Skia emboldens), its
    // outlines emboldened in place (a painter that draws the engine's outlines), the advances the regular face's.
    {
        TextOptions options;
        options.reuse_fonts = true;
        TextBackend shared(options);
        TextBackend::BookFonts book(shared);
        CHECK(book.add("Regular Only", 400, false, cases[1].bytes), "a family with a regular face only");
        const int regular = book.create_font("\"Regular Only\"", 16, 400, false, "", m);
        const int bold = book.create_font("\"Regular Only\"", 16, 700, false, "", m);
        const Face* rf = shared.fonts().at(regular).face;
        const Face* bf = shared.fonts().at(bold).face;
        CHECK(rf && bf && rf != bf, "bold: a face of its own");
        if (rf && bf) {
            CHECK(face_info(bf).weightClass == 700 && face_info(rf).weightClass < 600, "bold: weight class %d (regular %d)",
                  face_info(bf).weightClass, face_info(rf).weightClass);
            CHECK(face_bytes(face_info(bf).id) == face_bytes(face_info(rf).id), "bold: the regular face's file");
            CHECK(face_info(bf).family == face_info(rf).family, "bold: the regular face's family");
            CHECK(std::fabs(shared.text_width(bold, "Hamburg") - shared.text_width(regular, "Hamburg")) < 0.001f,
                  "bold: the regular face's advances: %g, %g", shared.text_width(bold, "Hamburg"), shared.text_width(regular, "Hamburg"));
            const auto runs = shared.shape(bold, "H");
            if (glyph_outlines_available() && runs.size() == 1 && runs[0].glyphs.size() == 1) {
                GlyphOutline r, b;
                CHECK(encode_glyph_outline(face_info(rf).id, runs[0].glyphs[0], r) &&
                          encode_glyph_outline(face_info(bf).id, runs[0].glyphs[0], b),
                      "bold: outlines");
                CHECK(b.maxX - b.minX > r.maxX - r.minX && b.maxY - b.minY > r.maxY - r.minY, "bold: H emboldened: %d x %d, regular %d x %d",
                      b.maxX - b.minX, b.maxY - b.minY, r.maxX - r.minX, r.maxY - r.minY);
            }
        }
        CHECK(book.create_font("\"Regular Only\"", 20, 700, false, "", m) != bold &&
                  shared.fonts().at(book.create_font("\"Regular Only\"", 20, 700, false, "", m)).face == bf,
              "bold at another size: the same bold face");
        CHECK(shared.fonts().at(book.create_font("\"Regular Only\"", 16, 500, false, "", m)).face == rf, "500: the regular face");
        // A family with a bold face: that face, not a synthetic one.
        CHECK(book.add("With Bold", 400, false, cases[1].bytes) && book.add("With Bold", 700, false, cases[2].bytes),
              "a family with regular and bold faces");
        const Face* own = shared.fonts().at(book.create_font("\"With Bold\"", 16, 700, false, "", m)).face;
        CHECK(own && face_info(own).family == "With Bold" && face_bytes(face_info(own).id) != face_bytes(face_info(rf).id),
              "bold with a bold face: the family's own bold face");
    }

    // Lazy faces (BookFonts::add_lazy, an @font-face rule): read when text first asks for the family, once; the same
    // rule again is one registration; bytes that are no font drop the face and the family's next best is taken.
    {
        TextOptions options;
        options.reuse_fonts = true;
        TextBackend shared(options);
        TextBackend::BookFonts book(shared);
        int reads = 0, badReads = 0;
        auto good = [&]() {
            reads++;
            return cases[1].bytes;
        };
        book.add_lazy("Lazy", 400, false, "lazy.woff", good);
        book.add_lazy("Lazy", 400, false, "lazy.woff", good);
        book.add_lazy("Lazy", 700, false, "bad.woff", [&]() {
            badReads++;
            return std::vector<uint8_t>{1, 2, 3};
        });
        book.create_font("serif", 16, 400, false, "", m);
        CHECK(reads == 0 && badReads == 0, "lazy: not read before its family is used (%d, %d)", reads, badReads);
        const int regular = book.create_font("\"Lazy\", serif", 16, 400, false, "", m);
        CHECK(reads == 1 && badReads == 0, "lazy: the regular face read once when used (%d, %d)", reads, badReads);
        CHECK(!shared.fonts().at(regular).bookFaces.empty() && face_info(shared.fonts().at(regular).face).family == "Lazy",
              "lazy: the family measures with it");
        const int bold = book.create_font("\"Lazy\", serif", 16, 700, false, "", m);
        CHECK(badReads == 1 && reads == 1, "lazy: the bold face read when bold is asked for (%d, %d)", reads, badReads);
        CHECK(shared.fonts().at(bold).face && face_bytes(face_info(shared.fonts().at(bold).face).id) ==
                                                  face_bytes(face_info(shared.fonts().at(regular).face).id),
              "lazy: bold bytes that are no font: the regular face (made bold)");
        book.create_font("\"Lazy\", serif", 20, 700, false, "", m);
        CHECK(badReads == 1 && reads == 1, "lazy: each read once (%d, %d)", reads, badReads);
    }

    std::printf("text_book_font_tests: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
