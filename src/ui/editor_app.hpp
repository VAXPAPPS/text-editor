#pragma once
/// @file editor_app.hpp
/// @brief VAXP Text Editor — Apple-style ENKI Desktop Application Widget.

#include "enki/tree/widget.hpp"
#include "enki/state/state.hpp"

#include <string>
#include <vector>

namespace vtext {

class TextEditorApp : public enki::StatefulWidget {
public:
    std::vector<std::string> initial_files;

    explicit TextEditorApp(std::vector<std::string> files = {})
        : StatefulWidget(enki::Key::string("vtext_root")),
          initial_files(std::move(files)) {}

    [[nodiscard]] std::unique_ptr<enki::State> createState() override;
    [[nodiscard]] std::string_view typeName() const override { return "TextEditorApp"; }
};

} // namespace vtext

