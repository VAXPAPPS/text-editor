/// @file editor_app.cpp
/// @brief VAXP Text Editor — ENKI Reactive Desktop Application.
///
/// Features:
///   - Seamless Sovereign CSD (TitleBarStyle::Sovereign) + OS-connected ThemeManager
///   - Integrated pill tab strip in the titlebar with active close button & '+' button
///   - D-Bus Global Menu (com.canonical.dbusmenu + com.canonical.AppMenu.Registrar)
///   - Multi-tab UTF-8 code & text editing with syntax highlighting, line numbers, undo/redo,
///     clipboard, inline Find bar, and native FilePicker dialogs

#include "ui/editor_app.hpp"
#include "ui/code_canvas.hpp"
#include "core/document.hpp"
#include "core/global_menu_exporter.hpp"
#include "core/i18n.hpp"
#include "core/native_file_dialog.hpp"
#include "core/syntax_highlighter.hpp"

#include "enki/app/app.hpp"
#include "enki/app/theme.hpp"
#include "enki/animation/ticker.hpp"
#include "enki/platform/clipboard.hpp"
#include "enki/platform/platform.hpp"
#include "enki/rendering/canvas.hpp"
#include "enki/rendering/paint.hpp"
#include "enki/rendering/path.hpp"
#include "enki/widgets/container.hpp"
#include "enki/widgets/detail/canvas_painter.hpp"
#include "enki/widgets/flexbox.hpp"
#include "enki/widgets/gesture_detector.hpp"
#include "enki/widgets/text.hpp"
#include "enki/widgets/window_frame.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace vtext {

using namespace enki;

namespace {

WidgetPtr makeDirText(std::string s, TextStyle st, TextDirection dir) {
    auto w = text(std::move(s), std::move(st));
    w->text_direction = dir;
    return w;
}

std::vector<WidgetPtr> maybeMirror(std::vector<WidgetPtr> items, bool rtl) {
    if (rtl) std::reverse(items.begin(), items.end());
    return items;
}

WidgetPtr makeCloseGlyph(Color color, float size = 9.0f) {
    return detail::canvasPainter({
        .painter = [color](Canvas& canvas, Size sz) {
            const float pad = sz.width * 0.22f;
            Path p;
            p.moveTo(pad, pad);
            p.lineTo(sz.width - pad, sz.height - pad);
            p.moveTo(sz.width - pad, pad);
            p.lineTo(pad, sz.height - pad);

            Paint stroke;
            stroke.setAntiAlias(true);
            stroke.setStyle(PaintStyle::Stroke);
            stroke.setStrokeWidth(1.35f);
            stroke.setStrokeCap(StrokeCap::Round);
            stroke.setColor(color);
            canvas.drawPath(p, stroke);
        },
        .width  = StyleValue::point(size),
        .height = StyleValue::point(size),
    });
}

WidgetPtr makePlusGlyph(Color color, float size = 12.0f) {
    return detail::canvasPainter({
        .painter = [color](Canvas& canvas, Size sz) {
            const float cx = sz.width * 0.5f;
            const float cy = sz.height * 0.5f;
            const float r  = sz.width * 0.34f;
            Path p;
            p.moveTo(cx - r, cy);
            p.lineTo(cx + r, cy);
            p.moveTo(cx, cy - r);
            p.lineTo(cx, cy + r);

            Paint stroke;
            stroke.setAntiAlias(true);
            stroke.setStyle(PaintStyle::Stroke);
            stroke.setStrokeWidth(1.5f);
            stroke.setStrokeCap(StrokeCap::Round);
            stroke.setColor(color);
            canvas.drawPath(p, stroke);
        },
        .width  = StyleValue::point(size),
        .height = StyleValue::point(size),
    });
}

WidgetPtr makeChevronGlyph(Color color, bool right, float size = 10.0f) {
    return detail::canvasPainter({
        .painter = [color, right](Canvas& canvas, Size sz) {
            const float mid_y = sz.height * 0.5f;
            const float dx = sz.width * 0.22f;
            const float dy = sz.height * 0.28f;
            const float cx = sz.width * 0.5f;
            Path p;
            if (right) {
                p.moveTo(cx - dx, mid_y - dy);
                p.lineTo(cx + dx, mid_y);
                p.lineTo(cx - dx, mid_y + dy);
            } else {
                p.moveTo(cx + dx, mid_y - dy);
                p.lineTo(cx - dx, mid_y);
                p.lineTo(cx + dx, mid_y + dy);
            }
            Paint stroke;
            stroke.setAntiAlias(true);
            stroke.setStyle(PaintStyle::Stroke);
            stroke.setStrokeWidth(1.45f);
            stroke.setStrokeCap(StrokeCap::Round);
            stroke.setStrokeJoin(StrokeJoin::Round);
            stroke.setColor(color);
            canvas.drawPath(p, stroke);
        },
        .width  = StyleValue::point(size),
        .height = StyleValue::point(size),
    });
}

std::string defaultHomeDir() {
    if (const char* home = std::getenv("HOME")) return std::string(home);
    return "/";
}

std::string makeStarterSample() {
    return
        "// Welcome to VAXP Text Editor\n"
        "// Press Ctrl+O to open a file, Ctrl+T for a new tab, or Ctrl+F to find.\n"
        "\n"
        "#include <string_view>\n"
        "\n"
        "static constexpr std::string_view kOperators[] = {\"+\", \"-\", \"*\", \"/\"};\n"
        "\n"
        "static bool isOperator(std::string_view key)\n"
        "{\n"
        "    for (const std::string_view op : kOperators) {\n"
        "        if (key == op)\n"
        "            return true;\n"
        "    }\n"
        "    return false;\n"
        "}\n";
}

} // namespace

class TextEditorAppState : public State {
public:
    std::vector<std::shared_ptr<Document>> tabs_;
    int active_tab_ = 0;
    int untitled_counter_ = 1;

    float font_size_ = 13.5f;
    bool show_line_numbers_ = true;
    float viewport_h_ = 540.0f;
    int win_w_ = 980;

    // Caret blink state
    bool caret_visible_ = true;
    std::chrono::steady_clock::time_point last_blink_{};

    // Find bar state
    bool find_open_ = false;
    std::string find_query_;
    std::vector<Document::FindMatch> find_matches_;
    int active_match_idx_ = -1;

    // Transient status badge (e.g. "Saved")
    std::string status_notice_;
    std::chrono::steady_clock::time_point notice_until_{};

    // Native dialog worker-thread marshaling
    bool dialog_open_ = false;
    std::mutex dialog_mu_;
    std::vector<std::string> pending_open_paths_;
    bool has_pending_open_ = false;
    std::optional<std::pair<std::shared_ptr<Document>, std::string>> pending_save_result_;
    bool has_pending_save_ = false;

    // Tab strip scroll offset (when many tabs are open)
    int tab_scroll_offset_ = 0;

    // Global Menu & platform hooks
    GlobalMenuExporter global_menu_;
    SlotId key_down_slot_ = 0;
    SlotId text_input_slot_ = 0;
    SlotId resize_slot_ = 0;
    SlotId locale_slot_ = 0;
    size_t frame_cb_ = 0;

    std::shared_ptr<Document> activeDoc() const {
        if (tabs_.empty()) return nullptr;
        int idx = std::clamp(active_tab_, 0, static_cast<int>(tabs_.size()) - 1);
        return tabs_[static_cast<size_t>(idx)];
    }

    GlobalMenuState buildMenuState() const {
        int tmode = 0;
        switch (ThemeManager::mode()) {
            case ThemeMode::System: tmode = 0; break;
            case ThemeMode::Light:  tmode = 1; break;
            case ThemeMode::Dark:   tmode = 2; break;
            case ThemeMode::Live:   tmode = 3; break;
        }
        auto doc = activeDoc();
        return GlobalMenuState{
            .can_undo          = doc ? doc->canUndo() : false,
            .can_redo          = doc ? doc->canRedo() : false,
            .has_selection     = doc ? doc->hasSelection() : false,
            .show_line_numbers = show_line_numbers_,
            .theme_mode        = tmode,
            .locale_tag        = i18n::current_tag(),
        };
    }

    void resetCaretBlink() {
        caret_visible_ = true;
        last_blink_ = std::chrono::steady_clock::now();
    }

    void showNotice(std::string msg) {
        status_notice_ = std::move(msg);
        notice_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1800);
    }

    void scrollCursorIntoView() {
        auto doc = activeDoc();
        if (!doc) return;
        const float lh = std::round(font_size_ * 1.62f);
        const float cur_top = 10.0f + static_cast<float>(doc->cursor().line) * lh;
        const float cur_bot = cur_top + lh;
        const float vis_h = std::max(80.0f, viewport_h_);

        if (cur_top < doc->scroll_y + 10.0f) {
            doc->scroll_y = std::max(0.0f, cur_top - 10.0f);
        } else if (cur_bot > doc->scroll_y + vis_h - 16.0f) {
            doc->scroll_y = std::max(0.0f, cur_bot - vis_h + 16.0f);
        }
    }

    void refreshFindMatches(bool jump_to_first = false) {
        find_matches_.clear();
        active_match_idx_ = -1;
        auto doc = activeDoc();
        if (!doc || !find_open_ || find_query_.empty()) return;

        find_matches_ = doc->findAll(find_query_, false);
        if (!find_matches_.empty()) {
            active_match_idx_ = 0;
            if (jump_to_first) jumpToMatch(0);
        }
    }

    void jumpToMatch(int idx) {
        auto doc = activeDoc();
        if (!doc || find_matches_.empty()) return;
        int n = static_cast<int>(find_matches_.size());
        active_match_idx_ = ((idx % n) + n) % n;
        const auto& m = find_matches_[static_cast<size_t>(active_match_idx_)];
        doc->setCursor({m.line, m.start_col}, false);
        doc->setCursor({m.line, m.start_col + m.length}, true);
        scrollCursorIntoView();
    }

    void createNewTab() {
        std::string name = "untitled-" + std::to_string(untitled_counter_++) + ".txt";
        tabs_.push_back(std::make_shared<Document>(std::move(name), "", Language::PlainText));
        active_tab_ = static_cast<int>(tabs_.size()) - 1;
        resetCaretBlink();
        refreshFindMatches(false);
        setState([] {});
    }

    void closeTab(int idx) {
        if (idx < 0 || idx >= static_cast<int>(tabs_.size())) return;
        tabs_.erase(tabs_.begin() + idx);
        if (tabs_.empty()) {
            tabs_.push_back(std::make_shared<Document>("untitled.txt", "", Language::PlainText));
            active_tab_ = 0;
        } else if (active_tab_ >= static_cast<int>(tabs_.size())) {
            active_tab_ = static_cast<int>(tabs_.size()) - 1;
        }
        resetCaretBlink();
        refreshFindMatches(false);
        setState([] {});
    }

    void openFileAtPath(const std::string& path) {
        if (path.empty()) return;
        // Focus existing tab if already open
        for (size_t i = 0; i < tabs_.size(); ++i) {
            if (tabs_[i]->filePath() == path) {
                active_tab_ = static_cast<int>(i);
                resetCaretBlink();
                refreshFindMatches(false);
                setState([] {});
                return;
            }
        }
        auto doc = std::make_shared<Document>();
        if (doc->loadFromFile(path)) {
            tabs_.push_back(std::move(doc));
            active_tab_ = static_cast<int>(tabs_.size()) - 1;
            resetCaretBlink();
            refreshFindMatches(false);
            showNotice(i18n::tr("Opened"));
            setState([] {});
        } else {
            showNotice(i18n::tr("Open failed"));
            setState([] {});
        }
    }

    void triggerOpenDialog() {
        if (dialog_open_) return;
        dialog_open_ = true;
        openNativeFileDialog(true, [this](std::vector<std::string> paths) {
            std::lock_guard<std::mutex> lk(dialog_mu_);
            pending_open_paths_ = std::move(paths);
            has_pending_open_ = true;
        });
    }

    void triggerSaveAsDialog() {
        if (dialog_open_) return;
        auto doc = activeDoc();
        if (!doc) return;

        std::string init_dir = defaultHomeDir();
        if (doc->hasFilePath()) {
            init_dir = std::filesystem::path(doc->filePath()).parent_path().string();
        }
        std::string def_name = doc->displayName();

        dialog_open_ = true;
        saveNativeFileDialog(def_name, init_dir, [this, doc](std::string chosen_path) {
            std::lock_guard<std::mutex> lk(dialog_mu_);
            pending_save_result_ = std::make_pair(doc, std::move(chosen_path));
            has_pending_save_ = true;
        });
    }

    void triggerSave() {
        auto doc = activeDoc();
        if (!doc) return;
        if (!doc->hasFilePath()) {
            triggerSaveAsDialog();
            return;
        }
        if (doc->save()) {
            showNotice(i18n::tr("Saved"));
        } else {
            showNotice(i18n::tr("Save failed"));
        }
        setState([] {});
    }

    void copySelection() {
        auto doc = activeDoc();
        if (!doc || !Platform::instance()) return;
        std::string text_to_copy = doc->hasSelection()
            ? doc->selectedText()
            : (doc->lineAt(doc->cursor().line) + "\n");
        if (text_to_copy.empty()) return;
        ClipboardData data;
        data.setText(text_to_copy);
        Platform::instance()->setClipboardData(data, ClipboardType::Clipboard);
        Platform::instance()->setClipboardText(text_to_copy, ClipboardType::Clipboard);
    }

    void cutSelection() {
        auto doc = activeDoc();
        if (!doc || !doc->hasSelection()) return;
        copySelection();
        doc->backspace(false);
        scrollCursorIntoView();
        refreshFindMatches(false);
        setState([] {});
    }

    void pasteClipboard() {
        auto doc = activeDoc();
        if (!doc || !Platform::instance()) return;
        std::string clip = Platform::instance()->getClipboardText(ClipboardType::Clipboard);
        if (clip.empty()) {
            auto cd = Platform::instance()->getClipboardData(ClipboardType::Clipboard);
            if (cd.hasText()) clip = cd.getText();
        }
        if (clip.empty()) return;
        doc->insertText(clip);
        scrollCursorIntoView();
        refreshFindMatches(false);
        setState([] {});
    }

    void handleMenuAction(GlobalMenuAction act) {
        using A = GlobalMenuAction;
        auto doc = activeDoc();
        switch (act) {
            case A::NewTab:        createNewTab(); break;
            case A::OpenFile:      triggerOpenDialog(); break;
            case A::SaveFile:      triggerSave(); break;
            case A::SaveFileAs:    triggerSaveAsDialog(); break;
            case A::CloseTab:      closeTab(active_tab_); break;
            case A::QuitApp:       if (App::instance()) App::instance()->quit(); break;

            case A::Undo:
                if (doc && doc->undo()) { scrollCursorIntoView(); refreshFindMatches(false); setState([] {}); }
                break;
            case A::Redo:
                if (doc && doc->redo()) { scrollCursorIntoView(); refreshFindMatches(false); setState([] {}); }
                break;
            case A::Cut:           cutSelection(); break;
            case A::Copy:          copySelection(); break;
            case A::Paste:         pasteClipboard(); break;
            case A::SelectAll:
                if (doc) { doc->selectAll(); setState([] {}); }
                break;
            case A::DuplicateLine:
                if (doc) { doc->duplicateLine(); scrollCursorIntoView(); setState([] {}); }
                break;
            case A::Find:
                find_open_ = true;
                if (doc && doc->hasSelection()) {
                    std::string sel = doc->selectedText();
                    if (sel.find('\n') == std::string::npos) find_query_ = sel;
                }
                refreshFindMatches(true);
                setState([] {});
                break;

            case A::ToggleLineNumbers:
                setState([this]() { show_line_numbers_ = !show_line_numbers_; });
                break;
            case A::ZoomIn:
                setState([this]() { font_size_ = std::min(26.0f, font_size_ + 1.0f); });
                break;
            case A::ZoomOut:
                setState([this]() { font_size_ = std::max(9.0f, font_size_ - 1.0f); });
                break;
            case A::ZoomReset:
                setState([this]() { font_size_ = 13.5f; });
                break;

            case A::ThemeSystem: ThemeManager::setMode(ThemeMode::System); break;
            case A::ThemeLight:  ThemeManager::setMode(ThemeMode::Light);  break;
            case A::ThemeDark:   ThemeManager::setMode(ThemeMode::Dark);   break;
            case A::ThemeLive:   ThemeManager::setMode(ThemeMode::Live);   break;
            case A::None:        break;
        }
        global_menu_.sync_state(buildMenuState());
    }

    void handleTextInput(std::string_view input) {
        if (dialog_open_ || input.empty()) return;
        // Ignore control characters
        if (input.size() == 1 && static_cast<unsigned char>(input[0]) < 0x20) return;

        if (find_open_) {
            find_query_.append(input);
            refreshFindMatches(true);
            setState([] {});
            return;
        }

        auto doc = activeDoc();
        if (!doc) return;
        doc->insertText(input);
        resetCaretBlink();
        scrollCursorIntoView();
        refreshFindMatches(false);
        setState([] {});
    }

    void handleKeyDown(int key, int mods) {
        if (dialog_open_) return;

        constexpr int KEY_BACKSPACE = 0xff08;
        constexpr int KEY_TAB       = 0xff09;
        constexpr int KEY_RETURN    = 0xff0d;
        constexpr int KEY_ESCAPE    = 0xff1b;
        constexpr int KEY_HOME      = 0xff50;
        constexpr int KEY_LEFT      = 0xff51;
        constexpr int KEY_UP        = 0xff52;
        constexpr int KEY_RIGHT     = 0xff53;
        constexpr int KEY_DOWN      = 0xff54;
        constexpr int KEY_PAGE_UP   = 0xff55;
        constexpr int KEY_PAGE_DOWN = 0xff56;
        constexpr int KEY_END       = 0xff57;
        constexpr int KEY_DELETE    = 0xffff;

        const bool shift = (mods & 1) != 0;
        const bool ctrl  = (mods & 2) != 0 || (mods & 4) != 0;

        auto isKey = [&](char ch) {
            char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            return key == static_cast<int>(ch) || key == static_cast<int>(upper);
        };

        // Escape closes Find bar
        if (key == KEY_ESCAPE && find_open_) {
            find_open_ = false;
            find_matches_.clear();
            active_match_idx_ = -1;
            resetCaretBlink();
            setState([] {});
            return;
        }

        // Find bar active typing keys
        if (find_open_ && !ctrl) {
            if (key == KEY_BACKSPACE || key == 0x08) {
                if (!find_query_.empty()) {
                    find_query_.pop_back();
                    refreshFindMatches(true);
                    setState([] {});
                }
                return;
            }
            if (key == KEY_RETURN || key == 0xff8d) {
                if (!find_matches_.empty()) {
                    jumpToMatch(active_match_idx_ + (shift ? -1 : 1));
                    setState([] {});
                }
                return;
            }
        }

        // Global Ctrl shortcuts
        if (ctrl) {
            if (isKey('t')) { handleMenuAction(GlobalMenuAction::NewTab); return; }
            if (isKey('w')) { handleMenuAction(GlobalMenuAction::CloseTab); return; }
            if (isKey('o')) { handleMenuAction(GlobalMenuAction::OpenFile); return; }
            if (isKey('s')) {
                handleMenuAction(shift ? GlobalMenuAction::SaveFileAs : GlobalMenuAction::SaveFile);
                return;
            }
            if (isKey('q')) { handleMenuAction(GlobalMenuAction::QuitApp); return; }
            if (isKey('f')) { handleMenuAction(GlobalMenuAction::Find); return; }
            if (isKey('a')) { handleMenuAction(GlobalMenuAction::SelectAll); return; }
            if (isKey('c')) { handleMenuAction(GlobalMenuAction::Copy); return; }
            if (isKey('x')) { handleMenuAction(GlobalMenuAction::Cut); return; }
            if (isKey('v')) { handleMenuAction(GlobalMenuAction::Paste); return; }
            if (isKey('d')) { handleMenuAction(GlobalMenuAction::DuplicateLine); return; }
            if (isKey('z')) {
                handleMenuAction(shift ? GlobalMenuAction::Redo : GlobalMenuAction::Undo);
                return;
            }
            if (isKey('y')) { handleMenuAction(GlobalMenuAction::Redo); return; }
            if (key == '+' || key == '=' || key == 0xffab) { handleMenuAction(GlobalMenuAction::ZoomIn); return; }
            if (key == '-' || key == '_' || key == 0xffad) { handleMenuAction(GlobalMenuAction::ZoomOut); return; }
            if (key == '0' || key == 0xffb0) { handleMenuAction(GlobalMenuAction::ZoomReset); return; }
            if (key == KEY_TAB && tabs_.size() > 1) {
                int n = static_cast<int>(tabs_.size());
                active_tab_ = (active_tab_ + (shift ? n - 1 : 1)) % n;
                resetCaretBlink();
                refreshFindMatches(false);
                setState([] {});
                return;
            }
        }

        auto doc = activeDoc();
        if (!doc) return;

        bool handled = true;
        if (key == KEY_LEFT) {
            doc->moveLeft(shift, ctrl);
        } else if (key == KEY_RIGHT) {
            doc->moveRight(shift, ctrl);
        } else if (key == KEY_UP) {
            doc->moveUp(shift);
        } else if (key == KEY_DOWN) {
            doc->moveDown(shift);
        } else if (key == KEY_HOME) {
            doc->moveHome(shift, ctrl);
        } else if (key == KEY_END) {
            doc->moveEnd(shift, ctrl);
        } else if (key == KEY_PAGE_UP) {
            doc->movePage(-std::max(1, static_cast<int>(viewport_h_ / (font_size_ * 1.62f)) - 2), shift);
        } else if (key == KEY_PAGE_DOWN) {
            doc->movePage(std::max(1, static_cast<int>(viewport_h_ / (font_size_ * 1.62f)) - 2), shift);
        } else if (key == KEY_BACKSPACE || key == 0x08 || key == 0x7f) {
            doc->backspace(ctrl);
            refreshFindMatches(false);
        } else if (key == KEY_DELETE || key == 0xff9f) {
            doc->deleteForward(ctrl);
            refreshFindMatches(false);
        } else if (key == KEY_RETURN || key == 0xff8d) {
            doc->insertNewline();
            refreshFindMatches(false);
        } else if (key == KEY_TAB || key == 0xfe20) { // 0xfe20 = ISO_Left_Tab (Shift+Tab)
            doc->insertTab(shift || key == 0xfe20);
            refreshFindMatches(false);
        } else {
            handled = false;
        }

        if (handled) {
            resetCaretBlink();
            scrollCursorIntoView();
            setState([] {});
        }
    }

    void initState() override {
        State::initState();

        const auto* w = static_cast<const TextEditorApp*>(widget());
        if (w && !w->initial_files.empty()) {
            for (const auto& path : w->initial_files) {
                auto doc = std::make_shared<Document>();
                if (doc->loadFromFile(path)) {
                    tabs_.push_back(std::move(doc));
                }
            }
        }
        if (tabs_.empty()) {
            tabs_.push_back(std::make_shared<Document>("untitled.cpp", makeStarterSample(), Language::Cpp));
        }

        last_blink_ = std::chrono::steady_clock::now();

        if (App::instance()) {
            auto& win = App::instance()->window();
            Size sz = win.getSize();
            if (sz.width > 0.0f) win_w_ = static_cast<int>(sz.width);
            resize_slot_ = win.onResize().connect([this](int width, int) {
                if (!mounted()) return;
                if (width > 0 && width != win_w_) {
                    setState([this, width]() { win_w_ = width; });
                }
            });
        }

        if (Platform::instance()) {
            text_input_slot_ = Platform::instance()->onTextInput().connect([this](std::string_view txt) {
                if (!mounted()) return;
                handleTextInput(txt);
            });
            key_down_slot_ = Platform::instance()->onKeyDown().connect([this](int key, int mods) {
                if (!mounted()) return;
                handleKeyDown(key, mods);
            });
        }

        locale_slot_ = I18n::onLocaleChanged().connect([this](const Locale&) {
            if (mounted()) {
                setState([] {});
            }
        });

        global_menu_.start(buildMenuState());

        frame_cb_ = SchedulerBinding::instance().addFrameCallback([this]() {
            if (!mounted()) return;

            for (auto act : global_menu_.take_pending_actions()) {
                handleMenuAction(act);
            }

            // Drain native OS file dialog results on UI thread
            {
                std::vector<std::string> open_paths;
                bool do_open = false;
                std::optional<std::pair<std::shared_ptr<Document>, std::string>> save_res;
                bool do_save = false;
                {
                    std::lock_guard<std::mutex> lk(dialog_mu_);
                    if (has_pending_open_) {
                        open_paths.swap(pending_open_paths_);
                        has_pending_open_ = false;
                        do_open = true;
                    }
                    if (has_pending_save_) {
                        save_res = std::move(pending_save_result_);
                        pending_save_result_.reset();
                        has_pending_save_ = false;
                        do_save = true;
                    }
                }
                if (do_open) {
                    dialog_open_ = false;
                    for (const auto& p : open_paths) {
                        openFileAtPath(p);
                    }
                }
                if (do_save) {
                    dialog_open_ = false;
                    if (save_res.has_value() && save_res->first && !save_res->second.empty()) {
                        if (save_res->first->saveAs(save_res->second)) {
                            showNotice(i18n::tr("Saved"));
                        } else {
                            showNotice(i18n::tr("Save failed"));
                        }
                        setState([] {});
                    }
                }
            }

            const auto now = std::chrono::steady_clock::now();
            if (!status_notice_.empty() && now >= notice_until_) {
                setState([this]() { status_notice_.clear(); });
            }

            if (!dialog_open_ && !find_open_ && (now - last_blink_) >= std::chrono::milliseconds(540)) {
                last_blink_ = now;
                setState([this]() { caret_visible_ = !caret_visible_; });
            }
        });
    }

    void dispose() override {
        global_menu_.stop();
        if (locale_slot_ != 0) {
            I18n::onLocaleChanged().disconnect(locale_slot_);
            locale_slot_ = 0;
        }
        if (frame_cb_ != 0) {
            SchedulerBinding::instance().removeFrameCallback(frame_cb_);
            frame_cb_ = 0;
        }
        if (resize_slot_ != 0 && App::instance()) {
            App::instance()->window().onResize().disconnect(resize_slot_);
            resize_slot_ = 0;
        }
        if (Platform::instance()) {
            if (text_input_slot_ != 0) {
                Platform::instance()->onTextInput().disconnect(text_input_slot_);
                text_input_slot_ = 0;
            }
            if (key_down_slot_ != 0) {
                Platform::instance()->onKeyDown().disconnect(key_down_slot_);
                key_down_slot_ = 0;
            }
        }
        State::dispose();
    }

    // ── Pill Tab Bar (strictly bounded so Sovereign CSD buttons NEVER shift) ──
    WidgetPtr buildTabBar(const ThemeData& theme) {
        const bool is_dark = theme.is_dark;
        const bool rtl = i18n::is_rtl();
        const int total_tabs = static_cast<int>(tabs_.size());

        // Sovereign CSD uses: 16px left spacer + ~98px right window controls (3x22px + 2x6px + 20px margins).
        // Reserve 36px for the '+' button and 26px breathing room so CSD buttons are mathematically locked.
        const float max_track_w = std::max(120.0f, static_cast<float>(win_w_) - 178.0f);
        constexpr float kMinTabW  = 86.0f;
        constexpr float kMaxTabW  = 180.0f;
        constexpr float kTabGap   = 2.0f;
        constexpr float kTrackPad = 4.0f;

        // Determine whether all tabs fit inside max_track_w at >= kMinTabW, or if we need a sliding window
        const float needed_min_w = kTrackPad + static_cast<float>(total_tabs) * kMinTabW
                                 + static_cast<float>(std::max(0, total_tabs - 1)) * kTabGap;
        const bool overflowed = (total_tabs > 1) && (needed_min_w > max_track_w);

        int visible_count = total_tabs;
        float avail_for_tabs = max_track_w - kTrackPad;
        if (overflowed) {
            constexpr float kNavBtnsW = 44.0f; // '<' (20px) + '>' (20px) + gaps
            avail_for_tabs = std::max(kMinTabW, max_track_w - kTrackPad - kNavBtnsW);
            visible_count = std::max(1, static_cast<int>(std::floor((avail_for_tabs + kTabGap) / (kMinTabW + kTabGap))));
            visible_count = std::min(visible_count, total_tabs);
        }

        // Clamp sliding window so active_tab_ is always visible
        int max_offset = std::max(0, total_tabs - visible_count);
        tab_scroll_offset_ = std::clamp(tab_scroll_offset_, 0, max_offset);
        if (active_tab_ < tab_scroll_offset_) {
            tab_scroll_offset_ = active_tab_;
        } else if (active_tab_ >= tab_scroll_offset_ + visible_count) {
            tab_scroll_offset_ = active_tab_ - visible_count + 1;
        }
        tab_scroll_offset_ = std::clamp(tab_scroll_offset_, 0, max_offset);

        const float gaps_w = static_cast<float>(std::max(0, visible_count - 1)) * kTabGap;
        const float tab_w  = std::clamp((avail_for_tabs - gaps_w) / static_cast<float>(std::max(1, visible_count)),
                                        56.0f, kMaxTabW);

        std::vector<WidgetPtr> track_children;
        track_children.reserve(static_cast<size_t>(visible_count + 2));

        // Left '<' chevron when overflowed
        if (overflowed) {
            const bool can_left = rtl ? (tab_scroll_offset_ < max_offset) : (tab_scroll_offset_ > 0);
            GestureDetectorProps left_gp;
            left_gp.hit_test_behavior = HitTestBehavior::Opaque;
            left_gp.cursor_type = can_left ? SystemCursor::Pointer : SystemCursor::Default;
            left_gp.on_tap = [this, rtl, max_offset]() {
                if (rtl) {
                    if (tab_scroll_offset_ < max_offset) {
                        tab_scroll_offset_++;
                        setState([] {});
                    }
                } else {
                    if (tab_scroll_offset_ > 0) {
                        tab_scroll_offset_--;
                        setState([] {});
                    }
                }
            };
            left_gp.child = container({
                .align = Alignment::Center,
                .width = 20_px,
                .height = 24_px,
                .child = makeChevronGlyph(
                    can_left ? (is_dark ? 0xFFCFD6E0 : 0xFF525866)
                             : (is_dark ? 0x44FFFFFF : 0x33000000),
                    false, 10.0f),
            });
            track_children.push_back(std::make_shared<GestureDetector>(left_gp));
        }

        std::vector<WidgetPtr> tab_widgets;
        tab_widgets.reserve(static_cast<size_t>(visible_count));

        for (int idx = tab_scroll_offset_; idx < tab_scroll_offset_ + visible_count; ++idx) {
            const bool is_active = (idx == active_tab_);
            const auto& doc = *tabs_[static_cast<size_t>(idx)];

            std::string label = doc.displayName();
            if (doc.isModified()) label += " •";

            const Color pill_bg = is_active
                ? (is_dark ? theme.control_plate : 0xFFFFFFFF)
                : Colors::Transparent;
            const Color pill_border = is_active
                ? (is_dark ? 0x24FFFFFF : 0x16000000)
                : Colors::Transparent;
            const Color text_col = is_active ? theme.text : theme.disabled_text;

            // Single-line ellipsized label widget (never wraps or overflows outside its pill)
            auto title_widget = std::make_shared<Text>(
                label,
                TextStyle{
                    .color = text_col,
                    .font_size = 12.5f,
                    .font_weight = is_active ? FontWeight::SemiBold : FontWeight::Medium,
                });
            title_widget->max_lines = 1;
            title_widget->overflow  = TextOverflow::Ellipsis;
            title_widget->soft_wrap = false;
            title_widget->text_align = TextAlign::Center;

            // Close '×' button on active tab (left side, matching screenshot)
            WidgetPtr left_slot;
            float label_box_w = std::max(16.0f, tab_w - 16.0f);
            if (is_active) {
                label_box_w = std::max(16.0f, tab_w - 34.0f);
                GestureDetectorProps close_gp;
                close_gp.hit_test_behavior = HitTestBehavior::Opaque;
                close_gp.cursor_type = SystemCursor::Pointer;
                close_gp.on_tap = [this, idx]() { closeTab(idx); };
                close_gp.child = container({
                    .align = Alignment::Center,
                    .width = 20_px,
                    .height = 20_px,
                    .margin = rtl
                        ? StyleInsets::only(0_px, 4_px, 0_px, 2_px)
                        : StyleInsets::only(0_px, 2_px, 0_px, 4_px),
                    .child = makeCloseGlyph(is_dark ? 0xFFAEB6C2 : 0xFF6E737D, 9.5f),
                });
                left_slot = std::make_shared<GestureDetector>(close_gp);
            } else {
                left_slot = container({.width = 8_px, .height = 1_px});
            }

            auto pill_content = row({
                .align_items = Align::Center,
                .width = 100_pct,
                .height = 100_pct,
                .children = maybeMirror({
                    left_slot,
                    container({
                        .clip_content = true,
                        .align = Alignment::Center,
                        .width = StyleValue::point(label_box_w),
                        .height = 22_px,
                        .child = title_widget,
                    }),
                }, rtl),
            });

            GestureDetectorProps tab_gp;
            tab_gp.hit_test_behavior = HitTestBehavior::Opaque;
            tab_gp.cursor_type = SystemCursor::Pointer;
            tab_gp.on_tap = [this, idx]() {
                if (idx != active_tab_) {
                    active_tab_ = idx;
                    resetCaretBlink();
                    refreshFindMatches(false);
                    setState([] {});
                }
            };
            tab_gp.child = container({
                .color = pill_bg,
                .border_radius = BorderRadius::circular(13.0f),
                .border = is_active ? std::optional<Border>(Border(pill_border, 1.0f)) : std::nullopt,
                .clip_content = true,
                .width = StyleValue::point(tab_w),
                .height = 26_px,
                .child = pill_content,
            });

            tab_widgets.push_back(std::make_shared<GestureDetector>(tab_gp));
        }

        if (rtl) std::reverse(tab_widgets.begin(), tab_widgets.end());
        for (auto& tw : tab_widgets) {
            track_children.push_back(std::move(tw));
        }

        // Right '>' chevron when overflowed
        if (overflowed) {
            const bool can_right = rtl ? (tab_scroll_offset_ > 0) : (tab_scroll_offset_ < max_offset);
            GestureDetectorProps right_gp;
            right_gp.hit_test_behavior = HitTestBehavior::Opaque;
            right_gp.cursor_type = can_right ? SystemCursor::Pointer : SystemCursor::Default;
            right_gp.on_tap = [this, rtl, max_offset]() {
                if (rtl) {
                    if (tab_scroll_offset_ > 0) {
                        tab_scroll_offset_--;
                        setState([] {});
                    }
                } else {
                    if (tab_scroll_offset_ < max_offset) {
                        tab_scroll_offset_++;
                        setState([] {});
                    }
                }
            };
            right_gp.child = container({
                .align = Alignment::Center,
                .width = 20_px,
                .height = 24_px,
                .child = makeChevronGlyph(
                    can_right ? (is_dark ? 0xFFCFD6E0 : 0xFF525866)
                              : (is_dark ? 0x44FFFFFF : 0x33000000),
                    true, 10.0f),
            });
            track_children.push_back(std::make_shared<GestureDetector>(right_gp));
        }

        // Outer capsule track
        auto tab_track = container({
            .color = is_dark ? 0x16FFFFFF : 0x0C000000,
            .border_radius = BorderRadius::circular(15.0f),
            .clip_content = true,
            .height = 30_px,
            .max_width = StyleValue::point(max_track_w),
            .padding = StyleInsets::all(2_px),
            .child = row({
                .align_items = Align::Center,
                .gap = kTabGap,
                .height = 100_pct,
                .children = std::move(track_children),
            }),
        });

        // '+' new-tab button immediately to the right of the pill track
        GestureDetectorProps plus_gp;
        plus_gp.hit_test_behavior = HitTestBehavior::Opaque;
        plus_gp.cursor_type = SystemCursor::Pointer;
        plus_gp.on_tap = [this]() { createNewTab(); };
        plus_gp.child = container({
            .border_radius = BorderRadius::circular(13.0f),
            .align = Alignment::Center,
            .width = 28_px,
            .height = 28_px,
            .margin = rtl
                ? StyleInsets::only(0_px, 8_px, 0_px, 0_px)
                : StyleInsets::only(0_px, 0_px, 0_px, 8_px),
            .child = makePlusGlyph(is_dark ? 0xFFAEB6C2 : 0xFF6E737D, 13.0f),
        });

        return row({
            .align_items = Align::Center,
            .height = 100_pct,
            .children = maybeMirror({
                tab_track,
                std::make_shared<GestureDetector>(plus_gp),
            }, rtl),
        });
    }

    // ── Inline Find Bar (Ctrl+F) ──
    WidgetPtr buildFindBar(const ThemeData& theme) {
        const bool is_dark = theme.is_dark;
        const bool rtl = i18n::is_rtl();
        const TextDirection dir = i18n::text_direction();
        std::string match_label = find_query_.empty()
            ? i18n::tr("Type to search...")
            : (find_matches_.empty()
                ? i18n::tr("No matches")
                : (std::to_string(active_match_idx_ + 1) + " / " + std::to_string(find_matches_.size())));

        auto makeActionPill = [&](std::string lbl, std::function<void()> cb) -> WidgetPtr {
            GestureDetectorProps gp;
            gp.hit_test_behavior = HitTestBehavior::Opaque;
            gp.cursor_type = SystemCursor::Pointer;
            gp.on_tap = std::move(cb);
            gp.child = container({
                .color = is_dark ? 0x1AFFFFFF : 0x0F000000,
                .border_radius = BorderRadius::circular(6.0f),
                .padding = StyleInsets::symmetric(3_px, 8_px),
                .child = makeDirText(lbl, {
                    .color = theme.text,
                    .font_size = 11.5f,
                    .font_weight = FontWeight::Medium,
                }, dir),
            });
            return std::make_shared<GestureDetector>(gp);
        };

        return container({
            .color = is_dark ? theme.second_background : 0xFFF7F7F9,
            .border = Border(theme.separator, 1.0f),
            .width = 100_pct,
            .height = 36_px,
            .padding = StyleInsets::symmetric(0_px, 14_px),
            .child = row({
                .justify_content = Justify::SpaceBetween,
                .align_items = Align::Center,
                .width = 100_pct,
                .height = 100_pct,
                .children = maybeMirror({
                    row({
                        .align_items = Align::Center,
                        .gap = 10.0f,
                        .children = maybeMirror({
                            makeDirText(i18n::tr("Find:"), {
                                .color = theme.disabled_text,
                                .font_size = 12.0f,
                                .font_weight = FontWeight::SemiBold,
                            }, dir),
                            container({
                                .color = is_dark ? 0xFF1C1C1E : 0xFFFFFFFF,
                                .border_radius = BorderRadius::circular(7.0f),
                                .border = Border(theme.accent, 1.0f),
                                .align = rtl ? Alignment::CenterRight : Alignment::CenterLeft,
                                .width = 240_px,
                                .height = 24_px,
                                .padding = StyleInsets::symmetric(0_px, 8_px),
                                .child = text(find_query_.empty() ? " " : find_query_, {
                                    .color = theme.text,
                                    .font_size = 12.5f,
                                }),
                            }),
                            makeDirText(match_label, {
                                .color = theme.disabled_text,
                                .font_size = 11.5f,
                            }, dir),
                        }, rtl),
                    }),
                    row({
                        .align_items = Align::Center,
                        .gap = 6.0f,
                        .children = maybeMirror({
                            makeActionPill(i18n::tr("Prev"), [this]() {
                                if (!find_matches_.empty()) {
                                    jumpToMatch(active_match_idx_ - 1);
                                    setState([] {});
                                }
                            }),
                            makeActionPill(i18n::tr("Next"), [this]() {
                                if (!find_matches_.empty()) {
                                    jumpToMatch(active_match_idx_ + 1);
                                    setState([] {});
                                }
                            }),
                            makeActionPill(i18n::tr("Done"), [this]() {
                                find_open_ = false;
                                find_matches_.clear();
                                active_match_idx_ = -1;
                                resetCaretBlink();
                                setState([] {});
                            }),
                        }, rtl),
                    }),
                }, rtl),
            }),
        });
    }

    // ── Bottom Status Bar (matches screenshot: "Ln 1, Col 1" | "Spaces: 4  C++  LF  UTF-8") ──
    WidgetPtr buildStatusBar(const ThemeData& theme) {
        auto doc = activeDoc();
        const bool rtl = i18n::is_rtl();
        const size_t ln  = doc ? (doc->cursor().line + 1) : 1;
        const size_t col = doc ? (doc->cursor().col + 1) : 1;
        const size_t sel = doc ? doc->selectedCharCount() : 0;

        const TextDirection dir = i18n::text_direction();
        std::string left_text = i18n::tr("Ln {line}, Col {col}", {
            {"line", std::to_string(ln)},
            {"col", std::to_string(col)},
        });
        if (sel > 0) {
            left_text += "  " + i18n::tr("({count} selected)", {{"count", std::to_string(sel)}});
        }

        const Color muted = theme.disabled_text;

        auto makeStatusItem = [&](std::string label, std::function<void()> on_click = nullptr) -> WidgetPtr {
            WidgetPtr txt = makeDirText(std::move(label), {
                .color = muted,
                .font_size = 11.5f,
                .font_weight = FontWeight::Medium,
            }, dir);
            if (!on_click) return txt;
            GestureDetectorProps gp;
            gp.hit_test_behavior = HitTestBehavior::Opaque;
            gp.cursor_type = SystemCursor::Pointer;
            gp.on_tap = std::move(on_click);
            gp.child = container({
                .padding = StyleInsets::symmetric(2_px, 4_px),
                .child = txt,
            });
            return std::make_shared<GestureDetector>(gp);
        };

        std::vector<WidgetPtr> left_items;
        left_items.push_back(makeStatusItem(left_text));
        if (!status_notice_.empty()) {
            left_items.push_back(makeDirText("•  " + status_notice_, {
                .color = theme.accent,
                .font_size = 11.5f,
                .font_weight = FontWeight::SemiBold,
            }, dir));
        }

        const std::string lang_label = (!doc || doc->language() == Language::PlainText)
            ? i18n::tr("Plain Text")
            : std::string(languageDisplayName(doc->language()));

        std::vector<WidgetPtr> right_items = {
            makeStatusItem(doc ? doc->indentLabel() : i18n::tr("Spaces: {count}", {{"count", "4"}}), [this]() {
                if (auto d = activeDoc()) {
                    d->cycleIndentMode();
                    setState([] {});
                }
            }),
            makeStatusItem(lang_label, [this]() {
                if (auto d = activeDoc()) {
                    d->setLanguage(nextLanguage(d->language()));
                    setState([] {});
                }
            }),
            makeStatusItem((doc && doc->useCrlf()) ? "CRLF" : "LF", [this]() {
                if (auto d = activeDoc()) {
                    d->setUseCrlf(!d->useCrlf());
                    setState([] {});
                }
            }),
            makeStatusItem("UTF-8"),
        };

        return column({
            .width = 100_pct,
            .children = {
                container({
                    .color = theme.separator,
                    .width = 100_pct,
                    .height = 1_px,
                }),
                container({
                    .width = 100_pct,
                    .height = 28_px,
                    .padding = StyleInsets::symmetric(0_px, 14_px),
                    .child = row({
                        .justify_content = Justify::SpaceBetween,
                        .align_items = Align::Center,
                        .width = 100_pct,
                        .height = 100_pct,
                        .children = maybeMirror({
                            row({
                                .align_items = Align::Center,
                                .gap = 10.0f,
                                .children = maybeMirror(std::move(left_items), rtl),
                            }),
                            row({
                                .align_items = Align::Center,
                                .gap = 14.0f,
                                .children = maybeMirror(std::move(right_items), rtl),
                            }),
                        }, rtl),
                    }),
                }),
            },
        });
    }

    WidgetPtr build(BuildContext&) override {
        return themeBuilder([this](BuildContext&, const ThemeData& theme) -> WidgetPtr {
            global_menu_.sync_state(buildMenuState());

            if (App::instance()) {
                Size live = App::instance()->window().getSize();
                if (live.width > 0.0f) win_w_ = static_cast<int>(live.width);
            }

            auto doc = activeDoc();
            std::string win_title = doc ? doc->displayName() : i18n::tr("Text Editor");

            std::vector<WidgetPtr> body_children;
            if (find_open_) {
                body_children.push_back(buildFindBar(theme));
            }

            body_children.push_back(expanded(std::make_shared<CodeCanvasWidget>(CodeCanvasProps{
                .document = doc,
                .theme = theme,
                .font_size = font_size_,
                .show_line_numbers = show_line_numbers_,
                .caret_visible = caret_visible_ && !find_open_,
                .find_query = find_query_,
                .find_matches = find_matches_,
                .active_match_index = active_match_idx_,
                .on_changed = [this]() {
                    resetCaretBlink();
                    setState([] {});
                },
                .on_viewport_height = [this](float h) {
                    if (h > 40.0f) viewport_h_ = h;
                },
            })));

            body_children.push_back(buildStatusBar(theme));

            auto body = column({
                .width = 100_pct,
                .height = 100_pct,
                .children = std::move(body_children),
            });

            return windowFrame(WindowFrameProps{
                .content = body,
                .titlebar_title_widget = buildTabBar(theme),
                .title = win_title,
                .border_radius = theme.window_radius,
                .border_color = theme.separator,
                .border_width = 1.0f,
                .background_color = theme.is_dark ? theme.background : 0xFFFFFFFF,
                .titlebar_style = TitleBarStyle::Sovereign,
                .enable_resize = true,
            });
        });
    }
};

std::unique_ptr<State> TextEditorApp::createState() {
    return std::make_unique<TextEditorAppState>();
}

} // namespace vtext

