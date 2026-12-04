#pragma once
/// @file code_canvas.hpp
/// @brief High-performance Skia code editor RenderBox with syntax highlighting,
///        line-number gutter, selection, blinking caret, and smooth scrollbars.

#include "core/document.hpp"
#include "enki/app/theme.hpp"
#include "enki/tree/widget.hpp"
#include "enki/tree/render_object.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vtext {

struct CodeCanvasProps {
    std::shared_ptr<Document> document;
    enki::ThemeData theme;
    float font_size = 13.5f;
    bool show_line_numbers = true;
    bool caret_visible = true;
    std::string find_query;
    std::vector<Document::FindMatch> find_matches;
    int active_match_index = -1;
    std::function<void()> on_changed;
    std::function<void(float)> on_viewport_height;
};

class CodeCanvasWidget : public enki::SingleChildRenderObjectWidget {
public:
    CodeCanvasProps props;

    explicit CodeCanvasWidget(CodeCanvasProps p)
        : SingleChildRenderObjectWidget(enki::Key::string("code_canvas")),
          props(std::move(p)) {}

    [[nodiscard]] std::string_view typeName() const override { return "CodeCanvasWidget"; }
    [[nodiscard]] std::unique_ptr<enki::RenderObject> createRenderObject(enki::BuildContext& ctx) override;
    void updateRenderObject(enki::BuildContext& ctx, enki::RenderObject& renderObject) override;
};

} // namespace vtext

