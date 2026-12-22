#include "html.h"
#include "el_text.h"
#include "render_item.h"
#include "render_inline.h"
#include "document_container.h"
#include "vertical.h"
#include "cjk_rules.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace
{
    size_t utf8_length(const std::string& s)
    {
        size_t n = 0;
        for(unsigned char c : s)
            if((c & 0xC0) != 0x80)
                n++;
        return n;
    }

    // Where text is drawn in parts: at each gap justify widens (render_text::justify_gap), and around each character
    // punctuation compression trims (render_text::trims), so that it is drawn alone.
    std::vector<size_t> cuts(const std::string& text, litehtml::pixel_t gap, const std::vector<litehtml::char_trim>& trims)
    {
        using namespace litehtml;
        std::vector<size_t> out = gap != 0_px ? cjk::justifiable_gaps(text) : std::vector<size_t>();
        for(const auto& t : trims)
        {
            const unsigned char c0 = text[t.at];
            out.push_back(t.at);
            out.push_back(t.at + (c0 < 0x80 ? 1 : (c0 >> 5) == 6 ? 2 : (c0 >> 4) == 14 ? 3 : 4));
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        out.erase(std::remove_if(out.begin(), out.end(), [&](size_t at) { return at == 0 || at >= text.size(); }), out.end());
        return out;
    }

    // The trim of the character at byte `at` (render_text::trims), or none.
    const litehtml::char_trim* trim_at(const std::vector<litehtml::char_trim>& trims, size_t at)
    {
        for(const auto& t : trims)
            if(t.at == at)
                return &t;
        return nullptr;
    }

    // Whether a character trimmed by `t` of its `advance` is set half width: compression's half em, which the font's
    // half-width form (halt, vhal) draws; line adjustment squeezes it by less or widens it (a negative trim), and it
    // is drawn full width.
    bool half_width(const litehtml::char_trim& t, litehtml::pixel_t advance)
    {
        using namespace litehtml;
        const pixel_t off = t.start + t.end - advance / 2_px;
        return t.start >= 0_px && t.end >= 0_px && off < 0.01_px && off > -0.01_px;
    }

    // Horizontal text from pos, gap further on at each justifiable gap (render_text::justify_gap) and nearer by what
    // punctuation compression trims (render_text::trims); a trimmed mark drawn alone, with the font's half-width form
    // (`half`) when it has one, else full width moved back by the half it gives up.
    void draw_justified(const litehtml::el_text& el, litehtml::uint_ptr hdc, const std::string& text,
                        litehtml::uint_ptr font, litehtml::uint_ptr half, litehtml::web_color color,
                        const litehtml::position& pos, litehtml::pixel_t gap, const std::vector<litehtml::char_trim>& trims)
    {
        using namespace litehtml;
        auto* container = el.get_document()->container();
        const std::vector<size_t> parts = cuts(text, gap, trims);
        if(parts.empty() && trims.empty())
        {
            container->draw_text(hdc, text.c_str(), font, color, pos);
            return;
        }
        for(size_t k = 0, from = 0; from < text.size(); k++)
        {
            const size_t      to   = k < parts.size() ? parts[k] : text.size();
            const std::string part = text.substr(from, to - from);
            position          at   = pos;
            uint_ptr          f    = font;
            at.x += el.advance_to(text, from) + justify_shift(text, from, gap) - trim_shift(trims, from);
            if(const char_trim* t = trim_at(trims, from))
            {
                if(half_width(*t, container->text_width(part.c_str(), font) - el.parent()->css().get_letter_spacing()) &&
                   container->has_half_width_form(part.c_str(), font, false))
                    f = half;
                else
                    at.x -= t->start;
            }
            const pixel_t slot_end = to < text.size()
                                         ? pos.x + el.advance_to(text, to) + justify_shift(text, to, gap) - trim_shift(trims, to)
                                         : (pos.width > 0_px ? pos.x + pos.width : at.x + container->text_width(part.c_str(), f));
            at.width = slot_end > at.x ? slot_end - at.x : container->text_width(part.c_str(), f);
            container->draw_text(hdc, part.c_str(), f, color, at);
            from = to;
        }
    }

    // text-emphasis (傍点): no mark for spaces and punctuation (CSS Text Decoration 3 §3.1, general category P,
    // approximated by blocks).
    bool emphasis_skips(char32_t c)
    {
        return c <= ' ' || (c < 0x80 && !((c | 0x20) >= 'a' && (c | 0x20) <= 'z') && !(c >= '0' && c <= '9')) || c == 0xA0 ||
               (c >= 0x2010 && c <= 0x2027) || (c >= 0x2030 && c <= 0x205E) ||
               (c >= 0x3000 && c <= 0x303F && c != 0x3005 && c != 0x3006 && c != 0x3007 && c != 0x303B) || c == 0x30FB ||
               (c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) ||
               (c >= 0xFF5B && c <= 0xFF65);
    }

    // The mark text-emphasis-style names: filled or open dot, circle, double-circle, triangle, sesame, or a
    // string. A fill alone takes the writing mode's shape (circle across, sesame down), a shape alone is filled.
    std::string emphasis_mark(const std::string& style, bool vertical)
    {
        std::string s = litehtml::trim(style);
        if(s.empty() || s == "none")
            return {};
        if(s.front() == '"' || s.front() == '\'')
            return s.size() > 2 ? s.substr(1, s.size() - 2) : std::string();
        const bool open = s.find("open") != std::string::npos;
        std::string shape = s.find("double-circle") != std::string::npos ? "double-circle"
                          : s.find("circle") != std::string::npos       ? "circle"
                          : s.find("dot") != std::string::npos          ? "dot"
                          : s.find("triangle") != std::string::npos     ? "triangle"
                          : s.find("sesame") != std::string::npos       ? "sesame"
                          : vertical                                    ? "sesame"
                                                                        : "circle";
        if(shape == "dot")
            return open ? "\xE2\x97\xA6" : "\xE2\x80\xA2";
        if(shape == "circle")
            return open ? "\xE2\x97\x8B" : "\xE2\x97\x8F";
        if(shape == "double-circle")
            return open ? "\xE2\x97\x8E" : "\xE2\x97\x89";
        if(shape == "triangle")
            return open ? "\xE2\x96\xB3" : "\xE2\x96\xB2";
        return open ? "\xEF\xB9\x86" : "\xEF\xB9\x85";
    }

    litehtml::pixel_t vertical_advance(litehtml::document_container* container, const std::string& text, size_t end,
                                       litehtml::text_orientation orientation, litehtml::uint_ptr font,
                                       litehtml::uint_ptr upright, litehtml::pixel_t em,
                                       const std::vector<litehtml::cjk::span>& tcy);

    // Draws a mark over (or under) each character of the run, centred on it along the line; in vertical text the
    // marks go on the right (over) and stand upright, one for a tate-chu-yoko token. Line boxes do not grow for them
    // (they use the leading).
    void draw_emphasis(litehtml::document* doc, litehtml::uint_ptr hdc, const std::string& text,
                       const litehtml::css_properties& css, const litehtml::position& pos, bool vertical,
                       litehtml::pixel_t gap, const std::vector<litehtml::char_trim>& trims,
                       const std::vector<litehtml::cjk::span>& tcy)
    {
        using namespace litehtml;
        const uint_ptr mark_font = css.get_font_emphasis();
        const std::string mark   = emphasis_mark(css.get_text_emphasis_style(), vertical);
        if(!mark_font || mark.empty())
            return;
        auto*               container = doc->container();
        const font_metrics& fm        = css.get_font_metrics();
        const font_metrics& mm        = css.get_emphasis_metrics();
        const int           where     = css.get_text_emphasis_position();
        const bool          under     = vertical ? (where & text_emphasis_position_left) && !(where & text_emphasis_position_right)
                                                 : (where & text_emphasis_position_under) != 0;
        web_color color = css.get_text_emphasis_color();
        if(color == web_color::current_color)
            color = css.get_color();
        const pixel_t baseline = pos.y + pos.height - fm.descent;
        const pixel_t centre   = under ? baseline + fm.em_bottom() + mm.font_size / 2_px : baseline - fm.em_top() - mm.font_size / 2_px;
        const pixel_t mark_w   = container->text_width(mark.c_str(), mark_font);
        const pixel_t mark_top = centre + (mm.em_top() - mm.em_bottom()) / 2_px - mm.height + mm.descent;
        const bool    em_each  = vertical && css.get_text_orientation() == text_orientation_upright;
        // letter-spacing is in the advances (the container's widths, after each character): a mark goes over the
        // character, not over its spacing.
        const pixel_t ls       = css.get_letter_spacing();
        for(size_t i = 0; i < text.size();)
        {
            const unsigned char c0 = text[i];
            size_t n = c0 < 0x80 ? 1 : (c0 >> 5) == 6 ? 2 : (c0 >> 4) == 14 ? 3 : 4;
            n        = std::min(n, text.size() - i);
            char32_t cp = n == 1 ? c0 : n == 2 ? c0 & 0x1F : n == 3 ? c0 & 0x0F : c0 & 0x07;
            for(size_t k = 1; k < n; k++)
                cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
            auto token = std::find_if(tcy.begin(), tcy.end(), [&](const cjk::span& t) { return t.from <= i && i < t.to; });
            if(!emphasis_skips(cp) && (token == tcy.end() || token->from == i))
            {
                pixel_t x0, w;
                if(vertical)
                {
                    x0 = vertical_advance(container, text, i, css.get_text_orientation(), css.get_font(),
                                          css.get_font_upright(), fm.font_size + ls, tcy);
                    w  = em_each || token != tcy.end()
                             ? fm.font_size
                             : vertical_advance(container, text, i + n, css.get_text_orientation(), css.get_font(),
                                                css.get_font_upright(), fm.font_size + ls, tcy) - x0 - ls;
                } else
                {
                    x0 = i ? container->text_width(text.substr(0, i).c_str(), css.get_font()) : 0_px;
                    w  = container->text_width(text.substr(i, n).c_str(), css.get_font()) - ls;
                }
                x0 += justify_shift(text, i, gap) - trim_shift(trims, i);
                const pixel_t cx = pos.x + x0 + w / 2_px;
                position      at(cx - mark_w / 2_px, mark_top, mark_w, mm.height);
                if(vertical)
                {
                    paint_group group;
                    group.matrix = upright_matrix(float(cx), float(centre));
                    group.bounds = at;
                    container->begin_group(hdc, group);
                    container->draw_text(hdc, mark.c_str(), mark_font, color, at);
                    container->end_group(hdc);
                } else
                {
                    container->draw_text(hdc, mark.c_str(), mark_font, color, at);
                }
            }
            i += n;
        }
    }

    // Whether an element is inside a subscript or superscript (添え字, JLReq 3.7.1): automatic tate-chu-yoko is
    // suppressed there so Latin letters and script digits (O₂, H₂O, C₆H₁₂O₆, m²) rotate 90° CW uniformly unless
    // text-combine-upright explicitly requests upright digits/all.
    bool in_script(const litehtml::element::ptr& parent)
    {
        using namespace litehtml;
        for(element::ptr p = parent; p; p = p->parent())
        {
            if(is_one_of(p->css().get_vertical_align(), va_super, va_sub))
                return true;
            if(p->css().get_display() != display_inline)
                break;
        }
        return false;
    }

    // Whether a character of vertical text is drawn upright: text-orientation upright, or mixed and upright by UAX #50
    // (a Tr character only when its font has a vertical form).
    bool drawn_upright(litehtml::document_container* container, litehtml::text_orientation orientation, char32_t cp,
                       const std::string& glyph, litehtml::uint_ptr font)
    {
        using namespace litehtml;
        return orientation == text_orientation_upright ||
               (orientation == text_orientation_mixed && upright_in_vertical(cp) &&
                (!turned_in_vertical(cp) || container->has_vertical_form(glyph.c_str(), font)));
    }

    // The code point at text[i], and its length in bytes.
    char32_t code_point_at(const std::string& text, size_t i, size_t& n)
    {
        const unsigned char c0 = text[i];
        n = c0 < 0x80 ? 1 : (c0 >> 5) == 6 ? 2 : (c0 >> 4) == 14 ? 3 : 4;
        n = std::min(n, text.size() - i);
        char32_t cp = n == 1 ? c0 : n == 2 ? c0 & 0x1F : n == 3 ? c0 & 0x0F : c0 & 0x07;
        for(size_t k = 1; k < n; k++)
            cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        return cp;
    }

    // The advance of text[0, end) along a vertical line: a tate-chu-yoko token an em (a boundary inside one, its share
    // of the em by characters); with text-orientation: upright, each other character an em; else each upright character
    // measured alone in the font it is drawn with (`upright`: vert, its vertical form, maybe from another face than the
    // font's: twidget::text's CJK face for a Latin font's …), as Blink shapes vertical text top to bottom with no pair
    // kerning between them, and each run of sideways characters as one horizontal run. `em`: what an em character
    // and a token take, its letter-spacing included (the container's widths include it for the others).
    litehtml::pixel_t vertical_advance(litehtml::document_container* container, const std::string& text, size_t end,
                                       litehtml::text_orientation orientation, litehtml::uint_ptr font,
                                       litehtml::uint_ptr upright, litehtml::pixel_t em,
                                       const std::vector<litehtml::cjk::span>& tcy)
    {
        using namespace litehtml;
        pixel_t advance = 0_px;
        size_t  run     = 0;  // start of the sideways run not measured yet
        auto    sideways = [&](size_t to) {
            if(to > run)
                advance += container->text_width(text.substr(run, to - run).c_str(), font);
        };
        auto token = tcy.begin();
        for(size_t i = 0, n = 0; i < end; i += n)
        {
            if(token != tcy.end() && token->from == i)
            {
                sideways(i);
                if(end < token->to)
                    return advance + em * pixel_t(float(utf8_length(text.substr(i, end - i)))) /
                                         pixel_t(float(utf8_length(text.substr(i, token->to - i))));
                advance += em;
                n        = token->to - i;
                run      = token->to;
                ++token;
                continue;
            }
            const char32_t    cp    = code_point_at(text, i, n);
            const std::string glyph = text.substr(i, n);
            if(orientation != text_orientation_upright && !drawn_upright(container, orientation, cp, glyph, font))
                continue;
            sideways(i);
            advance += orientation == text_orientation_upright ? em : container->text_width(glyph.c_str(), upright ? upright : font);
            run = i + n;
        }
        sideways(end);
        return advance;
    }

    litehtml::pixel_t snap_text_top(litehtml::pixel_t top, const litehtml::font_metrics& fm)
    {
        const float px = float(fm.device_pixel);
        const float k  = px > 0 && px < 1 ? 1.0f / px : litehtml::pixel_snap_scale();
        return std::round(top.value() * k) / k;
    }

    // Upright text uses the central baseline of the faces that draw the run, including fallback faces.
    litehtml::pixel_t central_baseline(litehtml::document_container* container, const std::string& text,
                                      const litehtml::css_properties& css, litehtml::pixel_t baseline)
    {
        using namespace litehtml;
        const auto& fm = css.get_font_metrics();
        pixel_t ascent = fm.ascent, descent = fm.descent;
        pixel_t used_ascent = 0_px, used_descent = 0_px;
        if(container->text_used_extents(text.c_str(), css.get_font(), used_ascent, used_descent))
        {
            ascent  = std::max(ascent, used_ascent);
            descent = std::max(descent, used_descent);
        }
        return baseline - (ascent - descent) / 2_px;
    }

    // Vertical text (document::vertical()): the page's turn already makes a run sideways, so runs of sideways
    // characters are drawn as horizontal text is; each upright character is turned back about its em box's centre
    // and drawn with the font's vertical forms, and so is each tate-chu-yoko token, its characters side by side. The em
    // box's centre is the line's central baseline.
    void draw_vertical(litehtml::document* doc, litehtml::uint_ptr hdc, const std::string& text,
                       const litehtml::css_properties& css, litehtml::web_color color, const litehtml::position& pos,
                       litehtml::pixel_t gap, const std::vector<litehtml::char_trim>& trims,
                       const std::vector<litehtml::cjk::span>& tcy)
    {
        using namespace litehtml;
        auto*               container   = doc->container();
        const uint_ptr      font        = css.get_font_undecorated();  // the lines are drawn along the column
        const uint_ptr      upright     = css.get_font_upright();
        const font_metrics& fm          = css.get_font_metrics();
        const pixel_t       em          = fm.font_size;
        // letter-spacing goes after each character: it is in the container's widths (text_width), and an em
        // character's or a token's pitch is an em and it. A glyph stands in its own advance, the spacing after it.
        const pixel_t       ls          = css.get_letter_spacing();
        const auto          orientation = css.get_text_orientation();
        const pixel_t       baseline    = pos.y + pos.height - fm.descent;
        const pixel_t       cy          = central_baseline(container, text, css, baseline);
        size_t              run         = 0;  // start of the sideways run not drawn yet
        // text-orientation: upright gives each character an em; mixed keeps the advances.
        const bool all_upright = orientation == text_orientation_upright;
        // Justified, the characters are that much further apart at their gaps (render_text::justify_gap); compressed,
        // nearer by what the marks before them give up (render_text::trims).
        const std::vector<size_t> parts = cuts(text, gap, trims);
        auto advance = [&](size_t end) {
            return vertical_advance(container, text, end, orientation, font, upright, em + ls, tcy) + justify_shift(text, end, gap) -
                   trim_shift(trims, end);
        };
        // A sideways run is drawn a piece between two gaps (or around a trimmed mark: full width, moved back by the
        // half it gives up) at a time. A trimmed sideways hyphen (U+2010) is aligned to the upright em-box centre so
        // it sits symmetrically between adjacent upright CJK glyphs on the column centreline.
        const pixel_t em_shift = (baseline - fm.em_top() + em / 2_px) - cy;
        auto flush = [&](size_t end) {
            for(size_t from = run; from < end;)
            {
                auto          next = std::upper_bound(parts.begin(), parts.end(), from);
                const size_t  to   = next != parts.end() && *next < end ? *next : end;
                position      at   = pos;
                at.x              += advance(from);
                if(const char_trim* t = trim_at(trims, from))
                {
                    at.x -= t->start;
                    size_t n_cp = 0;
                    if(cjk::hyphen_target_em(code_point_at(text, from, n_cp)) > 0.0f)
                    {
                        at.x += em_shift;
                        at.y -= em_shift;
                    }
                }
                at.width           = container->text_width(text.substr(from, to - from).c_str(), font);
                container->draw_text(hdc, text.substr(from, to - from).c_str(), font, color, at);
                from = to;
            }
        };
        auto token = tcy.begin();
        for(size_t i = 0, n = 0; i < text.size(); i += n)
        {
            if(token != tcy.end() && token->from == i)
            {
                // 縦中横: the token drawn as horizontal text, centred in its em of the column, squeezed across it when
                // wider (as Blink fits text-combine-upright; stone lets two digits overhang the em).
                flush(i);
                const std::string glyphs = text.substr(i, token->to - i);
                const pixel_t     w      = container->text_width(glyphs.c_str(), font);
                const pixel_t     cx     = pos.x + advance(i) + em / 2_px;
                const float       s      = w > em ? float(em / w) : 1.0f;
                paint_group       group;
                group.matrix = {0, -s, 1, 0, float(cx - cy), s * float(cx) + float(cy)};
                group.bounds = position(cx - w / 2_px, pos.y, w, pos.height);
                container->begin_group(hdc, group);
                container->draw_text(hdc, glyphs.c_str(), font, color, group.bounds);
                container->end_group(hdc);
                n   = token->to - i;
                run = token->to;
                ++token;
                continue;
            }
            const char32_t    cp    = code_point_at(text, i, n);
            const std::string glyph = text.substr(i, n);
            if(!drawn_upright(container, orientation, cp, glyph, font))
                continue;
            flush(i);
            // A trimmed mark: the font's half-width form (vhal) where its em box starts, else its full-width
            // form moved back by the half it gives up.
            uint_ptr          f     = upright;
            pixel_t           back  = 0_px;
            if(const char_trim* t = trim_at(trims, i))
            {
                if(half_width(*t, all_upright ? em : container->text_width(glyph.c_str(), upright) - ls) &&
                   container->has_half_width_form(glyph.c_str(), font, true))
                    f = css.get_font_half();
                else
                    back = t->start;
            }
            const pixel_t     w     = container->text_width(glyph.c_str(), upright) - ls;
            const pixel_t     cx    = pos.x + advance(i) - back + (all_upright ? em : w) / 2_px;
            paint_group       group;
            group.matrix = upright_matrix(float(cx), float(cy));
            group.bounds = position(cx - w / 2_px, pos.y, w, pos.height);
            container->begin_group(hdc, group);
            container->draw_text(hdc, glyph.c_str(), f, color, position(cx - w / 2_px, pos.y, w, pos.height));
            container->end_group(hdc);
            run = i + n;
        }
        flush(text.size());
    }

    // The text's decorations in vertical text, one line along the column for the whole piece, as Chromium 156 draws
    // vertical Japanese: the underline on the right (JLReq's 傍線; text-underline-position: left puts it on the left),
    // the overline on the other side, line-through on the central baseline. In the line's frame (before the page's
    // turn) the column's right is its top.
    void draw_vertical_lines(litehtml::document* doc, litehtml::uint_ptr hdc, const std::string& text,
                             const litehtml::css_properties& css, litehtml::web_color color, const litehtml::position& pos)
    {
        using namespace litehtml;
        const int lines = css.get_text_decoration_line();
        if(lines == text_decoration_line_none || pos.width <= 0_px)
            return;
        auto*               container = doc->container();
        const font_metrics& fm        = css.get_font_metrics();
        const pixel_t       em        = fm.font_size;
        const pixel_t       cy        = central_baseline(container, text, css, pos.y + pos.height - fm.descent);
        const auto&         given     = css.get_text_decoration_thickness();
        pixel_t thickness = std::max(1_px, em / 14_px);
        if(!given.is_predefined())
            thickness = std::max(1_px, given.calc_percent(em));
        web_color line_color = css.get_text_decoration_color();
        if(line_color == web_color::current_color)
            line_color = color;
        const int  where      = css.get_text_underline_position();
        const bool under_left = (where & text_underline_position_left) && !(where & text_underline_position_right);
        const pixel_t right   = cy - em / 2_px - thickness - thickness * pixel_t(0.20f);
        const pixel_t left    = cy + em / 2_px + thickness;
        auto line = [&](pixel_t y) {
            background_layer layer;
            layer.border_box = layer.clip_box = layer.origin_box = position(pos.x, y, pos.width, thickness);
            container->draw_solid_fill(hdc, layer, line_color);
        };
        if(lines & text_decoration_line_underline)
            line(under_left ? left : right);
        if(lines & text_decoration_line_overline)
            line(under_left ? right : left);
        if(lines & text_decoration_line_line_through)
            line(cy - thickness / 2_px);
    }

    bool is_script_element(const litehtml::element::ptr& el)
    {
        using namespace litehtml;
        if(!el || el->is_text())
            return false;
        return el->tag() == _sup_ || el->tag() == _sub_ ||
               is_one_of(el->css().get_vertical_align(), va_super, va_sub);
    }

    bool sibling_blocks_upright_latin(const litehtml::element* self, bool forward)
    {
        using namespace litehtml;
        const element* cur = self;
        for(element::ptr p = cur->parent(); p; cur = p.get(), p = p->parent())
        {
            const auto& kids = p->children();
            auto it = std::find_if(kids.begin(), kids.end(), [cur](const element::ptr& e) { return e.get() == cur; });
            if(it == kids.end())
                return false;
            auto check_node = [&](const element::ptr& sib) -> int {
                if(!sib)
                    return 0;
                if(is_script_element(sib))
                    return 1;
                if(sib->is_break())
                    return -1;
                std::string s;
                sib->get_text(s);
                if(s.empty())
                    return 0;
                size_t pos = forward ? 0 : s.size();
                while(forward ? pos < s.size() : pos > 0)
                {
                    size_t   n = 0;
                    char32_t c = 0;
                    if(forward)
                    {
                        c    = code_point_at(s, pos, n);
                        pos += n;
                    } else
                    {
                        size_t at = pos - 1;
                        while(at > 0 && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80)
                            at--;
                        c   = code_point_at(s, at, n);
                        pos = at;
                    }
                    if(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0xA0)
                        continue;
                    if(c == 0x3000)
                        return -1;
                    const bool latin = (c < 0x80) || c == 0x2018 || c == 0x2019 ||
                                       (c >= 0xFF10 && c <= 0xFF19) || (c >= 0xFF21 && c <= 0xFF3A) ||
                                       (c >= 0xFF41 && c <= 0xFF5A) || cjk::script_of(c) == cjk::script::latin;
                    return latin ? 1 : -1;
                }
                return 0;
            };
            if(forward)
            {
                for(auto nx = std::next(it); nx != kids.end(); ++nx)
                {
                    const int r = check_node(*nx);
                    if(r != 0)
                        return r > 0;
                }
            } else
            {
                for(auto pr = it; pr != kids.begin();)
                {
                    --pr;
                    const int r = check_node(*pr);
                    if(r != 0)
                        return r > 0;
                }
            }
            if(p->css().get_display() != display_inline)
                break;
        }
        return false;
    }

    bool block_has_japanese_prose(const litehtml::element::ptr& root)
    {
        using namespace litehtml;
        int  budget = 4096;
        auto walk   = [&](auto& self_fn, const element::ptr& el) -> bool {
            if(!el || budget <= 0 || el->tag() == _rt_ || el->tag() == _rp_)
                return false;
            if(auto et = dynamic_cast<const el_text*>(el.get()))
            {
                const std::string& s = et->display_text();
                for(size_t i = 0, n = 0; i < s.size() && budget > 0; i += n, budget--)
                {
                    const char32_t c = code_point_at(s, i, n);
                    if(c >= 0x3040 && cjk::script_of(c) == cjk::script::japanese)
                        return true;
                }
                return false;
            }
            for(const auto& child : el->children())
                if(self_fn(self_fn, child))
                    return true;
            return false;
        };
        return walk(walk, root);
    }
} // namespace

litehtml::pixel_t litehtml::snap_text_top_px(pixel_t top, const font_metrics& fm)
{
    return snap_text_top(top, fm);
}

void litehtml::draw_text_decoration_lines(document* doc, uint_ptr hdc, const std::string& text,
                                          const css_properties& css, web_color color, const position& pos,
                                          bool vertical)
{
    if(vertical)
    {
        draw_vertical_lines(doc, hdc, text, css, color, pos);
        return;
    }
    const int lines = css.get_text_decoration_line();
    if(lines == text_decoration_line_none || pos.width <= 0_px)
        return;
    auto*               container = doc->container();
    const font_metrics& fm        = css.get_font_metrics();
    const pixel_t       em        = fm.font_size;
    const pixel_t       baseline  = pos.y + pos.height - fm.descent;
    const auto&         given     = css.get_text_decoration_thickness();
    pixel_t             thickness = std::max(1_px, em / 14_px);
    if(!given.is_predefined())
        thickness = std::max(1_px, given.calc_percent(em));
    web_color line_color = css.get_text_decoration_color();
    if(line_color == web_color::current_color)
        line_color = color;
    auto line = [&](pixel_t y) {
        background_layer layer;
        layer.border_box = layer.clip_box = layer.origin_box = position(pos.x, y, pos.width, thickness);
        container->draw_solid_fill(hdc, layer, line_color);
    };
    if(lines & text_decoration_line_underline)
        line(baseline + std::max(1_px, fm.descent * pixel_t(0.35f)));
    if(lines & text_decoration_line_line_through)
        line(baseline - fm.ascent * pixel_t(0.3f) - thickness / 2_px);
    if(lines & text_decoration_line_overline)
        line(pos.y);
}

namespace
{
    // A text node's style until compute_styles gives it its parent's text_css().
    const std::shared_ptr<litehtml::css_properties>& unstyled_text_css()
    {
        static const auto& css = *new std::shared_ptr<litehtml::css_properties>([] {
            auto c = std::make_shared<litehtml::css_properties>();
            c->set_display(litehtml::display_inline_text);
            return c;
        }());
        return css;
    }
} // namespace

litehtml::el_text::el_text(const char* text, const document::ptr& doc) :
    element(doc)
{
    if(text)
    {
        m_text = text;
    }
    m_use_transformed = false;
    m_draw_spaces     = true;
    m_css             = unstyled_text_css();
}

void litehtml::el_text::get_content_size(size& sz, pixel_t /*max_width*/)
{
    sz = m_size;
}

void litehtml::el_text::get_text(std::string& text) const
{
    text += m_text;
}

int litehtml::el_text::strong_direction() const
{
    if(m_strong_direction != 2)
        return m_strong_direction;
    m_strong_direction = 0;
    for(size_t i = 0; i < m_text.size();)
    {
        unsigned char c = m_text[i];
        if(c < 0x80)
        {
            if((c | 0x20) >= 'a' && (c | 0x20) <= 'z')
            {
                m_strong_direction = -1;
                break;
            }
            i++;
            continue;
        }
        size_t   n  = std::min<size_t>((c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4, m_text.size() - i);
        uint32_t cp = n == 2 ? c & 0x1F : n == 3 ? c & 0x0F : c & 0x07;
        for(size_t k = 1; k < n; k++)
            cp = (cp << 6) | (static_cast<unsigned char>(m_text[i + k]) & 0x3F);
        i += n;
        // Hebrew, Arabic, Syriac, Thaana, NKo, Samaritan and their presentation forms
        if((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF) ||
           (cp >= 0x10800 && cp <= 0x10FFF) || (cp >= 0x1E800 && cp <= 0x1EFFF))
        {
            m_strong_direction = 1;
            break;
        }
        // Not punctuation, symbols, combining marks, variation selectors or emoji: a letter of a left to right script.
        if(cp >= 0xC0 && cp != 0xD7 && cp != 0xF7 && !(cp >= 0x0300 && cp <= 0x036F) && !(cp >= 0x2000 && cp <= 0x2BFF) &&
           !(cp >= 0x3000 && cp <= 0x303F) && !(cp >= 0xFE00 && cp <= 0xFE6F) && !(cp >= 0xFF00 && cp <= 0xFF20) && cp < 0x1F000)
        {
            m_strong_direction = -1;
            break;
        }
    }
    return m_strong_direction;
}

void litehtml::el_text::set_text(const std::string& text)
{
    m_text = text;
    m_run.reset();
    m_tate_chu_yoko.clear();
    m_strong_direction = 2;
    m_comma_period     = 2;
    m_transformed_text.clear();
    m_use_transformed = false;
    m_draw_spaces     = true;
    m_size            = size();
    m_measured_font   = 0;
    m_breaker.reset();
    m_hyphenation.reset();
    mark_layout_dirty();
    m_css = unstyled_text_css();
}

void litehtml::el_text::compute_styles(bool /*recursive*/)
{
    mark_layout_dirty();
    m_hyphenation.reset();
    m_comma_period = 2;
    element::ptr el_parent = parent();
    // Every text child of an element has the same style: the parent's text_css(), one object for all of them.
    if(el_parent)
        m_css = el_parent->text_css();
    else
        css_w().set_float(float_none);

    if(m_css->get_text_transform() != text_transform_none)
    {
        m_transformed_text = m_text;
        m_use_transformed  = true;
        get_document()->container()->transform_text(m_transformed_text, m_css->get_text_transform());
    } else
    {
        m_use_transformed = false;
    }

    if(is_white_space())
    {
        m_transformed_text = " ";
        m_use_transformed  = true;
    } else
    {
        if(m_text == "\t")
        {
            m_transformed_text = "    ";
            m_use_transformed  = true;
        }
        if(m_text == "\n" || m_text == "\r")
        {
            m_transformed_text = "";
            m_use_transformed  = true;
        }
    }

    font_metrics fm;
    uint_ptr     font = 0;
    if(el_parent)
    {
        font = el_parent->css().get_font();
        fm   = el_parent->css().get_font_metrics();
    }

    // Tate-chu-yoko: the tokens of its text set upright in one em, found in its text node's whole text, where the
    // characters around it decide where a token ends (1 before ２ is not one).
    std::vector<cjk::span> tcy;
    const std::string&     shown = display_text();
    if(el_parent && el_parent->css().is_vertical_rl() && el_parent->css().get_text_orientation() != text_orientation_sideways &&
       !is_white_space() && !is_break() && !shown.empty())
    {
        if(el_parent->css().combines_upright())
            tcy.push_back({0, shown.size()});
        else if(el_parent->css().get_text_combine() == text_combine_digits ||
                (get_document()->get_tate_chu_yoko() == tate_chu_yoko_mode::automatic && !in_script(el_parent)))
        {
            if(m_run && !m_use_transformed && m_run_end <= m_run->text.size())
                for(const auto& t : cjk::tate_chu_yoko(m_run->text, m_run_begin, m_run_end))
                    tcy.push_back({t.from - m_run_begin, t.to - m_run_begin});
            else
                tcy = cjk::tate_chu_yoko(shown, 0, shown.size());
            if(!tcy.empty())
            {
                const bool at_run_start = !m_run || m_use_transformed || m_run_begin == 0;
                const bool at_run_end   = !m_run || m_use_transformed || m_run_end == m_run->text.size();
                tcy.erase(std::remove_if(tcy.begin(), tcy.end(), [&](const cjk::span& s) {
                              if(s.to - s.from != 1)
                                  return false;
                              const unsigned char ch = static_cast<unsigned char>(shown[s.from]);
                              if(!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')))
                                  return false;
                              if(s.from == 0 && at_run_start && sibling_blocks_upright_latin(this, false))
                                  return true;
                              if(s.to == shown.size() && at_run_end && sibling_blocks_upright_latin(this, true))
                                  return true;
                              return false;
                          }),
                          tcy.end());
            }
        }
    }
    if(tcy != m_tate_chu_yoko)
    {
        m_tate_chu_yoko = std::move(tcy);
        m_measured_font = 0;
    }
    if(is_break() || !font)
    {
        m_size.height      = 0;
        m_size.width       = 0;
        m_measured_font    = 0;
    } else
    {
        m_size.height = fm.height;
        const int transform = m_use_transformed ? (is_white_space() ? -2 : int(m_css->get_text_transform())) : -3;
        if(m_measured_font != font || m_measured_transform != transform)
        {
            m_breaker.reset();
            m_size.width = -1_px;
            m_end_extra  = 0_px;
            if(m_run && !m_use_transformed && !el_parent->css().is_vertical_rl() && m_run_end <= m_run->text.size())
            {
                // The piece's share of its shaped run (font kerning with its neighbours, as browsers break a shaped
                // text node). Not for vertical text: the backend shapes it horizontally, and a vertical run (shaped top
                // to bottom, as Blink does) has no pair adjustments to take from a horizontal shaping.
                const std::vector<pixel_t>* prefix = nullptr;
                for(const auto& entry : m_run->advances)
                    if(entry.first == font)
                        prefix = &entry.second;
                if(!prefix)
                {
                    m_run->advances.emplace_back(font, std::vector<pixel_t>());
                    if(!get_document()->container()->text_advances(m_run->text, font, m_run->advances.back().second))
                        m_run->advances.back().second.clear();
                    prefix = &m_run->advances.back().second;
                }
                // A piece cut inside a cluster (a ligature across a break opportunity: ―― in a CJK font, ff across
                // a soft hyphen) has no share of the run: it is drawn alone, and measured so.
                if(prefix->size() == m_run->text.size() + 1 && !std::isnan(float((*prefix)[m_run_begin])) &&
                   !std::isnan(float((*prefix)[m_run_end])))
                {
                    m_size.width = (*prefix)[m_run_end] - (*prefix)[m_run_begin];
                    m_end_extra  = get_document()->container()->text_width(m_text.c_str(), font) - m_size.width;
                }
            }
            if(m_size.width < 0_px)
            {
                // Vertical text as draw_vertical places it: its upright characters not kerned, its tate-chu-yoko
                // tokens an em each.
                const std::string& measured = m_use_transformed ? m_transformed_text : m_text;
                m_size.width = el_parent->css().is_vertical_rl()
                                   ? vertical_advance(get_document()->container(), measured, measured.size(),
                                                      el_parent->css().get_text_orientation(), font,
                                                      el_parent->css().get_font_upright(),
                                                      fm.font_size + el_parent->css().get_letter_spacing(), m_tate_chu_yoko)
                                   : get_document()->container()->text_width(measured.c_str(), font);
            }
            if(ends_with_soft_hyphen() && !el_parent->css().is_vertical_rl())
                m_end_extra = get_document()->container()->text_width(hyphenated(display_text()).c_str(), font) - m_size.width;
            m_measured_font      = font;
            m_measured_transform = transform;
        }
    }
    m_draw_spaces = fm.draw_spaces;
}

const std::vector<size_t>& litehtml::el_text::hyphenation_points()
{
    if(m_hyphenation)
        return *m_hyphenation;
    m_hyphenation.emplace();
    element::ptr el_parent = parent();
    if(!el_parent || is_white_space() || is_break() || el_parent->css().is_vertical_rl())
        return *m_hyphenation;
    const css_properties& css   = el_parent->css();
    document_container*   cont  = get_document()->container();
    const bool            on    = css.get_hyphens() == hyphens_auto ||
                                  (css.get_hyphens() == hyphens_initial &&
                                   is_one_of(css.get_text_align(), text_align_justify, text_align_justify_all) &&
                                   cont->hyphenate_justified());
    const std::string&    shown = display_text();
    if(!on || shown.find("\xC2\xAD") != std::string::npos)
        return *m_hyphenation;
    // A whole word only: after a space, an element's start or a dash; not the rest of a word after a soft hyphen, nor
    // the part of a URL after its / (the piece before this one ends there).
    const auto& siblings = el_parent->children();
    auto        self     = std::find_if(siblings.begin(), siblings.end(), [this](const element::ptr& e) { return e.get() == this; });
    if(self != siblings.begin() && self != siblings.end())
        if(auto before = std::dynamic_pointer_cast<el_text>(*std::prev(self)); before && !before->is_white_space())
        {
            const std::string& prev = before->display_text();
            const bool dash = (!prev.empty() && prev.back() == '-') ||
                              (prev.size() >= 3 && prev.compare(prev.size() - 3, 2, "\xE2\x80") == 0 &&
                               (prev.back() == '\x90' || prev.back() == '\x93' || prev.back() == '\x94'));
            if(!dash)
                return *m_hyphenation;
        }
    // Explicit empty lang="" marks unknown and skips cont->get_language.
    const std::string language = el_parent->resolved_lang();
    // Untagged paragraph containing Japanese prose skips fallback English hyphenation.
    if(language.empty())
    {
        element::ptr block = el_parent;
        while(block && block->parent() && block->css().get_display() == display_inline)
            block = block->parent();
        if(block && block_has_japanese_prose(block))
            return *m_hyphenation;
    }
    cont->hyphenate(shown, language, *m_hyphenation);
    return *m_hyphenation;
}

std::shared_ptr<litehtml::text_breaker> litehtml::el_text::breaker()
{
    if(!m_breaker)
        m_breaker = doc_ptr()->container()->create_text_breaker(display_text(), css().get_font());
    return m_breaker;
}

litehtml::pixel_t litehtml::el_text::selection_center(const std::string& shown, const position& box) const
{
    const auto& style = parent()->css();
    const auto& fm = style.get_font_metrics();
    auto* doc = doc_ptr();
    auto* container = doc->container();
    const pixel_t top = doc->vertical() ? snap_text_top(box.y, css().get_font_metrics()) : box.y;
    const pixel_t baseline = top + box.height - fm.descent;
    if(doc->vertical() && style.is_vertical_rl())
    {
        const auto orientation = style.get_text_orientation();
        if(orientation == text_orientation_upright || !m_tate_chu_yoko.empty())
            return central_baseline(container, shown, style, baseline);
        if(orientation == text_orientation_mixed)
            for(size_t i = 0, n = 0; i < shown.size(); i += n)
            {
                const auto cp = code_point_at(shown, i, n);
                if(drawn_upright(container, orientation, cp, shown.substr(i, n), style.get_font()))
                    return central_baseline(container, shown, style, baseline);
            }
    }
    pixel_t center;
    if(!container->text_ideographic_center(shown, style.get_font(), center))
        center = fm.em_top() - fm.font_size / 2_px;
    return baseline - center;
}

void litehtml::el_text::draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip,
                             const std::shared_ptr<render_item>& ri)
{
    if(is_white_space() && !m_draw_spaces)
    {
        return;
    }

    const auto text_item = std::dynamic_pointer_cast<render_text>(ri);
    if(text_item && !text_item->fragments.empty())
    {
        for(const auto& fragment : text_item->fragments)
            draw(hdc, x, y, clip, fragment);
        return;
    }

    position pos  = ri->pos();
    pos.x        += x;
    pos.y        += y;
    // The line's top is on a device pixel, as Chromium paints text.
    pos.y = snap_text_top(pos.y, css().get_font_metrics());

    position ink = pos;
    {
        pixel_t slack = std::max(pixel_t(4), ink.height / 2_px);
        if(auto owner = parent())
        {
            float reach = 0;
            for(const auto& shadow : owner->css().get_text_shadows())
                reach = std::max(reach, std::abs(shadow.blur.val()) * 2 + std::abs(shadow.spread.val()) +
                                           std::max(std::abs(shadow.x.val()), std::abs(shadow.y.val())));
            slack += pixel_t(reach);
        }
        ink.x     -= slack;
        ink.y     -= slack;
        ink.width += slack * 2_px;
        ink.height += slack * 2_px;
    }
    if(ink.does_intersect(clip))
    {
        element::ptr el_parent = parent();
        if(el_parent)
        {
            document* doc = doc_ptr();

            uint_ptr font = el_parent->css().get_font();
            if(font)
            {
                web_color color = el_parent->css().get_color();
                const std::string& shown = text_item && text_item->is_fragment ? text_item->fragment_text : display_text();
                const pixel_t      gap   = text_item ? text_item->justify_gap : 0_px;
                static const std::vector<char_trim> none;
                const auto&        trims = text_item && !text_item->is_fragment ? text_item->trims : none;
                if(text_item && text_item->cut >= 0)
                {
                    // text-overflow: ellipsis cut it (render_item_inline_context::apply_ellipsis).
                    if(text_item->cut > 0)
                        doc->container()->draw_text(hdc, shown.substr(0, text_item->cut).c_str(), font, color, pos);
                } else if(doc->vertical() && el_parent->css().is_vertical_rl())
                {
                    static const std::vector<cjk::span> no_tokens;
                    const auto& tcy = text_item && text_item->is_fragment ? no_tokens : m_tate_chu_yoko;
                    draw_vertical(doc, hdc, shown, el_parent->css(), color, pos, gap, trims, tcy);
                    draw_vertical_lines(doc, hdc, shown, el_parent->css(), color, pos);
                    draw_emphasis(doc, hdc, shown, el_parent->css(), pos, true, gap, trims, tcy);
                } else if(text_item && text_item->hyphen)
                {
                    draw_justified(*this, hdc, hyphenated(shown), font, el_parent->css().get_font_half(), color, pos, gap, trims);
                } else
                {
                    draw_justified(*this, hdc, shown, font, el_parent->css().get_font_half(), color, pos, gap, trims);
                    draw_emphasis(doc, hdc, shown, el_parent->css(), pos, false, gap, trims, {});
                }
            }
        }
    }
}

litehtml::pixel_t litehtml::el_text::advance_to(const std::string& shown, size_t bytes) const
{
    if(bytes == 0)
        return 0_px;
    element::ptr   el_parent = parent();
    const uint_ptr font      = el_parent ? el_parent->css().get_font() : 0;
    if(el_parent && el_parent->css().is_vertical_rl())
    {
        static const std::vector<cjk::span> no_tokens;
        const css_properties& css = el_parent->css();
        return vertical_advance(get_document()->container(), shown, bytes, css.get_text_orientation(), font,
                                css.get_font_upright(), css.get_font_metrics().font_size + css.get_letter_spacing(),
                                shown == display_text() ? m_tate_chu_yoko : no_tokens);
    }
    if(!m_use_transformed && m_run && bytes <= shown.size() && m_run_end - m_run_begin == shown.size() && shown == m_text)
        for(const auto& entry : m_run->advances)
            if(entry.first == font && entry.second.size() == m_run->text.size() + 1)
            {
                const pixel_t from = entry.second[m_run_begin], to = entry.second[m_run_begin + bytes];
                if(!std::isnan(float(from)) && !std::isnan(float(to)))
                    return to - from;
            }
    return get_document()->container()->text_width(shown.substr(0, bytes).c_str(), font);
}

litehtml::pixel_t litehtml::justify_shift(const std::string& text, size_t at, pixel_t gap, bool after_gap)
{
    if(gap == 0_px)
        return 0_px;
    const std::vector<size_t> gaps = cjk::justifiable_gaps(text);
    const auto end = after_gap ? std::upper_bound(gaps.begin(), gaps.end(), at) : std::lower_bound(gaps.begin(), gaps.end(), at);
    return gap * pixel_t(float(end - gaps.begin()));
}

litehtml::pixel_t litehtml::trim_shift(const std::vector<char_trim>& trims, size_t at)
{
    pixel_t shift = 0_px;
    for(const auto& t : trims)
        if(t.at < at)
            shift += t.start + t.end;
    return shift;
}

char32_t litehtml::el_text::rule_char(char32_t c) const
{
    if((c != 0xFF0C && c != 0xFF0E) || get_document()->get_comma_period() != comma_period::jlreq)
        return c;
    // Whether it is horizontal Japanese text, found once after compute_styles.
    if(m_comma_period == 2)
    {
        const element::ptr el_parent = parent();
        bool               on        = el_parent && !el_parent->css().is_vertical_rl();
        if(on)
        {
            // The language: the nearest lang or xml:lang, else the container's.
            const std::string language = el_parent->resolved_lang();
            on = language.size() >= 2 && (language[0] | 0x20) == 'j' && (language[1] | 0x20) == 'a' &&
                 (language.size() == 2 || language[2] == '-' || language[2] == '_');
        }
        m_comma_period = on ? 1 : 0;
    }
    return m_comma_period ? (c == 0xFF0C ? char32_t(0x3001) : char32_t(0x3002)) : c;
}

std::vector<litehtml::char_trim> litehtml::el_text::compression(const std::string& shown, char32_t before, char32_t after,
                                                                uint8_t first, uint8_t last, bool after_solid) const
{
    std::vector<char_trim> out;
    element::ptr           el_parent = parent();
    if(!el_parent || shown.empty())
        return out;
    std::vector<std::pair<size_t, char32_t>> chars;
    for(size_t i = 0, n = 0; i < shown.size(); i += n)
        chars.push_back({i, code_point_at(shown, i, n)});
    const bool    latin    = get_document()->get_latin_spacing() == latin_spacing::quarter;
    const bool    dividing = get_document()->get_dividing_space() == dividing_space::full_em;
    const bool    compress = get_document()->get_punctuation_compression() == punctuation_compression::jlreq;
    const pixel_t em    = el_parent->css().get_font_metrics().font_size;
    for(size_t k = 0; k < chars.size(); k++)
    {
        const char32_t prev = rule_char(k ? chars[k - 1].second : before);
        const char32_t next = rule_char(k + 1 < chars.size() ? chars[k + 1].second : after);
        const char32_t self = rule_char(chars[k].second);
        const uint8_t  at   = (k == 0 ? first : 0) | (k + 1 == chars.size() ? last : 0);
        // A tate-chu-yoko token's characters are set together in their em.
        if(std::any_of(m_tate_chu_yoko.begin(), m_tate_chu_yoko.end(),
                       [&](const cjk::span& t) { return t.from <= chars[k].first && chars[k].first < t.to; }))
            continue;
        const cjk::trim t   = compress ? cjk::compression(prev, self, next, at) : cjk::trim{};
        // JLReq 3.2.6 ④: a quarter em after it where Japanese meets Latin, not before a tate-chu-yoko token.
        const bool next_upright = k + 1 < chars.size()
                                      ? std::any_of(m_tate_chu_yoko.begin(), m_tate_chu_yoko.end(),
                                                    [&](const cjk::span& s) { return s.from <= chars[k + 1].first && chars[k + 1].first < s.to; })
                                      : after_solid;
        const bool space = latin && !next_upright && cjk::latin_space_after(self, next, at);
        // JLReq 3.1.6 ①: dividing space after ？！ ending a sentence (1.0em, or 0.5em before full-width opening bracket).
        const float div_em = dividing ? cjk::dividing_space_em(self, next, at) : 0.0f;
        // JLReq 3.1.6 (hyphens): trim full-width ‐ (0.25em) and ゠ (0.50em) when the font draws them full-width.
        const float hyp_em = compress && t.start == 0 && t.end == 0 ? cjk::hyphen_target_em(self) : 0.0f;
        if(t.start == 0 && t.end == 0 && !space && div_em <= 0.0f && hyp_em <= 0.0f)
            continue;
        const size_t  from    = chars[k].first;
        const size_t  to      = k + 1 < chars.size() ? chars[k + 1].first : shown.size();
        const pixel_t advance = char_advance(shown, from, to);
        pixel_t       start   = advance * pixel_t(t.start);
        pixel_t       end     = advance * pixel_t(t.end) - (space ? em / 4_px : 0_px) - (div_em > 0.0f ? em * pixel_t(div_em) : 0_px);
        if(hyp_em > 0.0f && advance >= em * pixel_t(0.9f))
        {
            const pixel_t trim_each = (advance - em * pixel_t(hyp_em)) / 2_px;
            start += trim_each;
            end   += trim_each;
        }
        if(start == 0_px && end == 0_px)
            continue;
        out.push_back({from, start, end});
    }
    return out;
}

litehtml::pixel_t litehtml::el_text::char_advance(const std::string& shown, size_t from, size_t to) const
{
    // The character's own advance: compression and squeezing take a share of it, not of the letter-spacing after it
    // (which the container's widths include).
    const css_properties& css = parent()->css();
    return css.is_vertical_rl() && css.get_text_orientation() == text_orientation_upright
               ? css.get_font_metrics().font_size
               : get_document()->container()->text_width(shown.substr(from, to - from).c_str(), css.get_font()) - css.get_letter_spacing();
}

std::vector<litehtml::char_squeeze> litehtml::el_text::squeezable(const std::string& shown, const std::vector<char_trim>& trims,
                                                                  uint8_t first, uint8_t last) const
{
    std::vector<char_squeeze> out;
    if(!parent() || shown.empty())
        return out;
    const pixel_t em = parent()->css().get_font_metrics().font_size;
    for(size_t i = 0, n = 0; i < shown.size(); i += n)
    {
        const char32_t c = rule_char(code_point_at(shown, i, n));
        // The quarter em between Japanese and Latin after it (compression's negative end): to an eighth, last (3.8.3).
        for(const auto& t : trims)
            if(t.at == i && t.end < 0_px && !(i + n == shown.size() && (last & cjk::line_end)) &&
               !cjk::dividing_space_after(c, U'あ', cjk::line_middle))  // not ？！'s full-width space, which stays
                if(const pixel_t room = std::min(-t.end, em / 4_px) - em / 8_px; room > 0_px)
                    out.push_back({i, 0_px, room, cjk::squeeze_step::latin});
        if(!(cjk::classify(c) & (cjk::opening | cjk::closing | cjk::middle_dot | cjk::full_stop_comma)))
            continue;
        if(std::any_of(m_tate_chu_yoko.begin(), m_tate_chu_yoko.end(),
                       [&](const cjk::span& t) { return t.from <= i && i < t.to; }))
            continue;
        const pixel_t    advance = char_advance(shown, i, i + n);
        cjk::trim        taken;
        for(const auto& t : trims)
            if(t.at == i && advance > 0_px)
                taken = {float(t.start / advance), float(t.end / advance)};
        const uint8_t    at = (i == 0 ? first : 0) | (i + n == shown.size() ? last : 0);
        const cjk::squeeze q = cjk::squeezable(c, taken, at);
        if(q.step != cjk::squeeze_step::none && (q.start > 0 || q.end > 0))
            out.push_back({i, advance * pixel_t(q.start), advance * pixel_t(q.end), q.step});
    }
    return out;
}

void litehtml::render_text::compress(uint8_t first, uint8_t last)
{
    const pixel_t was  = trim_shift(trims, SIZE_MAX);
    auto          text = std::dynamic_pointer_cast<el_text>(src_el());
    if(text && !is_fragment && !text->is_white_space() && !text->is_break())
        trims = text->compression(text->display_text(), before, after, first, last, after_solid);
    else
        trims.clear();
    pos().width += was - trim_shift(trims, SIZE_MAX);
}

std::string litehtml::el_text::dump_get_name()
{
    return "text: \"" + get_escaped_string(m_text) + "\"";
}

std::vector<std::tuple<std::string, std::string>> litehtml::el_text::dump_get_attrs()
{
    return {};
}
