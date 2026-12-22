#ifndef LITEHTML_DOCUMENT_CONTAINER_H
#define LITEHTML_DOCUMENT_CONTAINER_H

#include "types.h"
#include "web_color.h"
#include "background.h"
#include "borders.h"
#include "css_effects.h"
#include "element.h"
#include "font_description.h"
#include <memory>
#include <functional>

namespace litehtml
{
    class text_breaker
    {
      public:
        virtual ~text_breaker() = default;
        virtual size_t fit(size_t start, pixel_t width) = 0;
        virtual pixel_t minimum_width() = 0;
    };

    struct list_marker
    {
        std::string     image;
        const char*     baseurl;
        list_style_type marker_type;
        web_color       color;
        position        pos;
        int             index;
        uint_ptr        font;
    };

    enum mouse_event
    {
        mouse_event_enter,
        mouse_event_leave,
    };

    // call back interface to draw text, images and other elements
    class document_container
    {
      public:
        virtual litehtml::uint_ptr create_font(const font_description& descr, const document* doc,
                                               litehtml::font_metrics* fm)                                          = 0;
        virtual void               delete_font(litehtml::uint_ptr hFont)                                            = 0;
        /// The text's advance, the font's letter-spacing (font_description::letter_spacing) after each of its
        /// characters included, as a browser measures it (el_text takes it back out where a glyph's own advance counts:
        /// an upright glyph's place in vertical text, punctuation compression).
        virtual pixel_t            text_width(const char* text, litehtml::uint_ptr hFont)                           = 0;
        virtual std::shared_ptr<text_breaker> create_text_breaker(const std::string&, uint_ptr) { return nullptr; }
        /// `text` shaped as one run in `hFont`, as a browser shapes a text node before it breaks it into lines (font
        /// kerning between the pieces included): `prefix[b]` is the advance of the text before byte `b` (text.size() + 1
        /// entries; meaningful at character boundaries), NaN inside a cluster (between a ligature's characters): a piece
        /// cut there is measured alone. False when the container does not shape runs: each piece is then measured
        /// alone (text_width).
        virtual bool text_advances(const std::string& /*text*/, uint_ptr /*hFont*/, std::vector<pixel_t>& /*prefix*/) { return false; }
        /// The largest ascent and descent of the fonts `text` is drawn with in `hFont` when fallback fonts draw some of it
        /// and reach above or below `hFont`'s own; false when `hFont`'s metrics already cover it. A line of
        /// `line-height: normal` makes room for them (CSS Inline 3 §4.2), as Blink does.
        /// Whether the font `text` (one character) is drawn with in `hFont` has a vertical form for it (OpenType vert or
        /// vrt2). Without one, a character UAX #50 turns in vertical text (Tr: … ‥, brackets) is drawn sideways, as
        /// Blink draws it: a Latin font's … upright is three dots across the column.
        virtual bool has_vertical_form(const char* /*text*/, uint_ptr /*hFont*/) { return true; }
        /// Whether the font `text` (one punctuation mark) is drawn with in `hFont` has a half-width form for it: OpenType
        /// halt, or vhal for its upright vertical form when `vertical`. With one, a mark that punctuation compression
        /// halves is drawn with that feature (css_properties::get_font_half); without, its full-width glyph is moved back
        /// by the half it gives up.
        virtual bool has_half_width_form(const char* /*text*/, uint_ptr /*hFont*/, bool /*vertical*/) { return false; }
        virtual bool text_used_extents(const char* /*text*/, uint_ptr /*hFont*/, pixel_t& /*ascent*/, pixel_t& /*descent*/) { return false; }
        /// Ideographic em-box centre above the horizontal baseline of the face drawing this run.
        virtual bool text_ideographic_center(const std::string& /*text*/, uint_ptr /*font*/, pixel_t& /*center*/) { return false; }
        virtual void               draw_text(litehtml::uint_ptr hdc, const char* text, litehtml::uint_ptr hFont,
                                             litehtml::web_color color, const litehtml::position& pos)              = 0;
        virtual pixel_t            pt_to_px(float pt) const                                                         = 0;
        virtual pixel_t            get_default_font_size() const                                                    = 0;
        virtual const char*        get_default_font_name() const                                                    = 0;
        virtual void               draw_list_marker(litehtml::uint_ptr hdc, const litehtml::list_marker& marker)    = 0;
        virtual void               load_image(const char* src, const char* baseurl, bool redraw_on_ready)           = 0;
        virtual void               get_image_size(const char* src, const char* baseurl, litehtml::size& sz)         = 0;
        virtual std::string        get_image_aspect(const char* /*src*/) { return {}; }
        virtual void draw_image(litehtml::uint_ptr hdc, const background_layer& layer, const std::string& url,
                                const std::string& base_url)                                                        = 0;
        virtual void draw_solid_fill(litehtml::uint_ptr hdc, const background_layer& layer, const web_color& color) = 0;
        virtual void draw_linear_gradient(litehtml::uint_ptr hdc, const background_layer& layer,
                                          const background_layer::linear_gradient& gradient)                        = 0;
        virtual void draw_radial_gradient(litehtml::uint_ptr hdc, const background_layer& layer,
                                          const background_layer::radial_gradient& gradient)                        = 0;
        virtual void draw_conic_gradient(litehtml::uint_ptr hdc, const background_layer& layer,
                                         const background_layer::conic_gradient& gradient)                          = 0;
        virtual void draw_borders(litehtml::uint_ptr hdc, const litehtml::borders& borders,
                                  const litehtml::position& draw_pos, bool root)                                    = 0;

        virtual void set_caption(const char* caption)                                                       = 0;
        virtual void set_base_url(const char* base_url)                                                     = 0;
        virtual void link(const std::shared_ptr<litehtml::document>& doc, const litehtml::element::ptr& el) = 0;
        virtual void on_anchor_click(const char* url, const litehtml::element::ptr& el)                     = 0;
        virtual bool on_element_click(const litehtml::element::ptr& /*el*/)
        {
            return false;
        };
        virtual void on_mouse_event(const litehtml::element::ptr& el, litehtml::mouse_event event)        = 0;
        virtual void set_cursor(const char* cursor)                                                       = 0;
        virtual void transform_text(std::string& text, litehtml::text_transform tt)                       = 0;
        virtual void import_css(std::string& text, const std::string& url, std::string& baseurl)          = 0;
        virtual void set_clip(const litehtml::position& pos, const litehtml::border_radiuses& bdr_radius) = 0;
        virtual void del_clip()                                                                           = 0;
        virtual void suspend_clips() {}
        virtual void resume_clips() {}
        virtual void get_viewport(litehtml::position& viewport) const                                     = 0;
        virtual litehtml::element::ptr create_element(const char* tag_name, const litehtml::string_map& attributes,
                                                      const std::shared_ptr<litehtml::document>& doc)     = 0;

        virtual void        get_media_features(litehtml::media_features& media) const       = 0;
        virtual void        get_language(std::string& language, std::string& culture) const = 0;
        virtual std::string resolve_color(const std::string& /*color*/) const
        {
            return {};
        }
        virtual void split_text(const char* text, const std::function<void(const char*)>& on_word,
                                const std::function<void(const char*)>& on_space);
        /// hyphens: auto: where a line may break inside `word` (a piece split_text cut, punctuation and all) with a
        /// hyphen, as byte offsets into it, ascending. `language` is its element's (the nearest lang or xml:lang; empty
        /// when none says). None by default: the container has the hyphenation patterns, and knows their languages.
        virtual void hyphenate(const std::string& /*word*/, const std::string& /*language*/, std::vector<size_t>& /*points*/) {}
        /// Whether justified text is hyphenated as with hyphens: auto where the book declares no hyphens (a reader's
        /// default, as Apple Books has it).
        virtual bool hyphenate_justified() const { return false; }
        virtual void draw_box_shadow(litehtml::uint_ptr /*hdc*/, const position& /*box*/,
                                     const border_radiuses& /*radius*/, const shadow_paint& /*shadow*/)
        {
        }
        virtual void set_clip_path(const vector_path& path) {}
        virtual bool point_in_clip_path(const vector_path& path, pixel_t x, pixel_t y) { return true; }
        virtual void begin_group(litehtml::uint_ptr /*hdc*/, const paint_group& /*group*/) {}
        virtual void draw_filtered(litehtml::uint_ptr hdc, const filter_paint& /*filter*/,
                                   const std::function<void(litehtml::uint_ptr)>& paint)
        {
            paint(hdc);
        }
        virtual void draw_backdrop(litehtml::uint_ptr /*hdc*/, const filter_paint& /*filter*/) {}
        virtual void draw_path(litehtml::uint_ptr /*hdc*/, const vector_path& /*path*/) {}
        /// An <svg> element about to be drawn in `pos` (its box, document coordinates): true when the container drew it
        /// itself (el_svg then draws none of it), false for el_svg to draw its shapes.
        virtual bool draw_svg(litehtml::uint_ptr /*hdc*/, const std::shared_ptr<element>& /*svg*/, const position& /*pos*/) { return false; }
        virtual void end_group(litehtml::uint_ptr /*hdc*/) {}
        virtual bool draw_cached(litehtml::uint_ptr /*hdc*/, const position& /*box*/, uint64_t /*key*/,
                                 const std::function<void(litehtml::uint_ptr)>& /*paint*/)
        {
            return false;
        }
        virtual void draw_isolated(litehtml::uint_ptr hdc, const position& /*box*/, const std::function<void(litehtml::uint_ptr)>& paint)
        {
            paint(hdc);
        }

        virtual bool sanitize_element(std::string& /*tag*/, bool /*svg*/, string_map& /*attrs*/) { return true; }
        virtual bool sanitize_declaration(const std::string& /*name*/, const css_token_vector& /*value*/) { return true; }
        virtual bool sanitize_at_rule(const std::string& /*name*/) { return true; }
        /// An @font-face rule: its declarations as written, and the URL its src() resolves against.
        virtual void font_face(const std::string& /*declarations*/, const std::string& /*baseurl*/) {}
        virtual void sanitizer_limit(const char* /*what*/) {}
        virtual void trusted_styles(bool /*trusted*/) {}
        /// Non-zero: a promise that, under this number, import_css() gives the same text for the same URL and every
        /// other call a stylesheet's parse makes (font_face, sanitize_*) has the same effect as the first time. Then
        /// documents of this container share one parse of their stylesheets even when the sheets use @import, @media
        /// or viewport units (keyed by the media features too; the documents share the parsed sheets' media lists,
        /// so rebuild them on a media change instead of calling media_changed()). A number is never reused; call
        /// document::release_stylesheet_scope() with it when the container goes.
        virtual uint64_t stylesheet_cache_scope() const { return 0; }
        virtual bool controls_active() const { return false; }
        virtual web_color control_accent() const { return web_color(0, 122, 255); }

      protected:
        virtual ~document_container() = default;
    };
} // namespace litehtml

#endif // LITEHTML_DOCUMENT_CONTAINER_H
