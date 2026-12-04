#pragma once
/// @file document.hpp
/// @brief Multi-line UTF-8 text document model with undo/redo, selection, and file I/O.

#include "core/syntax_highlighter.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace vtext {

struct TextPos {
    size_t line = 0;
    size_t col  = 0;

    bool operator==(const TextPos&) const = default;
    bool operator<(const TextPos& o) const {
        return (line != o.line) ? (line < o.line) : (col < o.col);
    }
    bool operator<=(const TextPos& o) const { return !(o < *this); }
};

struct UndoSnapshot {
    std::vector<std::string> lines;
    TextPos cursor;
    TextPos anchor;
};

class Document {
public:
    Document();
    explicit Document(std::string title, std::string initial_content = "", Language lang = Language::PlainText);

    // File operations
    bool loadFromFile(const std::string& path);
    bool save();
    bool saveAs(const std::string& path);

    // Metadata
    [[nodiscard]] const std::string& filePath() const { return file_path_; }
    [[nodiscard]] const std::string& displayName() const { return display_name_; }
    [[nodiscard]] bool isModified() const { return modified_; }
    [[nodiscard]] bool hasFilePath() const { return !file_path_.empty(); }
    [[nodiscard]] Language language() const { return language_; }
    void setLanguage(Language lang) { language_ = lang; }

    [[nodiscard]] bool useCrlf() const { return use_crlf_; }
    void setUseCrlf(bool crlf) { use_crlf_ = crlf; modified_ = true; }

    [[nodiscard]] bool useTabs() const { return use_tabs_; }
    [[nodiscard]] int tabWidth() const { return tab_width_; }
    void cycleIndentMode();
    [[nodiscard]] std::string indentLabel() const;

    // Content access
    [[nodiscard]] const std::vector<std::string>& lines() const { return lines_; }
    [[nodiscard]] size_t lineCount() const { return lines_.size(); }
    [[nodiscard]] const std::string& lineAt(size_t idx) const;
    [[nodiscard]] std::string fullText() const;

    // Cursor & selection
    [[nodiscard]] TextPos cursor() const { return cursor_; }
    [[nodiscard]] TextPos anchor() const { return anchor_; }
    [[nodiscard]] bool hasSelection() const { return cursor_ != anchor_; }
    void selectionRange(TextPos& start, TextPos& end) const;
    [[nodiscard]] std::string selectedText() const;
    [[nodiscard]] size_t selectedCharCount() const;

    void setCursor(TextPos pos, bool keep_selection = false);
    void selectAll();
    void clearSelection();
    void selectWordAt(TextPos pos);
    void selectLineAt(size_t line_idx);

    // Navigation
    void moveLeft(bool shift, bool ctrl);
    void moveRight(bool shift, bool ctrl);
    void moveUp(bool shift);
    void moveDown(bool shift);
    void moveHome(bool shift, bool ctrl);
    void moveEnd(bool shift, bool ctrl);
    void movePage(int delta_lines, bool shift);

    // Editing
    void insertText(std::string_view text);
    void insertNewline();
    void insertTab(bool unindent);
    void backspace(bool ctrl);
    void deleteForward(bool ctrl);
    void deleteSelection();
    void duplicateLine();

    // Undo / Redo
    [[nodiscard]] bool canUndo() const { return !undo_stack_.empty(); }
    [[nodiscard]] bool canRedo() const { return !redo_stack_.empty(); }
    bool undo();
    bool redo();

    // Search
    struct FindMatch {
        size_t line = 0;
        size_t start_col = 0;
        size_t length = 0;
    };
    [[nodiscard]] std::vector<FindMatch> findAll(std::string_view query, bool case_sensitive = false) const;

    // Viewport scroll state (per-tab persistence)
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;

private:
    void pushUndo();
    void clampCursor();
    [[nodiscard]] size_t prevUtf8Col(size_t line_idx, size_t col) const;
    [[nodiscard]] size_t nextUtf8Col(size_t line_idx, size_t col) const;

    std::vector<std::string> lines_;
    std::string file_path_;
    std::string display_name_ = "untitled.txt";
    Language language_ = Language::PlainText;
    bool modified_ = false;
    bool use_crlf_ = false;
    bool use_tabs_ = false;
    int  tab_width_ = 4;

    TextPos cursor_{0, 0};
    TextPos anchor_{0, 0};
    size_t preferred_col_ = 0;

    std::vector<UndoSnapshot> undo_stack_;
    std::vector<UndoSnapshot> redo_stack_;
    static constexpr size_t kMaxUndo = 200;
};

} // namespace vtext

