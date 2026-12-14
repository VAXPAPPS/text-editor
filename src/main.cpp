/// @file main.cpp
/// @brief VAXP Text Editor — ENKI C++20 Sovereign Application Entrypoint.

#include "core/i18n.hpp"
#include "enki/app/app.hpp"
#include "enki/rendering/color.hpp"
#include "ui/editor_app.hpp"

#include <string>
#include <vector>

int main(int argc, char** argv) {
    std::vector<std::string> initial_files;
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && argv[i][0] != '\0') {
            initial_files.emplace_back(argv[i]);
        }
    }

    vtext::i18n::initialize();

    enki::AppConfig config;
    config.title       = vtext::i18n::tr("Text Editor");
    config.width       = 980;
    config.height      = 660;
    config.resizable   = true;
    config.enable_csd  = true;
    config.enable_blur = true;
    config.app_id      = "org.vaxp.texteditor";
    config.clear_color = enki::Colors::Transparent;

    return enki::runApp(std::make_shared<vtext::TextEditorApp>(std::move(initial_files)), config);
}

