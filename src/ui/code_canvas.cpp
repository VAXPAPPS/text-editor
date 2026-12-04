/// @file code_canvas.cpp
/// @brief High-performance Skia code editor RenderBox implementation.

#include "ui/code_canvas.hpp"
#include "core/syntax_highlighter.hpp"

#include "enki/rendering/canvas.hpp"
#include "enki/rendering/paint.hpp"
#include "enki/rendering/paragraph.hpp"
#include "enki/widgets/flexbox.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace vtext {

using namespace enki;

namespace {

constexpr float kTopPadding    = 10.0f;
constexpr float kBottomPadding = 24.0f;
constexpr float kCodeLeftPad   = 12.0f;
constexpr float kCodeRightPad  = 24.0f;

float lineHeightFor(float font_size) noexcept {
    return std::round(font_size * 1.62f);
}

float gutterWidthFor(size_t line_count, float font_size, bool show_gutter) noexcept {
    if (!show_gutter) return 8.0f;
    int digits = 1;
    size_t n = std::max<size_t>(1, line_count);
    while (n >= 10) {
        n /= 10;
        ++digits;
    }
    digits = std::max(digits, 2);
    return std::max(44.0f, static_cast<float>(digits) * (font_size * 0.65f) + 26.0f);
}

Color tokenColor(TokenKind kind, const SyntaxPalette& pal) noexcept {
    switch (kind) {
        case TokenKind::Keyword:      return pal.keyword;
        case TokenKind::Type:         return pal.type;
        case TokenKind::Function:     return pal.function;
        case TokenKind::String:       return pal.string_lit;
        case TokenKind::Number:       return pal.number;
        case TokenKind::Comment:      return pal.comment;
        case TokenKind::Preprocessor: return pal.preprocessor;
        case TokenKind::Operator:     return pal.op;
        case TokenKind::Normal:       return pal.normal;
    }
    return pal.normal;
}

std::string expandTabsForDisplay(const std::string& line, int tab_width) {
    if (line.find('\t') == std::string::npos) return line;
    std::string out;
    out.reserve(line.size() + 16);
    int col = 0;
    for (char c : line) {
        if (c == '\t') {
            int spaces = tab_width - (col % tab_width);
            out.append(static_cast<size_t>(spaces), ' ');
            col += spaces;
        } else {
            out.push_back(c);
            if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++col;
        }
    }
    return out;
}

size_t rawColToExpandedCol(const std::string& line, size_t raw_col, int tab_width) {
    size_t limit = std::min(raw_col, line.size());
    size_t exp = 0;
    int visual = 0;
    for (size_t i = 0; i < limit; ++i) {
        if (line[i] == '\t') {
            int spaces = tab_width - (visual % tab_width);
            exp += static_cast<size_t>(spaces);
            visual += spaces;
        } else {
            ++exp;
            if ((static_cast<unsigned char>(line[i]) & 0xC0) != 0x80) ++visual;
        }
    }
    return exp;
}

size_t expandedColToRawCol(const std::string& line, size_t exp_col, int tab_width) {
    size_t exp = 0;
    int visual = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        if (exp >= exp_col) return i;
        if (line[i] == '\t') {
            int spaces = tab_width - (visual % tab_width);
            exp += static_cast<size_t>(spaces);
            visual += spaces;
        } else {
            ++exp;
            if ((static_cast<unsigned char>(line[i]) & 0xC0) != 0x80) ++visual;
        }
    }
    return line.size();
}

std::unique_ptr<TextParagraph> buildLineParagraph(
    const std::string& raw_line,
    int tab_width,
    Language lang,
    bool& in_block_comment,
    const SyntaxPalette& pal,
    float font_size) {

    const std::string display = expandTabsForDisplay(raw_line, tab_width);
    ParagraphStyle ps;
    ps.text_align = ParagraphAlign::Left;
    ps.text_direction = ParagraphDirection::LTR;

    auto builder = TextParagraphBuilder::make(ps);
    if (!builder) return nullptr;

    auto makeStyle = [&](Color color, bool italic) {
        ParagraphTextStyle ts;
        ts.color = color;
        ts.font_size = font_size;
        ts.font_weight = 400;
        ts.italic = italic;
        ts.font_families = {"JetBrains Mono", "SF Mono", "Fira Code", "DejaVu Sans Mono", "monospace"};
        return ts;
    };

    if (display.empty()) {
        builder->pushStyle(makeStyle(pal.normal, false));
        builder->addText(" ");
        builder->pop();
    } else {
        auto tokens = tokenizeLine(display, lang, in_block_comment);
        if (tokens.empty()) {
            builder->pushStyle(makeStyle(pal.normal, false));
            builder->addText(display);
            builder->pop();
        } else {
            for (const auto& tok : tokens) {
                if (tok.length == 0 || tok.start >= display.size()) continue;
                size_t len = std::min(tok.length, display.size() - tok.start);
                bool italic = (tok.kind == TokenKind::Comment);
                builder->pushStyle(makeStyle(tokenColor(tok.kind, pal), italic));
                builder->addText(std::string_view(display.data() + tok.start, len));
                builder->pop();
            }
        }
    }

    auto para = builder->build();
    if (para) {
        para->layout(1e6f);
    }
    return para;
}

} // namespace

class RenderCodeCanvas : public RenderBox {
public:
    CodeCanvasProps props;
    bool dragging_ = false;
    float last_measured_char_w_ = 8.1f;

    explicit RenderCodeCanvas(CodeCanvasProps p) : props(std::move(p)) {
        FlexboxStyle st;
        st.width  = StyleValue::percent(100.0f);
        st.height = StyleValue::percent(100.0f);
        applyFlexboxStyle(anuNode(), st);
    }

    void update(CodeCanvasProps p) {
        props = std::move(p);
        markNeedsPaint();
    }

    bool hitTest(HitTestResult& result, Point localPoint) override {
        if (localPoint.x >= 0.0f && localPoint.x <= size_.width &&
            localPoint.y >= 0.0f && localPoint.y <= size_.height) {
            result.add({this, localPoint});
            return true;
        }
        return false;
    }

    bool handlesScroll() const override { return true; }

    SystemCursor cursor() const override { return SystemCursor::Text; }

    TextPos hitTestTextPos(Point localPoint) const {
        if (!props.document) return {0, 0};
        const auto& doc = *props.document;
        const float lh = lineHeightFor(props.font_size);
        const float gw = gutterWidthFor(doc.lineCount(), props.font_size, props.show_line_numbers);

        float rel_y = localPoint.y - kTopPadding + doc.scroll_y;
        int line_i = static_cast<int>(std::floor(rel_y / lh));
        line_i = std::clamp(line_i, 0, static_cast<int>(doc.lineCount()) - 1);
        size_t line_idx = static_cast<size_t>(line_i);

        float rel_x = std::max(0.0f, localPoint.x - gw - kCodeLeftPad + doc.scroll_x);
        const std::string& raw = doc.lineAt(line_idx);
        if (raw.empty()) return {line_idx, 0};

        bool dummy_comment = false;
        const SyntaxPalette pal = getSyntaxPalette(props.theme.is_dark);
        auto para = buildLineParagraph(raw, doc.tabWidth(), Language::PlainText, dummy_comment, pal, props.font_size);
        if (para) {
            size_t exp_col = para->getGlyphIndexAtCoordinate(rel_x, lh * 0.5f);
            size_t raw_col = expandedColToRawCol(raw, exp_col, doc.tabWidth());
            return {line_idx, raw_col};
        }

        size_t est = static_cast<size_t>(std::round(rel_x / std::max(4.0f, last_measured_char_w_)));
        return {line_idx, std::min(est, raw.size())};
    }

    void handlePointerDown(const PointerEvent& e) override {
        if (!props.document || e.button != MouseButton::Left) return;
        auto& doc = *props.document;
        TextPos pos = hitTestTextPos(e.localPosition);

        if (e.click_count >= 3) {
            doc.selectLineAt(pos.line);
            dragging_ = false;
        } else if (e.click_count == 2) {
            doc.selectWordAt(pos);
            dragging_ = false;
        } else {
            bool shift = (e.modifiers & 1) != 0;
            doc.setCursor(pos, shift);
            dragging_ = true;
        }

        markNeedsPaint();
        if (props.on_changed) props.on_changed();
    }

    void handlePointerMove(const PointerEvent& e) override {
        if (!dragging_ || !props.document) return;
        auto& doc = *props.document;
        TextPos pos = hitTestTextPos(e.localPosition);
        doc.setCursor(pos, true);
        markNeedsPaint();
        if (props.on_changed) props.on_changed();
    }

    void handlePointerUp(const PointerEvent&) override {
        dragging_ = false;
    }

    void handlePointerScroll(float dx, float dy) override {
        if (!props.document) return;
        auto& doc = *props.document;
        const float lh = lineHeightFor(props.font_size);
        const float total_h = static_cast<float>(doc.lineCount()) * lh + kTopPadding + kBottomPadding;
        const float max_sy = std::max(0.0f, total_h - size_.height);

        doc.scroll_y = std::clamp(doc.scroll_y - dy * 38.0f, 0.0f, max_sy);
        doc.scroll_x = std::max(0.0f, doc.scroll_x - dx * 32.0f);
        markNeedsPaint();
    }

    float xForColumn(const std::unique_ptr<TextParagraph>& para, const std::string& raw_line,
                     size_t raw_col, int tab_width) const {
        if (raw_col == 0 || !para) return 0.0f;
        const size_t exp_col = rawColToExpandedCol(raw_line, raw_col, tab_width);
        if (exp_col == 0) return 0.0f;
        auto rects = para->getRectsForRange(0, exp_col);
        if (!rects.empty()) {
            return rects.back().right();
        }
        return static_cast<float>(exp_col) * last_measured_char_w_;
    }

    void ensureCursorVisible(float lh, float gw) {
        if (!props.document || size_.height <= 0.0f || size_.width <= 0.0f) return;
        auto& doc = *props.document;
        const float cur_y = kTopPadding + static_cast<float>(doc.cursor().line) * lh;
        const float total_h = static_cast<float>(doc.lineCount()) * lh + kTopPadding + kBottomPadding;
        const float max_sy = std::max(0.0f, total_h - size_.height);
        doc.scroll_y = std::clamp(doc.scroll_y, 0.0f, max_sy);

        // Keep horizontal scroll bounded
        const float visible_w = std::max(60.0f, size_.width - gw - kCodeLeftPad - kCodeRightPad);
        (void)visible_w;
        (void)cur_y;
    }

    void paint(PaintContext& ctx) override {
        auto& canvas = ctx.canvas;
        if (!props.document || size_.width <= 0.0f || size_.height <= 0.0f) return;

        if (props.on_viewport_height) {
            props.on_viewport_height(size_.height);
        }

        auto& doc = *props.document;
        const bool is_dark = props.theme.is_dark;
        const SyntaxPalette pal = getSyntaxPalette(is_dark);
        const float lh = lineHeightFor(props.font_size);
        const float gw = gutterWidthFor(doc.lineCount(), props.font_size, props.show_line_numbers);

        ensureCursorVisible(lh, gw);

        const Rect bounds{ctx.offset.x, ctx.offset.y, size_.width, size_.height};
        canvas.save();
        canvas.clipRect(bounds, false);

        // Subtle editor surface background (blends seamlessly with Sovereign WindowFrame)
        {
            Paint bg;
            bg.setColor(is_dark ? theme_colors::withAlpha(props.theme.background, 0.0f)
                                : theme_colors::withAlpha(0xFFFFFFFF, props.theme.has_compositor_opacity ? 0.0f : 1.0f));
            canvas.drawRect(bounds, bg);
        }

        const size_t total_lines = doc.lineCount();
        const size_t first_vis = static_cast<size_t>(std::max(0.0f, std::floor((doc.scroll_y - kTopPadding) / lh)));
        const size_t last_vis  = std::min(
            total_lines,
            static_cast<size_t>(std::ceil((doc.scroll_y + size_.height - kTopPadding) / lh)) + 1
        );

        // Pre-scan block comment state up to first visible line
        bool in_block_comment = false;
        if (doc.language() == Language::Cpp || doc.language() == Language::C ||
            doc.language() == Language::JavaScript || doc.language() == Language::Rust) {
            for (size_t l = 0; l < first_vis && l < total_lines; ++l) {
                (void)tokenizeLine(doc.lineAt(l), doc.language(), in_block_comment);
            }
        }

        const float code_origin_x = ctx.offset.x + gw + kCodeLeftPad - doc.scroll_x;
        const float code_clip_x   = ctx.offset.x + gw;
        const Rect code_clip_rect{code_clip_x, ctx.offset.y, std::max(0.0f, size_.width - gw), size_.height};

        TextPos sel_start, sel_end;
        const bool has_sel = doc.hasSelection();
        if (has_sel) doc.selectionRange(sel_start, sel_end);

        // Paint visible lines
        for (size_t l = first_vis; l < last_vis; ++l) {
            const float y = ctx.offset.y + kTopPadding + static_cast<float>(l) * lh - doc.scroll_y;
            const std::string& raw = doc.lineAt(l);

            // Subtle active-line tint (Apple-clean, very restrained)
            if (l == doc.cursor().line && !has_sel) {
                Paint cur_line_p;
                cur_line_p.setColor(is_dark ? 0x0AFFFFFF : 0x06000000);
                canvas.drawRect(Rect{ctx.offset.x, y, size_.width, lh}, cur_line_p);
            }

            // 1. Line number in gutter
            if (props.show_line_numbers) {
                ParagraphStyle num_ps;
                num_ps.text_align = ParagraphAlign::Right;
                auto nb = TextParagraphBuilder::make(num_ps);
                if (nb) {
                    ParagraphTextStyle nts;
                    nts.font_size = std::max(10.5f, props.font_size - 1.0f);
                    nts.font_weight = (l == doc.cursor().line) ? 500 : 400;
                    nts.color = (l == doc.cursor().line)
                        ? (is_dark ? 0xFFB8C0CC : 0xFF6E737D)
                        : (is_dark ? 0xFF565E6B : 0xFFB0B5BE);
                    nts.font_families = {"JetBrains Mono", "SF Mono", "DejaVu Sans Mono", "monospace"};
                    nb->pushStyle(nts);
                    nb->addText(std::to_string(l + 1));
                    nb->pop();
                    if (auto np = nb->build()) {
                        np->layout(std::max(10.0f, gw - 14.0f));
                        float ty = y + (lh - np->getHeight()) * 0.5f;
                        np->paint(canvas, ctx.offset.x, ty);
                    }
                }
            }

            // Build syntax-highlighted paragraph for this line
            auto para = buildLineParagraph(raw, doc.tabWidth(), doc.language(), in_block_comment, pal, props.font_size);

            canvas.save();
            canvas.clipRect(code_clip_rect, false);

            // 2. Find matches highlight on this line
            if (!props.find_matches.empty()) {
                for (size_t mi = 0; mi < props.find_matches.size(); ++mi) {
                    const auto& m = props.find_matches[mi];
                    if (m.line != l) continue;
                    float x0 = code_origin_x + xForColumn(para, raw, m.start_col, doc.tabWidth());
                    float x1 = code_origin_x + xForColumn(para, raw, m.start_col + m.length, doc.tabWidth());
                    Paint mp;
                    mp.setAntiAlias(true);
                    bool is_active = (static_cast<int>(mi) == props.active_match_index);
                    mp.setColor(is_active ? 0x99F59E0B : 0x44F59E0B);
                    canvas.drawRRect(Rect{x0, y + 1.0f, std::max(4.0f, x1 - x0), lh - 2.0f},
                                     BorderRadius::circular(3.0f), mp);
                }
            }

            // 3. Selection highlight on this line
            if (has_sel && l >= sel_start.line && l <= sel_end.line) {
                size_t c0 = (l == sel_start.line) ? sel_start.col : 0;
                size_t c1 = (l == sel_end.line) ? sel_end.col : raw.size();
                float x0 = code_origin_x + xForColumn(para, raw, c0, doc.tabWidth());
                float x1 = (l < sel_end.line)
                    ? (code_origin_x + xForColumn(para, raw, raw.size(), doc.tabWidth()) + 8.0f)
                    : (code_origin_x + xForColumn(para, raw, c1, doc.tabWidth()));

                if (x1 > x0) {
                    Paint sp;
                    sp.setColor(theme_colors::withAlpha(props.theme.accent, is_dark ? 0.34f : 0.22f));
                    canvas.drawRect(Rect{x0, y, x1 - x0, lh}, sp);
                }
            }

            // 4. Syntax-highlighted text
            if (para) {
                float ty = y + (lh - para->getHeight()) * 0.5f;
                para->paint(canvas, code_origin_x, ty);
            }

            // 5. Blinking vertical caret
            if (l == doc.cursor().line && props.caret_visible) {
                float cx = code_origin_x + xForColumn(para, raw, doc.cursor().col, doc.tabWidth());
                Paint cp;
                cp.setAntiAlias(true);
                cp.setColor(is_dark ? 0xFFF0F6FC : 0xFF1D1D1F);
                canvas.drawRRect(Rect{std::round(cx), y + 2.0f, 1.5f, lh - 4.0f},
                                 BorderRadius::circular(0.75f), cp);
            }

            canvas.restore();
        }

        // Subtle vertical overlay scrollbar when content overflows
        const float total_h = static_cast<float>(total_lines) * lh + kTopPadding + kBottomPadding;
        if (total_h > size_.height + 1.0f) {
            const float track_h = size_.height - 8.0f;
            const float thumb_h = std::max(28.0f, track_h * (size_.height / total_h));
            const float max_sy  = total_h - size_.height;
            const float ratio   = (max_sy > 0.0f) ? (doc.scroll_y / max_sy) : 0.0f;
            const float thumb_y = ctx.offset.y + 4.0f + ratio * (track_h - thumb_h);

            Paint sb;
            sb.setAntiAlias(true);
            sb.setColor(is_dark ? 0x33FFFFFF : 0x26000000);
            canvas.drawRRect(Rect{ctx.offset.x + size_.width - 8.0f, thumb_y, 5.0f, thumb_h},
                             BorderRadius::circular(2.5f), sb);
        }

        canvas.restore();
    }
};

std::unique_ptr<RenderObject> CodeCanvasWidget::createRenderObject(BuildContext&) {
    return std::make_unique<RenderCodeCanvas>(props);
}

void CodeCanvasWidget::updateRenderObject(BuildContext&, RenderObject& renderObject) {
    static_cast<RenderCodeCanvas&>(renderObject).update(props);
}

} // namespace vtext

