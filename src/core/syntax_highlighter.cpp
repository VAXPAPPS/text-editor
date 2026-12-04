/// @file syntax_highlighter.cpp
/// @brief Fast multi-language syntax tokenizer & Apple/Xcode-inspired palettes.

#include "core/syntax_highlighter.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace vtext {

SyntaxPalette getSyntaxPalette(bool is_dark) noexcept {
    if (!is_dark) {
        // Apple / Xcode Light palette (matches screenshot)
        return SyntaxPalette{
            .normal       = 0xFF1D1D1F,
            .keyword      = 0xFF9B2393, // Apple magenta-purple (static, constexpr, bool, return, for, if)
            .type         = 0xFF39659E, // Steel blue (std, string_view, size_t)
            .function     = 0xFF2E6DA4, // Xcode function blue (isContinuationByte, isDigit)
            .string_lit   = 0xFF3E8B45, // Rich green ("calculator.h", "+")
            .number       = 0xFF8C5A2B, // Warm amber-brown (0xC0, 0x80)
            .comment      = 0xFF8E9299, // Muted cool gray (rendered italic)
            .preprocessor = 0xFF78492A, // Olive/brown (#include, #pragma)
            .op           = 0xFF525866,
        };
    }

    // Apple / Xcode Dark palette
    return SyntaxPalette{
        .normal       = 0xFFE6EDF3,
        .keyword      = 0xFFFC5FA3, // Vibrant pink-magenta
        .type         = 0xFF9EF1DD, // Mint-cyan
        .function     = 0xFF67B7A4, // Soft teal-blue
        .string_lit   = 0xFFFC6A5D, // Coral-red / or warm green 0xFF7CE38B
        .number       = 0xFFD0BF69, // Warm gold
        .comment      = 0xFF6C7986, // Muted slate gray (rendered italic)
        .preprocessor = 0xFFFD8F3F, // Warm orange
        .op           = 0xFFA1ABB8,
    };
}

namespace {

std::string toLowerCopy(std::string_view sv) {
    std::string out(sv);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool isIdentStart(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    return std::isalpha(uc) || c == '_' || uc >= 0x80;
}

bool isIdentChar(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) || c == '_' || uc >= 0x80;
}

const std::unordered_set<std::string_view>& cppKeywords() {
    static const std::unordered_set<std::string_view> k = {
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor",
        "bool", "break", "case", "catch", "char", "char8_t", "char16_t", "char32_t",
        "class", "compl", "concept", "const", "consteval", "constexpr", "constinit",
        "const_cast", "continue", "co_await", "co_return", "co_yield", "decltype",
        "default", "delete", "do", "double", "dynamic_cast", "else", "enum", "explicit",
        "export", "extern", "false", "float", "for", "friend", "goto", "if", "inline",
        "int", "long", "mutable", "namespace", "new", "noexcept", "not", "not_eq",
        "nullptr", "operator", "or", "or_eq", "override", "final", "private",
        "protected", "public", "register", "reinterpret_cast", "requires", "return",
        "short", "signed", "sizeof", "static", "static_assert", "static_cast",
        "struct", "switch", "template", "this", "thread_local", "throw", "true",
        "try", "typedef", "typeid", "typename", "union", "unsigned", "using",
        "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq"
    };
    return k;
}

const std::unordered_set<std::string_view>& cppTypes() {
    static const std::unordered_set<std::string_view> k = {
        "std", "size_t", "ptrdiff_t", "int8_t", "int16_t", "int32_t", "int64_t",
        "uint8_t", "uint16_t", "uint32_t", "uint64_t", "string", "string_view",
        "vector", "map", "unordered_map", "set", "unordered_set", "optional",
        "shared_ptr", "unique_ptr", "weak_ptr", "function", "pair", "tuple", "array"
    };
    return k;
}

const std::unordered_set<std::string_view>& pyKeywords() {
    static const std::unordered_set<std::string_view> k = {
        "False", "None", "True", "and", "as", "assert", "async", "await", "break",
        "class", "continue", "def", "del", "elif", "else", "except", "finally",
        "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
        "not", "or", "pass", "raise", "return", "try", "while", "with", "yield", "match", "case"
    };
    return k;
}

const std::unordered_set<std::string_view>& jsKeywords() {
    static const std::unordered_set<std::string_view> k = {
        "async", "await", "break", "case", "catch", "class", "const", "continue",
        "debugger", "default", "delete", "do", "else", "enum", "export", "extends",
        "false", "finally", "for", "from", "function", "if", "implements", "import",
        "in", "instanceof", "interface", "let", "new", "null", "of", "package",
        "private", "protected", "public", "return", "static", "super", "switch",
        "this", "throw", "true", "try", "type", "typeof", "undefined", "var",
        "void", "while", "with", "yield"
    };
    return k;
}

const std::unordered_set<std::string_view>& rustKeywords() {
    static const std::unordered_set<std::string_view> k = {
        "as", "async", "await", "break", "const", "continue", "crate", "dyn", "else",
        "enum", "extern", "false", "fn", "for", "if", "impl", "in", "let", "loop",
        "match", "mod", "move", "mut", "pub", "ref", "return", "self", "Self",
        "static", "struct", "super", "trait", "true", "type", "unsafe", "use", "where", "while"
    };
    return k;
}

const std::unordered_set<std::string_view>& shellKeywords() {
    static const std::unordered_set<std::string_view> k = {
        "if", "then", "else", "elif", "fi", "for", "in", "do", "done", "while",
        "until", "case", "esac", "function", "return", "local", "export", "readonly",
        "true", "false", "echo", "exit", "set", "unset"
    };
    return k;
}

const std::unordered_set<std::string_view>& mesonKeywords() {
    static const std::unordered_set<std::string_view> k = {
        "if", "elif", "else", "endif", "foreach", "endforeach", "and", "or", "not",
        "in", "true", "false", "project", "executable", "library", "dependency",
        "files", "include_directories", "install_data", "get_option", "meson"
    };
    return k;
}

bool isKeyword(std::string_view word, Language lang) {
    switch (lang) {
        case Language::Cpp:
        case Language::C:          return cppKeywords().count(word) > 0;
        case Language::Python:     return pyKeywords().count(word) > 0;
        case Language::JavaScript: return jsKeywords().count(word) > 0;
        case Language::Rust:       return rustKeywords().count(word) > 0;
        case Language::Shell:      return shellKeywords().count(word) > 0;
        case Language::Meson:      return mesonKeywords().count(word) > 0;
        case Language::Json:       return word == "true" || word == "false" || word == "null";
        default:                   return false;
    }
}

bool isTypeName(std::string_view word, Language lang) {
    if (lang == Language::Cpp || lang == Language::C) {
        return cppTypes().count(word) > 0;
    }
    if (lang == Language::Rust) {
        return word == "i8" || word == "i16" || word == "i32" || word == "i64" ||
               word == "u8" || word == "u16" || word == "u32" || word == "u64" ||
               word == "usize" || word == "isize" || word == "f32" || word == "f64" ||
               word == "bool" || word == "str" || word == "String" || word == "Vec" ||
               word == "Option" || word == "Result";
    }
    return false;
}

} // namespace

Language detectLanguageFromPath(std::string_view path) noexcept {
    const auto slash = path.find_last_of("/\\");
    const std::string_view filename = (slash == std::string_view::npos) ? path : path.substr(slash + 1);
    const std::string lower_name = toLowerCopy(filename);

    if (lower_name == "meson.build" || lower_name == "meson_options.txt") {
        return Language::Meson;
    }

    const auto dot = lower_name.find_last_of('.');
    if (dot == std::string::npos) return Language::PlainText;
    const std::string ext = lower_name.substr(dot + 1);

    if (ext == "cpp" || ext == "cc" || ext == "cxx" || ext == "hpp" || ext == "hh" || ext == "hxx" || ext == "h")
        return Language::Cpp;
    if (ext == "c")
        return Language::C;
    if (ext == "py" || ext == "pyi")
        return Language::Python;
    if (ext == "js" || ext == "mjs" || ext == "cjs" || ext == "ts" || ext == "tsx" || ext == "jsx")
        return Language::JavaScript;
    if (ext == "json" || ext == "jsonc")
        return Language::Json;
    if (ext == "rs")
        return Language::Rust;
    if (ext == "sh" || ext == "bash" || ext == "zsh")
        return Language::Shell;
    if (ext == "md" || ext == "markdown")
        return Language::Markdown;

    return Language::PlainText;
}

std::string_view languageDisplayName(Language lang) noexcept {
    switch (lang) {
        case Language::PlainText:  return "Plain Text";
        case Language::Cpp:        return "C++";
        case Language::C:          return "C";
        case Language::Python:     return "Python";
        case Language::JavaScript: return "JavaScript";
        case Language::Json:       return "JSON";
        case Language::Rust:       return "Rust";
        case Language::Shell:      return "Shell";
        case Language::Meson:      return "Meson";
        case Language::Markdown:   return "Markdown";
    }
    return "Plain Text";
}

Language nextLanguage(Language lang) noexcept {
    uint8_t next = (static_cast<uint8_t>(lang) + 1) % 10;
    return static_cast<Language>(next);
}

std::vector<HighlightToken> tokenizeLine(std::string_view line, Language lang, bool& in_block_comment) {
    std::vector<HighlightToken> tokens;
    const size_t n = line.size();
    if (n == 0) return tokens;

    if (lang == Language::PlainText) {
        tokens.push_back({0, n, TokenKind::Normal});
        return tokens;
    }

    if (lang == Language::Markdown) {
        size_t i = 0;
        while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i < n && line[i] == '#') {
            tokens.push_back({0, n, TokenKind::Keyword});
            return tokens;
        }
        if (i < n && (line[i] == '>' || line[i] == '-' || line[i] == '*')) {
            tokens.push_back({0, i + 1, TokenKind::Preprocessor});
            if (i + 1 < n) tokens.push_back({i + 1, n - (i + 1), TokenKind::Normal});
            return tokens;
        }
        tokens.push_back({0, n, TokenKind::Normal});
        return tokens;
    }

    const bool c_like = (lang == Language::Cpp || lang == Language::C ||
                         lang == Language::JavaScript || lang == Language::Rust);
    const bool hash_comment = (lang == Language::Python || lang == Language::Shell || lang == Language::Meson);

    size_t i = 0;

    // Handle ongoing block comment
    if (in_block_comment && c_like) {
        size_t end_pos = line.find("*/", i);
        if (end_pos == std::string_view::npos) {
            tokens.push_back({0, n, TokenKind::Comment});
            return tokens;
        }
        tokens.push_back({0, end_pos + 2, TokenKind::Comment});
        in_block_comment = false;
        i = end_pos + 2;
    }

    // Leading whitespace
    size_t ws_end = i;
    while (ws_end < n && (line[ws_end] == ' ' || line[ws_end] == '\t')) ++ws_end;
    if (ws_end > i) {
        tokens.push_back({i, ws_end - i, TokenKind::Normal});
        i = ws_end;
    }

    // C/C++ preprocessor directive at start of line
    if ((lang == Language::Cpp || lang == Language::C) && i < n && line[i] == '#') {
        size_t start = i;
        ++i;
        while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
        while (i < n && isIdentChar(line[i])) ++i;
        tokens.push_back({start, i - start, TokenKind::Preprocessor});
    }

    while (i < n) {
        char c = line[i];

        // Line comments
        if (c_like && c == '/' && i + 1 < n && line[i + 1] == '/') {
            tokens.push_back({i, n - i, TokenKind::Comment});
            break;
        }
        if (hash_comment && c == '#') {
            tokens.push_back({i, n - i, TokenKind::Comment});
            break;
        }

        // Block comment start
        if (c_like && c == '/' && i + 1 < n && line[i + 1] == '*') {
            size_t end_pos = line.find("*/", i + 2);
            if (end_pos == std::string_view::npos) {
                tokens.push_back({i, n - i, TokenKind::Comment});
                in_block_comment = true;
                break;
            }
            tokens.push_back({i, (end_pos + 2) - i, TokenKind::Comment});
            i = end_pos + 2;
            continue;
        }

        // Strings & char literals
        if (c == '"' || (c == '\'' && lang != Language::Json)) {
            char quote = c;
            size_t start = i++;
            while (i < n) {
                if (line[i] == '\\' && i + 1 < n) {
                    i += 2;
                    continue;
                }
                if (line[i] == quote) {
                    ++i;
                    break;
                }
                ++i;
            }
            // In JSON, key before ':' gets keyword/type tint
            TokenKind tk = TokenKind::String;
            if (lang == Language::Json) {
                size_t probe = i;
                while (probe < n && (line[probe] == ' ' || line[probe] == '\t')) ++probe;
                if (probe < n && line[probe] == ':') tk = TokenKind::Type;
            }
            tokens.push_back({start, i - start, tk});
            continue;
        }

        // Angle-bracket include header: <iostream>
        if ((lang == Language::Cpp || lang == Language::C) && c == '<' && !tokens.empty() &&
            tokens.front().kind == TokenKind::Preprocessor) {
            size_t close_pos = line.find('>', i + 1);
            if (close_pos != std::string_view::npos) {
                tokens.push_back({i, (close_pos + 1) - i, TokenKind::String});
                i = close_pos + 1;
                continue;
            }
        }

        // Numbers (decimal, hex, float)
        if (std::isdigit(static_cast<unsigned char>(c))) {
            size_t start = i++;
            if (c == '0' && i < n && (line[i] == 'x' || line[i] == 'X' || line[i] == 'b' || line[i] == 'B')) {
                ++i;
            }
            while (i < n && (std::isalnum(static_cast<unsigned char>(line[i])) || line[i] == '.' || line[i] == '\'' || line[i] == '_')) {
                ++i;
            }
            tokens.push_back({start, i - start, TokenKind::Number});
            continue;
        }

        // Identifiers / Keywords / Types / Functions
        if (isIdentStart(c)) {
            size_t start = i++;
            while (i < n && isIdentChar(line[i])) ++i;
            std::string_view word = line.substr(start, i - start);

            TokenKind tk = TokenKind::Normal;
            if (isKeyword(word, lang)) {
                tk = TokenKind::Keyword;
            } else if (isTypeName(word, lang)) {
                tk = TokenKind::Type;
            } else {
                size_t probe = i;
                while (probe < n && (line[probe] == ' ' || line[probe] == '\t')) ++probe;
                if (probe < n && line[probe] == '(') {
                    tk = TokenKind::Function;
                }
            }
            tokens.push_back({start, i - start, tk});
            continue;
        }

        // Operators / punctuation / whitespace
        size_t start = i++;
        while (i < n && !isIdentStart(line[i]) && !std::isdigit(static_cast<unsigned char>(line[i])) &&
               line[i] != '"' && line[i] != '\'' && line[i] != '/' && line[i] != '#') {
            ++i;
        }
        tokens.push_back({start, i - start, TokenKind::Normal});
    }

    return tokens;
}

} // namespace vtext

