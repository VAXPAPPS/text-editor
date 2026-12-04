#pragma once
/// @file native_file_dialog.hpp
/// @brief Asynchronous native OS Open/Save file dialogs via XDG Desktop Portal (D-Bus)
///        with automatic zenity / kdialog fallback.

#include <functional>
#include <string>
#include <vector>

namespace vtext {

/// Opens the native OS Open File dialog on a background thread and invokes `on_done`
/// with selected local file paths (empty if canceled).
/// NOTE: `on_done` runs on a worker thread; callers must marshal results to the UI thread.
void openNativeFileDialog(bool allow_multiple,
                          std::function<void(std::vector<std::string>)> on_done);

/// Opens the native OS Save File dialog on a background thread and invokes `on_done`
/// with the chosen local file path (empty string if canceled).
/// NOTE: `on_done` runs on a worker thread; callers must marshal results to the UI thread.
void saveNativeFileDialog(const std::string& default_filename,
                          const std::string& initial_directory,
                          std::function<void(std::string)> on_done);

} // namespace vtext

