/// @file document.cpp
/// @brief Multi-line UTF-8 text document implementation.

#include "core/document.hpp"
#include "core/i18n.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace vtext {

namespace {

bool isWordChar(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) || c == '_' || uc >= 0x80;
}

bool isContinuationByte(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

} // namespace

Document::Document() {
    lines_.emplace_back();
}

Document::Document(std::string title, std::string initial_content, Language lang)
    : display_name_(std::move(title)), language_(lang) {
    if (initial_content.empty()) {
        lines_.emplace_back();
        return;
    }

    size_t pos = 0;
    while (pos <= initial_content.size()) {
        size_t nl = initial_content.find('\n', pos);
        if (nl == std::string::npos) {
            std::string part = initial_content.substr(pos);
            if (!part.empty() && part.back() == '\r') {
                part.pop_back();
                use_crlf_ = true;
            }
            lines_.push_back(std::move(part));
            break;
        }
        std::string part = initial_content.substr(pos, nl - pos);
        if (!part.empty() && part.back() == '\r') {
            part.pop_back();
            use_crlf_ = true;
        }
        lines_.push_back(std::move(part));
        pos = nl + 1;
    }
    if (lines_.empty()) lines_.emplace_back();
}

bool Document::loadFromFile(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;

    std::ostringstream ss;
    ss << ifs.rdbuf();
    std::string raw = ss.str();

    lines_.clear();
    use_crlf_ = false;

    size_t pos = 0;
    while (pos <= raw.size()) {
        size_t nl = raw.find('\n', pos);
        if (nl == std::string::npos) {
            std::string part = raw.substr(pos);
            if (!part.empty() && part.back() == '\r') {
                part.pop_back();
                use_crlf_ = true;
            }
            lines_.push_back(std::move(part));
            break;
        }
        std::string part = raw.substr(pos, nl - pos);
        if (!part.empty() && part.back() == '\r') {
            part.pop_back();
            use_crlf_ = true;
        }
        lines_.push_back(std::move(part));
        pos = nl + 1;
    }
    if (lines_.empty()) lines_.emplace_back();

    file_path_ = path;
    display_name_ = std::filesystem::path(path).filename().string();
    if (display_name_.empty()) display_name_ = path;
    language_ = detectLanguageFromPath(path);
    modified_ = false;
    cursor_ = {0, 0};
    anchor_ = {0, 0};
    preferred_col_ = 0;
    scroll_x = 0.0f;
    scroll_y = 0.0f;
    undo_stack_.clear();
    redo_stack_.clear();
    return true;
}

bool Document::save() {
    if (file_path_.empty()) return false;
    return saveAs(file_path_);
}

bool Document::saveAs(const std::string& path) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;

    const char* eol = use_crlf_ ? "\r\n" : "\n";
    for (size_t i = 0; i < lines_.size(); ++i) {
        ofs.write(lines_[i].data(), static_cast<std::streamsize>(lines_[i].size()));
        if (i + 1 < lines_.size()) {
            ofs << eol;
        }
    }
    if (!ofs.good()) return false;

    file_path_ = path;
    display_name_ = std::filesystem::path(path).filename().string();
    if (display_name_.empty()) display_name_ = path;
    language_ = detectLanguageFromPath(path);
    modified_ = false;
    return true;
}

void Document::cycleIndentMode() {
    if (!use_tabs_ && tab_width_ == 4) {
        tab_width_ = 2;
    } else if (!use_tabs_ && tab_width_ == 2) {
        use_tabs_ = true;
        tab_width_ = 4;
    } else {
        use_tabs_ = false;
        tab_width_ = 4;
    }
}

std::string Document::indentLabel() const {
    if (use_tabs_) return i18n::tr("Tabs: {count}", {{"count", std::to_string(tab_width_)}});
    return i18n::tr("Spaces: {count}", {{"count", std::to_string(tab_width_)}});
}

const std::string& Document::lineAt(size_t idx) const {
    static const std::string kEmpty;
    if (idx >= lines_.size()) return kEmpty;
    return lines_[idx];
}

std::string Document::fullText() const {
    std::string out;
    const char* eol = use_crlf_ ? "\r\n" : "\n";
    for (size_t i = 0; i < lines_.size(); ++i) {
        out += lines_[i];
        if (i + 1 < lines_.size()) out += eol;
    }
    return out;
}

void Document::selectionRange(TextPos& start, TextPos& end) const {
    if (cursor_ < anchor_) {
        start = cursor_;
        end   = anchor_;
    } else {
        start = anchor_;
        end   = cursor_;
    }
}

std::string Document::selectedText() const {
    if (!hasSelection()) return "";
    TextPos s, e;
    selectionRange(s, e);
    if (s.line == e.line) {
        return lines_[s.line].substr(s.col, e.col - s.col);
    }
    std::string out = lines_[s.line].substr(s.col);
    out += '\n';
    for (size_t l = s.line + 1; l < e.line; ++l) {
        out += lines_[l];
        out += '\n';
    }
    out += lines_[e.line].substr(0, e.col);
    return out;
}

size_t Document::selectedCharCount() const {
    if (!hasSelection()) return 0;
    std::string sel = selectedText();
    size_t count = 0;
    for (char c : sel) {
        if (!isContinuationByte(c)) ++count;
    }
    return count;
}

void Document::clampCursor() {
    if (lines_.empty()) lines_.emplace_back();
    if (cursor_.line >= lines_.size()) cursor_.line = lines_.size() - 1;
    if (cursor_.col > lines_[cursor_.line].size()) cursor_.col = lines_[cursor_.line].size();
    if (anchor_.line >= lines_.size()) anchor_.line = lines_.size() - 1;
    if (anchor_.col > lines_[anchor_.line].size()) anchor_.col = lines_[anchor_.line].size();
}

size_t Document::prevUtf8Col(size_t line_idx, size_t col) const {
    if (col == 0 || line_idx >= lines_.size()) return 0;
    const auto& s = lines_[line_idx];
    size_t i = std::min(col, s.size());
    --i;
    while (i > 0 && isContinuationByte(s[i])) --i;
    return i;
}

size_t Document::nextUtf8Col(size_t line_idx, size_t col) const {
    if (line_idx >= lines_.size()) return 0;
    const auto& s = lines_[line_idx];
    if (col >= s.size()) return s.size();
    size_t i = col + 1;
    while (i < s.size() && isContinuationByte(s[i])) ++i;
    return i;
}

void Document::setCursor(TextPos pos, bool keep_selection) {
    if (lines_.empty()) lines_.emplace_back();
    pos.line = std::min(pos.line, lines_.size() - 1);
    pos.col  = std::min(pos.col, lines_[pos.line].size());
    cursor_ = pos;
    if (!keep_selection) anchor_ = cursor_;
    preferred_col_ = cursor_.col;
}

void Document::selectAll() {
    if (lines_.empty()) return;
    anchor_ = {0, 0};
    cursor_ = {lines_.size() - 1, lines_.back().size()};
    preferred_col_ = cursor_.col;
}

void Document::clearSelection() {
    anchor_ = cursor_;
}

void Document::selectWordAt(TextPos pos) {
    if (lines_.empty()) return;
    pos.line = std::min(pos.line, lines_.size() - 1);
    const auto& line = lines_[pos.line];
    pos.col = std::min(pos.col, line.size());
    if (line.empty()) {
        setCursor(pos, false);
        return;
    }

    size_t idx = (pos.col == line.size() && pos.col > 0) ? pos.col - 1 : pos.col;
    bool target_word = isWordChar(line[idx]);
    size_t start = idx;
    while (start > 0 && isWordChar(line[start - 1]) == target_word) --start;
    size_t end = idx + 1;
    while (end < line.size() && isWordChar(line[end]) == target_word) ++end;

    anchor_ = {pos.line, start};
    cursor_ = {pos.line, end};
    preferred_col_ = cursor_.col;
}

void Document::selectLineAt(size_t line_idx) {
    if (lines_.empty()) return;
    line_idx = std::min(line_idx, lines_.size() - 1);
    anchor_ = {line_idx, 0};
    if (line_idx + 1 < lines_.size()) {
        cursor_ = {line_idx + 1, 0};
    } else {
        cursor_ = {line_idx, lines_[line_idx].size()};
    }
    preferred_col_ = cursor_.col;
}

void Document::moveLeft(bool shift, bool ctrl) {
    if (!shift && hasSelection()) {
        TextPos s, e;
        selectionRange(s, e);
        setCursor(s, false);
        return;
    }

    if (cursor_.col > 0) {
        if (ctrl) {
            const auto& line = lines_[cursor_.line];
            size_t c = cursor_.col;
            while (c > 0 && !isWordChar(line[c - 1])) --c;
            while (c > 0 && isWordChar(line[c - 1])) --c;
            cursor_.col = c;
        } else {
            cursor_.col = prevUtf8Col(cursor_.line, cursor_.col);
        }
    } else if (cursor_.line > 0) {
        cursor_.line -= 1;
        cursor_.col = lines_[cursor_.line].size();
    }

    if (!shift) anchor_ = cursor_;
    preferred_col_ = cursor_.col;
}

void Document::moveRight(bool shift, bool ctrl) {
    if (!shift && hasSelection()) {
        TextPos s, e;
        selectionRange(s, e);
        setCursor(e, false);
        return;
    }

    const auto& line = lines_[cursor_.line];
    if (cursor_.col < line.size()) {
        if (ctrl) {
            size_t c = cursor_.col;
            while (c < line.size() && isWordChar(line[c])) ++c;
            while (c < line.size() && !isWordChar(line[c])) ++c;
            cursor_.col = c;
        } else {
            cursor_.col = nextUtf8Col(cursor_.line, cursor_.col);
        }
    } else if (cursor_.line + 1 < lines_.size()) {
        cursor_.line += 1;
        cursor_.col = 0;
    }

    if (!shift) anchor_ = cursor_;
    preferred_col_ = cursor_.col;
}

void Document::moveUp(bool shift) {
    if (cursor_.line > 0) {
        cursor_.line -= 1;
        cursor_.col = std::min(preferred_col_, lines_[cursor_.line].size());
        while (cursor_.col > 0 && cursor_.col < lines_[cursor_.line].size() &&
               isContinuationByte(lines_[cursor_.line][cursor_.col])) {
            --cursor_.col;
        }
    } else {
        cursor_.col = 0;
    }
    if (!shift) anchor_ = cursor_;
}

void Document::moveDown(bool shift) {
    if (cursor_.line + 1 < lines_.size()) {
        cursor_.line += 1;
        cursor_.col = std::min(preferred_col_, lines_[cursor_.line].size());
        while (cursor_.col > 0 && cursor_.col < lines_[cursor_.line].size() &&
               isContinuationByte(lines_[cursor_.line][cursor_.col])) {
            --cursor_.col;
        }
    } else {
        cursor_.col = lines_[cursor_.line].size();
    }
    if (!shift) anchor_ = cursor_;
}

void Document::moveHome(bool shift, bool ctrl) {
    if (ctrl) {
        cursor_ = {0, 0};
    } else {
        // Smart Home: toggle between first non-whitespace and col 0
        const auto& line = lines_[cursor_.line];
        size_t first_non_ws = 0;
        while (first_non_ws < line.size() && (line[first_non_ws] == ' ' || line[first_non_ws] == '\t')) {
            ++first_non_ws;
        }
        cursor_.col = (cursor_.col == first_non_ws) ? 0 : first_non_ws;
    }
    if (!shift) anchor_ = cursor_;
    preferred_col_ = cursor_.col;
}

void Document::moveEnd(bool shift, bool ctrl) {
    if (ctrl) {
        cursor_ = {lines_.size() - 1, lines_.back().size()};
    } else {
        cursor_.col = lines_[cursor_.line].size();
    }
    if (!shift) anchor_ = cursor_;
    preferred_col_ = cursor_.col;
}

void Document::movePage(int delta_lines, bool shift) {
    int target = static_cast<int>(cursor_.line) + delta_lines;
    target = std::clamp(target, 0, static_cast<int>(lines_.size()) - 1);
    cursor_.line = static_cast<size_t>(target);
    cursor_.col  = std::min(preferred_col_, lines_[cursor_.line].size());
    if (!shift) anchor_ = cursor_;
}

void Document::pushUndo() {
    undo_stack_.push_back(UndoSnapshot{lines_, cursor_, anchor_});
    if (undo_stack_.size() > kMaxUndo) {
        undo_stack_.erase(undo_stack_.begin());
    }
    redo_stack_.clear();
}

bool Document::undo() {
    if (undo_stack_.empty()) return false;
    redo_stack_.push_back(UndoSnapshot{lines_, cursor_, anchor_});
    auto snap = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    lines_  = std::move(snap.lines);
    cursor_ = snap.cursor;
    anchor_ = snap.anchor;
    clampCursor();
    preferred_col_ = cursor_.col;
    modified_ = true;
    return true;
}

bool Document::redo() {
    if (redo_stack_.empty()) return false;
    undo_stack_.push_back(UndoSnapshot{lines_, cursor_, anchor_});
    auto snap = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    lines_  = std::move(snap.lines);
    cursor_ = snap.cursor;
    anchor_ = snap.anchor;
    clampCursor();
    preferred_col_ = cursor_.col;
    modified_ = true;
    return true;
}

void Document::deleteSelection() {
    if (!hasSelection()) return;
    TextPos s, e;
    selectionRange(s, e);

    if (s.line == e.line) {
        lines_[s.line].erase(s.col, e.col - s.col);
    } else {
        std::string tail = lines_[e.line].substr(e.col);
        lines_[s.line].erase(s.col);
        lines_[s.line] += tail;
        lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(s.line + 1),
                     lines_.begin() + static_cast<std::ptrdiff_t>(e.line + 1));
    }

    cursor_ = s;
    anchor_ = s;
    preferred_col_ = cursor_.col;
    modified_ = true;
}

void Document::insertText(std::string_view text) {
    if (text.empty()) return;
    pushUndo();
    if (hasSelection()) deleteSelection();

    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string_view chunk = (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!chunk.empty() && chunk.back() == '\r') {
            chunk.remove_suffix(1);
        }

        lines_[cursor_.line].insert(cursor_.col, chunk);
        cursor_.col += chunk.size();

        if (nl == std::string_view::npos) break;

        // Split line
        std::string rest = lines_[cursor_.line].substr(cursor_.col);
        lines_[cursor_.line].erase(cursor_.col);
        lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(cursor_.line + 1), std::move(rest));
        cursor_.line += 1;
        cursor_.col = 0;
        pos = nl + 1;
    }

    anchor_ = cursor_;
    preferred_col_ = cursor_.col;
    modified_ = true;
}

void Document::insertNewline() {
    pushUndo();
    if (hasSelection()) deleteSelection();

    const std::string& cur = lines_[cursor_.line];
    // Preserve leading indentation
    size_t indent_len = 0;
    while (indent_len < cursor_.col && indent_len < cur.size() &&
           (cur[indent_len] == ' ' || cur[indent_len] == '\t')) {
        ++indent_len;
    }
    std::string indent = cur.substr(0, indent_len);

    // Auto-indent extra level after '{' or ':'
    if (cursor_.col > 0 && (cur[cursor_.col - 1] == '{' || cur[cursor_.col - 1] == ':')) {
        indent += use_tabs_ ? std::string("\t") : std::string(static_cast<size_t>(tab_width_), ' ');
    }

    std::string rest = cur.substr(cursor_.col);
    lines_[cursor_.line].erase(cursor_.col);
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(cursor_.line + 1), indent + rest);

    cursor_.line += 1;
    cursor_.col = indent.size();
    anchor_ = cursor_;
    preferred_col_ = cursor_.col;
    modified_ = true;
}

void Document::insertTab(bool unindent) {
    pushUndo();
    const std::string unit = use_tabs_ ? std::string("\t") : std::string(static_cast<size_t>(tab_width_), ' ');

    if (!unindent && !hasSelection()) {
        lines_[cursor_.line].insert(cursor_.col, unit);
        cursor_.col += unit.size();
        anchor_ = cursor_;
        preferred_col_ = cursor_.col;
        modified_ = true;
        return;
    }

    TextPos s, e;
    selectionRange(s, e);
    size_t end_line = (e.line > s.line && e.col == 0) ? (e.line - 1) : e.line;

    for (size_t l = s.line; l <= end_line; ++l) {
        if (!unindent) {
            lines_[l].insert(0, unit);
        } else {
            if (!lines_[l].empty() && lines_[l][0] == '\t') {
                lines_[l].erase(0, 1);
            } else {
                size_t spaces = 0;
                while (spaces < static_cast<size_t>(tab_width_) && spaces < lines_[l].size() && lines_[l][spaces] == ' ') {
                    ++spaces;
                }
                if (spaces > 0) lines_[l].erase(0, spaces);
            }
        }
    }

    clampCursor();
    preferred_col_ = cursor_.col;
    modified_ = true;
}

void Document::backspace(bool ctrl) {
    if (hasSelection()) {
        pushUndo();
        deleteSelection();
        return;
    }
    if (cursor_.line == 0 && cursor_.col == 0) return;

    pushUndo();
    if (cursor_.col > 0) {
        size_t del_to = cursor_.col;
        size_t del_from = prevUtf8Col(cursor_.line, cursor_.col);
        if (ctrl) {
            const auto& line = lines_[cursor_.line];
            size_t c = cursor_.col;
            while (c > 0 && !isWordChar(line[c - 1])) --c;
            while (c > 0 && isWordChar(line[c - 1])) --c;
            del_from = c;
        }
        lines_[cursor_.line].erase(del_from, del_to - del_from);
        cursor_.col = del_from;
    } else {
        size_t prev_len = lines_[cursor_.line - 1].size();
        lines_[cursor_.line - 1] += lines_[cursor_.line];
        lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(cursor_.line));
        cursor_.line -= 1;
        cursor_.col = prev_len;
    }

    anchor_ = cursor_;
    preferred_col_ = cursor_.col;
    modified_ = true;
}

void Document::deleteForward(bool ctrl) {
    if (hasSelection()) {
        pushUndo();
        deleteSelection();
        return;
    }
    const auto& line = lines_[cursor_.line];
    if (cursor_.line + 1 == lines_.size() && cursor_.col >= line.size()) return;

    pushUndo();
    if (cursor_.col < line.size()) {
        size_t del_to = nextUtf8Col(cursor_.line, cursor_.col);
        if (ctrl) {
            size_t c = cursor_.col;
            while (c < line.size() && isWordChar(line[c])) ++c;
            while (c < line.size() && !isWordChar(line[c])) ++c;
            del_to = c;
        }
        lines_[cursor_.line].erase(cursor_.col, del_to - cursor_.col);
    } else {
        lines_[cursor_.line] += lines_[cursor_.line + 1];
        lines_.erase(lines_.begin() + static_cast<std::ptrdiff_t>(cursor_.line + 1));
    }

    anchor_ = cursor_;
    preferred_col_ = cursor_.col;
    modified_ = true;
}

void Document::duplicateLine() {
    pushUndo();
    std::string copy = lines_[cursor_.line];
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(cursor_.line + 1), std::move(copy));
    cursor_.line += 1;
    anchor_ = cursor_;
    modified_ = true;
}

std::vector<Document::FindMatch> Document::findAll(std::string_view query, bool case_sensitive) const {
    std::vector<FindMatch> matches;
    if (query.empty()) return matches;

    std::string needle(query);
    if (!case_sensitive) {
        std::transform(needle.begin(), needle.end(), needle.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
    }

    for (size_t l = 0; l < lines_.size(); ++l) {
        std::string hay = lines_[l];
        if (!case_sensitive) {
            std::transform(hay.begin(), hay.end(), hay.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
        }
        size_t pos = 0;
        while ((pos = hay.find(needle, pos)) != std::string::npos) {
            matches.push_back({l, pos, query.size()});
            pos += query.size();
        }
    }
    return matches;
}

} // namespace vtext

