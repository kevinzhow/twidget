#ifndef LITEHTML_DOCUMENT_H
#define LITEHTML_DOCUMENT_H

#include "stylesheet.h"
#include "css_properties.h"
#include "encodings.h"
#include "font_description.h"
#include "master_css.h"
#include "types.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <map>
#include <unordered_set>
#include <vector>

using GumboOutput = struct GumboInternalOutput;

namespace litehtml
{
    struct css_text
    {
        using vector = std::vector<css_text>;

        std::string text;
        std::string baseurl;
        std::string media;

        css_text() = default;

        css_text(const char* txt, const char* url, const char* media_str) :
            text(txt ? txt : ""),
            baseurl(url ? url : ""),
            media(media_str ? media_str : "")
        {
        }
    };

    class dumper
    {
      public:
        virtual ~dumper()                                                        = default;
        virtual void begin_node(const std::string& descr)                        = 0;
        virtual void end_node()                                                  = 0;
        virtual void begin_attrs_group(const std::string& descr)                 = 0;
        virtual void end_attrs_group()                                           = 0;
        virtual void add_attr(const std::string& name, const std::string& value) = 0;
    };

    class html_tag;
    class render_item;

    /// Where an opening bracket that starts a paragraph is set (JLReq 3.1.5; a wrapped line's is always 天ツキ, flush):
    /// ① its ink a full em from the line head (改行行頭 全角アキ, JIS X 4051), or ③ half an em (二分アキ, as novels
    /// set dialogue). Only for a paragraph with less than an em of indent of its own in a book that indents its
    /// paragraphs (line_box::set_paragraph_start).
    enum class paragraph_brackets : uint8_t
    {
        full_em,  ///< ①
        half_em,  ///< ③
    };

    /// Line adjustment (JLReq 3.8). jlreq: a line over-full by no more than the adjustable space of its punctuation
    /// squeezes that space in JLReq's order to take the character in (追込み) before it pushes it on (追出し), and a
    /// justified line widens no gap next to brackets, 、。 or middle dots (3.1.11 ②), Latin gaps first (3.8.4). even:
    /// the line breaks where the character does not fit, and justify spreads the space evenly over every gap.
    enum class line_adjustment : uint8_t
    {
        jlreq,
        even,
    };

    /// Ruby overhang (JLReq 3.3.8): a ruby longer than its base overhangs the kana next to it (rule 2), never a kanji
    /// (rule 1); punctuation: also into the half em of 」、。 before it and 「 after it (rule 3), onto …… ―― (rule 4), middle
    /// dots (rule 5), and 「 before it or 」、。 after it (rule 6), each up to one ruby character.
    enum class ruby_overhang : uint8_t
    {
        punctuation,
        kana,
    };

    /// How a <ruby> of several base and annotation pairs (熟語ルビ, jukugo ruby) breaks across lines (JLReq 3.1.10 ⑦,
    /// 3.3.7). per_base: between its base units, never inside one; a reading longer than its base overhangs the other
    /// bases of the word where their readings leave room, by up to one ruby character. whole: the word is one
    /// unbreakable inline box, as before.
    enum class ruby_breaking : uint8_t
    {
        per_base,
        whole,
    };

    /// The space between Japanese and Latin text (JLReq 3.2.6 ④). quarter: a quarter em between kana or kanji and a
    /// Latin letter or digit, none at a line's end nor next to punctuation; line adjustment squeezes it to an eighth em
    /// and widens it (3.8.3, 3.8.4 b). none: they meet solid, as before.
    enum class latin_spacing : uint8_t
    {
        quarter,
        none,
    };

    /// The space after ？！ ending a sentence (JLReq 3.1.6 ①). full_em: a full-width space when the book has none (not
    /// before a closing bracket, a U+3000, a particle going on with the sentence, nor at a line's end). none: as the
    /// book has it.
    enum class dividing_space : uint8_t
    {
        full_em,
        none,
    };

    /// Full-width ，． (U+FF0C, U+FF0E) in horizontal Japanese text (JLReq 3.1.1 ②). jlreq: 読点 and 句点 (cl-07, cl-06), as
    /// 、。 are: the half em after them is compressed, squeezed and never widened as theirs is. Not in vertical text, nor
    /// in text whose nearest lang (or xml:lang; else the container's language) is not Japanese: a Chinese ， may be
    /// centred in its em. none: they are only not to start a line, as before.
    enum class comma_period : uint8_t
    {
        jlreq,
        none,
    };

    /// How a group ruby shorter than its base spreads over it (JLReq 3.3.6 (注), Appendix F). jlreq: 1:2:1 (ruby-align:
    /// space-around), but at most one ruby character at each end, the rest between the ruby characters. space_around:
    /// 1:2:1 however long the ends get, as before (and as Chromium does).
    enum class short_ruby : uint8_t
    {
        jlreq,
        space_around,
    };

    /// Line breaks next to 添え字, a <sup> or <sub> (or any vertical-align: super or sub box) (JLReq 3.1.10 ⑨). keep: no
    /// break between a base and its script (数², H₂O, a note mark after 。); a script may still start a line after a
    /// space; and a script is set solid with its base and what follows (no 和欧間 quarter em next to it, 3.7.1). css: a
    /// break is allowed where the text on either side allows one, and the quarter em goes there, as before (and as
    /// Chromium breaks).
    enum class script_breaking : uint8_t
    {
        keep,
        css,
    };

    /// Paragraph last-line widow control (JLReq 3.5.4 段末行字数过少). jlreq: on a multi-line justified Japanese
    /// paragraph ending with a short 1–2 char tail, absorb it onto the penultimate line via JLReq compression (追込み)
    /// when within budget, or push 1 char down (追出し) for bare 1-char widows when penultimate expansion stays <= 0.25em/gap.
    enum class widow_adjustment : uint8_t
    {
        jlreq,
        none,
    };

    /// Punctuation compression (JLReq 3.1.2-3.1.6): jlreq: the blank half of a bracket, 、。 or middle dot next to
    /// another, at a line's head or end, goes, and a full-width hyphen is set in its own width. none: every character
    /// keeps its advance, as a browser sets the text (WebKit, Chromium).
    enum class punctuation_compression : uint8_t
    {
        jlreq,
        none,
    };

    /// Tate-chu-yoko in vertical text. automatic: short runs of half-width digits (and !? !! ?? ?!) between Japanese
    /// characters are set upright in one em, as text-combine-upright: digits 2 would (cjk::tate_chu_yoko). css: only
    /// where text-combine-upright asks for it, as a browser sets the text.
    enum class tate_chu_yoko_mode : uint8_t
    {
        automatic,
        css,
    };

    class document : public std::enable_shared_from_this<document>
    {
      public:
        bool take_table_cells(int count);
        std::unordered_set<const element*> skip_paint;
        /// While set, SVG painting draws only this element of an SVG drawing (with its ancestors' groups and
        /// its descendants) and without its own transform and opacity: a compositor layer's content.
        const element* svg_only = nullptr;
        std::unordered_set<const element*> skip_background_images;
        const element* bare_effects = nullptr;
        bool bare_shadows = false;
        bool has_backdrop = false;
        std::unordered_set<const element*> skip_scroll_content;
        const element* unclipped_scroll = nullptr;
        bool m_paint_only_patch = false;
        bool m_patch_confined   = false;
        std::vector<std::shared_ptr<element>> m_patch_regions;
        uint64_t m_style_epoch = 0;
        // Counts style computations and structure updates, so a caller can tell nothing it derived from computed
        // styles can have changed since it last looked.
        uint64_t style_epoch() const { return m_style_epoch; }
        void     note_style_change() { m_style_epoch++; }
        uint64_t m_layout_epoch       = 1;
        uint64_t m_layout_budget      = 0;
        uint64_t m_layout_spent       = 0;
        double   m_positioned_ms      = 0;
        bool     m_layout_exhausted   = false;
        static std::atomic<uint64_t> s_layout_hits;
        static std::atomic<uint64_t> s_layout_misses;
        static std::atomic<uint64_t> s_layout_mismatches;
        position m_layout_viewport;
        std::vector<render_item*> m_layout_marked;
        std::vector<render_item*> m_relayout_roots;
        struct layout_box
        {
            const render_item* item;
            position           box;
        };
        std::vector<layout_box>                      m_layout_before;
        bool                                         m_layout_before_valid = false;
        bool                                         m_layout_after_render = false;
        std::unordered_set<const element*>           m_layout_origins;
        std::vector<std::shared_ptr<element>>        m_restyle_regions;
        bool                                         m_restyle_confined = true;
        void     snapshot_layout();
        void     begin_layout_patch();
        bool     layout_dirty_regions(std::vector<position>& out);
        void     note_layout_origin(const element* el) { m_layout_origins.insert(el); }
        bool     layout_cache_enabled() const;
        /// Off: no layout is kept for reuse (a document laid out once per size, as a reader's chapter, saves the
        /// memory: about 300 bytes a box).
        void     set_layout_cache(bool on) { m_layout_cache_off = !on; }
        bool     layout_cache_check() const;
        uint64_t layout_epoch() const { return m_layout_epoch; }
        void     invalidate_layout_cache() { m_layout_epoch++; }
        // Layout budget: how many boxes one render() may lay out afresh (cache hits are free). Nested flex
        // and grid boxes measure their children several times each, so a few hundred bytes of markup can ask
        // for 2^depth layouts. Past the budget every box returns at once, the document stays as it was laid
        // out so far, and it lays out nothing again: layout_exhausted() tells the embedder to stop it.
        // 0, the default, lays out without a limit.
        void     set_layout_budget(uint64_t boxes) { m_layout_budget = boxes; }
        bool     layout_exhausted() const { return m_layout_exhausted; }
        uint64_t layout_spent() const { return m_layout_spent; }
        /// Of the last render(), the ms its positioned boxes took (render_positioned).
        double   last_positioned_ms() const { return m_positioned_ms; }
        bool     spend_layout()
        {
            if(m_layout_exhausted)
                return false;
            if(++m_layout_spent > m_layout_budget && m_layout_budget)
            {
                m_layout_exhausted = true;
                return false;
            }
            return true;
        }
        void     note_layout_hit() { s_layout_hits.fetch_add(1, std::memory_order_relaxed); }
        void     note_layout_miss() { s_layout_misses.fetch_add(1, std::memory_order_relaxed); }
        void     note_layout_check_mismatch() { s_layout_mismatches.fetch_add(1, std::memory_order_relaxed); }
        void     note_layout_dirty(render_item* item) { m_layout_marked.push_back(item); }
        void     note_relayout_root(render_item* item) { m_relayout_roots.push_back(item); }
        uint64_t m_render_tree_serial = 0;
        uint64_t m_positioned_epoch   = UINT64_MAX;
        uint64_t m_positioned_tree    = UINT64_MAX;
        bool     m_has_positioned     = false;
        using ptr      = std::shared_ptr<document>;
        using weak_ptr = std::weak_ptr<document>;

      private:
        std::shared_ptr<element>                m_root;
        std::shared_ptr<render_item>            m_root_render;
        document_container*                     m_container;
        fonts_map                               m_fonts;
        css_text::vector                        m_css;
        litehtml::css                           m_styles;
        litehtml::web_color                     m_def_color;
        litehtml::css                           m_master_css;

      public:
        const litehtml::css& master_css() const { return m_master_css; }

      private:
        litehtml::css                           m_user_css;
        litehtml::size                          m_size;
        bool                                    m_vertical = false;
        bool                                    m_cjk_segment_breaks = false;
        paragraph_brackets                      m_paragraph_brackets = paragraph_brackets::full_em;
        line_adjustment                         m_line_adjustment    = line_adjustment::jlreq;
        ruby_overhang                           m_ruby_overhang      = ruby_overhang::punctuation;
        ruby_breaking                           m_ruby_breaking      = ruby_breaking::per_base;
        latin_spacing                           m_latin_spacing      = latin_spacing::quarter;
        dividing_space                          m_dividing_space     = dividing_space::full_em;
        script_breaking                         m_script_breaking    = script_breaking::keep;
        short_ruby                              m_short_ruby         = short_ruby::jlreq;
        comma_period                            m_comma_period       = comma_period::jlreq;
        widow_adjustment                        m_widow_adjustment   = widow_adjustment::jlreq;
        punctuation_compression                 m_compression        = punctuation_compression::jlreq;
        tate_chu_yoko_mode                      m_tate_chu_yoko      = tate_chu_yoko_mode::automatic;
        bool                                    m_layout_cache_off = false;
        position::vector                        m_fixed_boxes;
        std::shared_ptr<element>                m_over_element;
        std::shared_ptr<element>                m_active_element;
        std::list<std::shared_ptr<render_item>> m_tabular_elements;
        media_query_list_list::vector           m_media_lists;
        media_features                          m_media;
        std::string                             m_lang;
        std::string                             m_culture;
        std::string                             m_text;
        document_mode                           m_mode      = no_quirks_mode;
        bool                                    m_finalized = false;
        std::map<std::string, std::shared_ptr<css_properties>> m_share_cache;
        int                                     m_next_share_id = 0;
        GumboOutput*                            m_gumbo = nullptr;
        bool                                    m_track_nodes = false;
        int                                     m_build_depth    = 0;
        int                                     m_build_elements = 0;
        bool                                    m_build_limited  = false;
        int                                     m_selector_scope = -1;
        int                                     m_ids_selectable = -1;
        int                                     m_style_attributes_selectable = -1;
        std::unordered_set<string_id>           m_left_classes;
        std::unordered_set<string_id>           m_left_ids;
        std::unordered_set<string_id>           m_left_attrs;
        std::unordered_map<string_id, bool>     m_paragraphs_indented;
        static constexpr int                    max_build_depth    = 256;
        static constexpr int                    max_build_elements = 20000;
        static constexpr int                    max_table_cells    = 200000;
        int                                     m_table_cells      = 0;
        bool                                    m_table_limited    = false;
        std::unordered_map<const void*, std::vector<std::shared_ptr<element>>> m_node_elements;
        std::string                             m_master_styles;
        mutable uint32_t                        m_paint_generation = 1;
        uint64_t                                m_match_epoch      = 1;
        bool                                    m_has_svg          = false;
        bool                                    m_cull_paint       = false;
        struct html_hole
        {
            bool                                  text  = false;
            bool                                  src   = false;
            bool                                  cls   = false;
            const void*                           node  = nullptr;
            std::string                           name;
            std::string                           attr;
            char                                  close = 0;
            std::string                           value;
            std::shared_ptr<element>              owner;
            std::vector<std::shared_ptr<element>> text_elements;
        };
        std::vector<std::string>                m_literals;
        std::vector<html_hole>                  m_holes;
        bool                                    m_template_ok = false;
        std::unordered_map<const element*, size_t> m_style_holes;
        std::unordered_map<const element*, std::vector<size_t>> m_owner_holes;
        // update_holes: boolean attributes set (true) or removed (false) with a class hole's change, by hole index; and
        // whether the document's attributes have left its template since (then the template no longer fits).
        std::unordered_map<size_t, std::vector<std::pair<std::string, bool>>> m_attr_overrides;
        bool                                                                  m_attrs_diverged = false;
        std::unordered_map<const void*, std::vector<size_t>> m_node_holes;

      public:
        bool style_sharing_enabled() const;
        bool ids_selectable();
        int  next_share_id()
        {
            return ++m_next_share_id;
        }
        std::shared_ptr<css_properties> share_lookup(const std::string& key) const
        {
            auto it = m_share_cache.find(key);
            return it == m_share_cache.end() ? nullptr : it->second;
        }
        /// Elements that share a style share the object (element::css_w() copies it before a change).
        void share_store(const std::string& key, const std::shared_ptr<css_properties>& props)
        {
            m_share_cache[key] = props;
        }

        document(document_container* objContainer);
        virtual ~document();

        document_container* container() const
        {
            return m_container;
        }
        document_mode mode() const
        {
            return m_mode;
        }
        uint_ptr  get_font(const font_description& descr, font_metrics* fm);
        pixel_t   render(pixel_t max_width, render_type rt = render_all);
        void      draw(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, bool cull = false);
        /// draw() in the laid-out coordinates, which a vertical document turns onto the page first.
        void      draw_laid_out(uint_ptr hdc, pixel_t x, pixel_t y, const position* clip, bool cull = false);
        uint32_t  paint_generation() const { return m_paint_generation; }
        void      note_svg() { m_has_svg = true; }
        bool      has_svg() const { return m_has_svg; }
        void      invalidate_paint() const { m_paint_generation = m_paint_generation + 1 == 0 ? 1 : m_paint_generation + 1; }
        bool      culls_paint() const { return m_cull_paint; }
        void      set_culls_paint(bool cull) { m_cull_paint = cull; }
        web_color get_def_color() const
        {
            return m_def_color;
        }
        void                         cvt_units(css_length& val, const font_metrics& metrics, pixel_t size) const;
        pixel_t                      to_pixels(const css_length& val, const font_metrics& metrics, pixel_t size) const;
        pixel_t                      width() const;
        pixel_t                      height() const;
        /// writing-mode: vertical-rl on the root or on <body> (CSS Writing Modes 3 §8): the document is laid out as a
        /// horizontal one as wide as the viewport is tall, then turned 90° clockwise onto the page (draw()), its start
        /// at the viewport's right edge; what does not fit goes on to the left, to negative x. width() and height()
        /// are the page's. Hit tests and scripts' boxes stay in the laid-out (unturned) coordinates.
        bool                         vertical() const { return m_vertical; }
        /// CSS Text 3 §4.1.3: a collapsible segment break (a source newline) between two East Asian wide characters
        /// (not Hangul) is removed instead of becoming a space, so that Japanese and Chinese text wrapped in the
        /// source has no gaps. Off by default: Chromium 156 keeps the space, and TwidgetCore matches Chromium.
        void                         set_cjk_segment_breaks(bool on) { m_cjk_segment_breaks = on; }
        /// The paragraph-start bracket scheme (JLReq 3.1.5 ① or ③) this document is laid out with; ① by default.
        void                         set_paragraph_brackets(paragraph_brackets scheme) { m_paragraph_brackets = scheme; }
        paragraph_brackets           get_paragraph_brackets() const { return m_paragraph_brackets; }
        void                         set_line_adjustment(line_adjustment mode) { m_line_adjustment = mode; }
        line_adjustment              get_line_adjustment() const { return m_line_adjustment; }
        void                         set_ruby_overhang(ruby_overhang mode) { m_ruby_overhang = mode; }
        ruby_overhang                get_ruby_overhang() const { return m_ruby_overhang; }
        void                         set_ruby_breaking(ruby_breaking mode) { m_ruby_breaking = mode; }
        ruby_breaking                get_ruby_breaking() const { return m_ruby_breaking; }
        void                         set_latin_spacing(latin_spacing mode) { m_latin_spacing = mode; }
        latin_spacing                get_latin_spacing() const { return m_latin_spacing; }
        void                         set_dividing_space(dividing_space mode) { m_dividing_space = mode; }
        dividing_space               get_dividing_space() const { return m_dividing_space; }
        void                         set_script_breaking(script_breaking mode) { m_script_breaking = mode; }
        script_breaking              get_script_breaking() const { return m_script_breaking; }
        void                         set_short_ruby(short_ruby mode) { m_short_ruby = mode; }
        short_ruby                   get_short_ruby() const { return m_short_ruby; }
        void                         set_comma_period(comma_period mode) { m_comma_period = mode; }
        comma_period                 get_comma_period() const { return m_comma_period; }
        void                         set_widow_adjustment(widow_adjustment mode) { m_widow_adjustment = mode; }
        widow_adjustment             get_widow_adjustment() const { return m_widow_adjustment; }
        void                         set_punctuation_compression(punctuation_compression mode) { m_compression = mode; }
        punctuation_compression      get_punctuation_compression() const { return m_compression; }
        /// Text nodes find their tokens when styled: the ones already styled find them again under the new mode.
        void                         set_tate_chu_yoko(tate_chu_yoko_mode mode);
        tate_chu_yoko_mode           get_tate_chu_yoko() const { return m_tate_chu_yoko; }
        std::unordered_map<string_id, bool>& paragraphs_indented_cache() { return m_paragraphs_indented; }
        bool                         cjk_segment_breaks() const { return m_cjk_segment_breaks; }
        pixel_t                      content_width() const;
        pixel_t                      content_height() const;
        void                         add_stylesheet(const char* str, const char* baseurl, const char* media);
        bool                         on_mouse_over(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                                   const std::function<void(const position&)>& redraw_box);
        std::vector<scroll_values>   on_scroll(pixel_t dx, pixel_t dy, pixel_t x, pixel_t y, pixel_t client_x,
                                               pixel_t client_y) const;
        bool                         on_lbutton_down(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                                     const std::function<void(const position&)>& redraw_box);
        bool                         on_lbutton_up(pixel_t x, pixel_t y, pixel_t client_x, pixel_t client_y,
                                                   const std::function<void(const position&)>& redraw_box);
        bool                         on_button_cancel(const std::function<void(const position&)>& redraw_box);
        bool                         on_mouse_leave(const std::function<void(const position&)>& redraw_box);
        std::shared_ptr<element>     create_element(const char* tag_name, const string_map& attributes);
        std::shared_ptr<element>     root();
        std::shared_ptr<render_item> root_render();
        void                         get_fixed_boxes(position::vector& fixed_boxes);
        void                         add_fixed_box(const position& pos);
        void                         add_media_list(const media_query_list_list::ptr& list);
        bool                         media_changed();
        bool                         lang_changed();
        bool                         match_lang(const std::string& lang);
        void                         add_tabular(const std::shared_ptr<render_item>& el);
        std::shared_ptr<const element> get_over_element() const
        {
            return m_over_element;
        }

        void append_children_from_string(element& parent, const char* str, bool replace_existing);
        void dump(dumper& cout);

        // see doc/document_createFromString.txt
        static document::ptr createFromString(const estring& str, document_container* container,
                                              const std::string& master_styles = litehtml::master_css,
                                              const std::string& user_styles   = {});

        /// Forgets the stylesheets parsed under a container's document_container::stylesheet_cache_scope().
        static void release_stylesheet_scope(uint64_t scope);

        // Like createFromString, but keeps the parse tree so update_from_string can patch the document.
        static document::ptr createUpdatableFromString(const std::string& html, document_container* container,
                                                       const std::string& master_styles);

        // Patches an updatable document to the new HTML in place when only inline `style` attribute values
        // and text change and the element structure is the same. Restyles the changed subtrees and rebuilds
        // the render tree. Returns false and leaves the document unchanged otherwise; the caller then builds
        // a new document. *changed tells whether anything differed.
        bool last_patch_paint_only() const { return m_paint_only_patch; }
        // After a paint-only patch: the elements whose border boxes hold every pixel the patch can change, or
        // false when some change may paint elsewhere.
        bool last_patch_regions(std::vector<std::shared_ptr<element>>& out) const
        {
            if(!m_paint_only_patch || !m_patch_confined)
                return false;
            out = m_patch_regions;
            return true;
        }
        bool update_from_string(const std::string& html, bool* changed);
        // Patches the inline `style` values of the given elements without an HTML string, through the same
        // checks and restyle as update_from_string. Fails, leaving the document unchanged, when an element has
        // no style attribute in the source or a value could not have come from serialized HTML.
        bool update_styles(const std::vector<std::pair<std::shared_ptr<element>, std::string>>& styles, bool* changed);
        // Paint-only values of a generated box (::before / ::after, an animation's sample each frame): `declarations`
        // ("transform:…;opacity:…") replace those properties of `el` in place, with no restyle and no layout. False
        // when `el` is no generated box, a property is another one, or the box changes kind (the caller builds).
        bool patch_generated_style(const std::shared_ptr<element>& el, const std::string& declarations);
        struct property_patch
        {
            std::vector<string_id> names;
            std::string            text;
            bool                   box = true;
            bool                   layout = false;  // a size or an offset: laid out again (the rest repaints only)
        };
        struct hole_change
        {
            std::shared_ptr<element> owner;
            std::string              name;
            bool                     text = false;
            std::string              value;
            // A boolean attribute (`name`, such as hidden) set (present) or removed: the element is restyled as a
            // class change of it would be (it needs a class attribute, the hole that carries it).
            bool                     attribute = false;
            bool                     present   = false;
        };
        // Patches attribute values (`name`) and the text of elements whose only content is one text run (`text`)
        // without an HTML string, through the same checks and restyle as update_from_string. Each value must be the
        // exact text serialized HTML would carry there. Fails, leaving the document unchanged, when a change has no
        // matching hole in the source.
        bool update_holes(const std::vector<hole_change>& changes, bool* changed);
        // The HTML the document currently stands for: the parsed source with every patch applied.
        bool template_html(std::string& out) const;

        // The mode must be set before any element is created, because it is used in html_tag::set_attr.
        void set_document_mode(document_mode mode);
        // Finish a document whose element tree was built by the caller with create_element() and
        // element::appendChild() instead of being parsed from an HTML string. Runs the same
        // finalization sequence createFromString() runs after parsing. A document is finalized
        // once, when its tree is complete; any further call does nothing.
        void finalize_from_external_root(const std::shared_ptr<element>& root,
                                         const std::string&              master_styles = litehtml::master_css,
                                         const std::string&              user_styles   = {});

      private:
        uint_ptr add_font(const font_description& descr, font_metrics* fm);
        void     build_template();
        int      update_from_template(const std::string& html, bool* changed);
        int      apply_template_values(std::vector<std::pair<size_t, std::string>>& changes, bool* changed);
        static constexpr int template_requires_fresh_document = -2;
        bool     update_structure(const std::string& html, bool* changed);
        int      selector_scope();
        bool     style_attributes_selectable();
        void     restyle_after_patch(const std::vector<std::shared_ptr<element>>& restyle,
                                     const std::vector<std::shared_ptr<element>>& new_text, bool keep_tree = false,
                                     const std::vector<std::shared_ptr<element>>& retext = {},
                                     const std::unordered_set<const element*>& background_only = {},
                                     const std::unordered_map<const element*, const property_patch*>& patched = {},
                                     const std::unordered_set<const element*>& shallow_width = {});
        bool     retag_allowed(const std::shared_ptr<element>& el, std::string name, bool svg, string_map& attrs,
                               bool blocked);
        bool     apply_retag(const std::shared_ptr<element>& el, const string_map& attrs, bool check, int* region = nullptr);
        void     forget_positions();
        bool     class_change_allowed(const html_hole& hole, const std::string& value, string_map& attrs);
        bool     retext_in_place(const std::vector<std::shared_ptr<element>>& current, const char* text,
                                 std::vector<std::string>& words) const;
        bool     replace_text_renderers(const std::vector<std::shared_ptr<element>>& current,
                                        const elements_list& replacement);

        GumboOutput* parse_html(estring str);
        void         create_node(void* gnode, elements_list& elements, bool parseTextNode, bool process_root);
        bool         update_media_lists(const media_features& features);
        void         fix_tables_layout();
        void fix_table_children(const std::shared_ptr<render_item>& el_ptr, style_display disp, const char* disp_str);
        void fix_table_parent(const std::shared_ptr<render_item>& el_ptr, style_display disp, const char* disp_str);
    };

    inline std::shared_ptr<element> document::root()
    {
        return m_root;
    }

    inline std::shared_ptr<render_item> document::root_render()
    {
        return m_root_render;
    }

    inline void document::add_tabular(const std::shared_ptr<render_item>& el)
    {
        m_tabular_elements.push_back(el);
    }

} // namespace litehtml

#endif // LITEHTML_DOCUMENT_H
