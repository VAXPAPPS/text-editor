#pragma once
/// @file syntax_highlighter.hpp
/// @brief Lightweight multi-language syntax tokenizer & Apple-inspired theme palettes.

#include "enki/rendering/color.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vtext {

enum class Language : uint8_t {
    PlainText = 0,
    Cpp,
    C,
    Python,
    JavaScript,
    Json,
    Rust,
    Shell,
    Meson,
    Markdown,
};

enum class TokenKind : uint8_t {
    Normal = 0,
    Keyword,
    Type,
    Function,
    String,
    Number,
    Comment,
    Preprocessor,
    Operator,
};

struct HighlightToken {
    size_t    start = 0;
    size_t    length = 0;
    TokenKind kind = TokenKind::Normal;
};

struct SyntaxPalette {
    enki::Color normal;
    enki::Color keyword;
    enki::Color type;
    enki::Color function;
    enki::Color string_lit;
    enki::Color number;
    enki::Color comment;
    enki::Color preprocessor;
    enki::Color op;
};

[[nodiscard]] SyntaxPalette getSyntaxPalette(bool is_dark) noexcept;
[[nodiscard]] Language detectLanguageFromPath(std::string_view path) noexcept;
[[nodiscard]] std::string_view languageDisplayName(Language lang) noexcept;
[[nodiscard]] Language nextLanguage(Language lang) noexcept;

/// Tokenize a single line of text. Updates `in_block_comment` state across lines.
[[nodiscard]] std::vector<HighlightToken> tokenizeLine(
    std::string_view line,
    Language lang,
    bool& in_block_comment);

} // namespace vtext

