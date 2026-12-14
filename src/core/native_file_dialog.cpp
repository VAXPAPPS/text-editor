/// @file native_file_dialog.cpp
/// @brief Asynchronous native OS Open/Save file dialogs via org.freedesktop.portal.FileChooser
///        (libdbus-1) with automatic zenity / kdialog fallback.

#include "core/native_file_dialog.hpp"
#include "core/i18n.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>
#include <unistd.h>

#ifdef VTEXT_HAS_DBUS
#include <dbus/dbus.h>
#endif

namespace vtext {

namespace {

std::atomic<uint64_t> g_token_seq{1};

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::string uriToLocalPath(const std::string& uri) {
    std::string raw = uri;
    constexpr const char* kPrefix = "file://";
    if (raw.rfind(kPrefix, 0) == 0) {
        raw = raw.substr(std::strlen(kPrefix));
    }
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size()) {
            int hi = hexVal(raw[i + 1]);
            int lo = hexVal(raw[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::string shellSingleQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out.push_back(c);
    }
    out.push_back('\'');
    return out;
}

#ifdef VTEXT_HAS_DBUS

void appendDictString(DBusMessageIter* dict, const char* key, const char* value) {
    DBusMessageIter entry, var;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, &value);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(dict, &entry);
}

void appendDictBool(DBusMessageIter* dict, const char* key, dbus_bool_t value) {
    DBusMessageIter entry, var;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &value);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(dict, &entry);
}

void appendDictByteArrayPath(DBusMessageIter* dict, const char* key, const std::string& path) {
    if (path.empty()) return;
    DBusMessageIter entry, var, arr;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "ay", &var);
    dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "y", &arr);
    const unsigned char* bytes = reinterpret_cast<const unsigned char*>(path.c_str());
    // XDG Desktop Portal expects null-terminated byte array for paths
    int len = static_cast<int>(path.size()) + 1;
    dbus_message_iter_append_fixed_array(&arr, DBUS_TYPE_BYTE, &bytes, len);
    dbus_message_iter_close_container(&var, &arr);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(dict, &entry);
}

void appendFilterSpec(DBusMessageIter* filters_arr, const char* label,
                      const std::vector<const char*>& globs) {
    DBusMessageIter fstruct, pat_arr;
    dbus_message_iter_open_container(filters_arr, DBUS_TYPE_STRUCT, nullptr, &fstruct);
    dbus_message_iter_append_basic(&fstruct, DBUS_TYPE_STRING, &label);
    dbus_message_iter_open_container(&fstruct, DBUS_TYPE_ARRAY, "(us)", &pat_arr);
    const dbus_uint32_t glob_type = 0; // 0 = glob pattern
    for (const char* pat : globs) {
        DBusMessageIter pstruct;
        dbus_message_iter_open_container(&pat_arr, DBUS_TYPE_STRUCT, nullptr, &pstruct);
        dbus_message_iter_append_basic(&pstruct, DBUS_TYPE_UINT32, &glob_type);
        dbus_message_iter_append_basic(&pstruct, DBUS_TYPE_STRING, &pat);
        dbus_message_iter_close_container(&pat_arr, &pstruct);
    }
    dbus_message_iter_close_container(&fstruct, &pat_arr);
    dbus_message_iter_close_container(filters_arr, &fstruct);
}

void appendTextFilters(DBusMessageIter* dict) {
    DBusMessageIter entry, var, arr;
    const char* key = "filters";
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "a(sa(us))", &var);
    dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "(sa(us))", &arr);

    const std::string all_files_label = i18n::tr("All Files");
    const std::string src_files_label = i18n::tr("Source & Text Files");
    appendFilterSpec(&arr, all_files_label.c_str(), {"*"});
    appendFilterSpec(&arr, src_files_label.c_str(), {
        "*.cpp", "*.hpp", "*.cc", "*.cxx", "*.c", "*.h",
        "*.py", "*.js", "*.ts", "*.jsx", "*.tsx", "*.json",
        "*.rs", "*.sh", "*.md", "*.txt", "*.build", "*.toml", "*.yaml", "*.yml"
    });

    dbus_message_iter_close_container(&var, &arr);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(dict, &entry);
}

bool waitForPortalResponse(DBusConnection* conn, const std::string& req_path,
                           std::vector<std::string>& out_paths) {
    bool got_response = false;
    while (!got_response && dbus_connection_read_write(conn, 250)) {
        while (DBusMessage* sig = dbus_connection_pop_message(conn)) {
            if (dbus_message_is_signal(sig, "org.freedesktop.portal.Request", "Response")) {
                const char* p = dbus_message_get_path(sig);
                if (p && req_path == p) {
                    got_response = true;
                    DBusMessageIter it;
                    if (dbus_message_iter_init(sig, &it) &&
                        dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_UINT32) {
                        dbus_uint32_t code = 1;
                        dbus_message_iter_get_basic(&it, &code);
                        if (code == 0 && dbus_message_iter_next(&it) &&
                            dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
                            DBusMessageIter dict_it;
                            dbus_message_iter_recurse(&it, &dict_it);
                            while (dbus_message_iter_get_arg_type(&dict_it) == DBUS_TYPE_DICT_ENTRY) {
                                DBusMessageIter entry_it;
                                dbus_message_iter_recurse(&dict_it, &entry_it);
                                const char* k = nullptr;
                                if (dbus_message_iter_get_arg_type(&entry_it) == DBUS_TYPE_STRING) {
                                    dbus_message_iter_get_basic(&entry_it, &k);
                                    if (k && std::strcmp(k, "uris") == 0 && dbus_message_iter_next(&entry_it) &&
                                        dbus_message_iter_get_arg_type(&entry_it) == DBUS_TYPE_VARIANT) {
                                        DBusMessageIter var_it;
                                        dbus_message_iter_recurse(&entry_it, &var_it);
                                        if (dbus_message_iter_get_arg_type(&var_it) == DBUS_TYPE_ARRAY) {
                                            DBusMessageIter arr_it;
                                            dbus_message_iter_recurse(&var_it, &arr_it);
                                            while (dbus_message_iter_get_arg_type(&arr_it) == DBUS_TYPE_STRING) {
                                                const char* uri = nullptr;
                                                dbus_message_iter_get_basic(&arr_it, &uri);
                                                if (uri && *uri) {
                                                    out_paths.push_back(uriToLocalPath(uri));
                                                }
                                                dbus_message_iter_next(&arr_it);
                                            }
                                        }
                                    }
                                }
                                dbus_message_iter_next(&dict_it);
                            }
                        }
                    }
                }
            }
            dbus_message_unref(sig);
        }
    }
    return got_response;
}

bool tryXdgPortalDialog(bool is_save, bool allow_multiple,
                        const std::string& default_name,
                        const std::string& initial_dir,
                        std::vector<std::string>& out_paths) {
    DBusError err;
    dbus_error_init(&err);

    DBusConnection* conn = dbus_bus_get_private(DBUS_BUS_SESSION, &err);
    if (!conn || dbus_error_is_set(&err)) {
        if (dbus_error_is_set(&err)) dbus_error_free(&err);
        if (conn) dbus_connection_unref(conn);
        return false;
    }

    const char* unique_name = dbus_bus_get_unique_name(conn);
    if (!unique_name) {
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
        return false;
    }

    std::string sender_sanitized = unique_name;
    if (!sender_sanitized.empty() && sender_sanitized[0] == ':') {
        sender_sanitized.erase(0, 1);
    }
    for (char& c : sender_sanitized) {
        if (c == '.') c = '_';
    }

    const uint64_t seq = g_token_seq.fetch_add(1);
    const std::string token = "vtext_" + std::to_string(static_cast<long>(getpid())) + "_" + std::to_string(seq);
    const std::string expected_path = "/org/freedesktop/portal/desktop/request/" + sender_sanitized + "/" + token;

    const std::string match_rule =
        "type='signal',interface='org.freedesktop.portal.Request',member='Response',path='" + expected_path + "'";
    dbus_bus_add_match(conn, match_rule.c_str(), &err);
    if (dbus_error_is_set(&err)) {
        dbus_error_free(&err);
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
        return false;
    }
    dbus_connection_flush(conn);

    DBusMessage* msg = dbus_message_new_method_call(
        "org.freedesktop.portal.Desktop",
        "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.FileChooser",
        is_save ? "SaveFile" : "OpenFile");
    if (!msg) {
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
        return false;
    }

    const char* parent_window = "";
    const std::string title_str = is_save
        ? i18n::tr("Save File")
        : (allow_multiple ? i18n::tr("Open Files") : i18n::tr("Open File"));
    const char* title = title_str.c_str();

    DBusMessageIter args, opts;
    dbus_message_iter_init_append(msg, &args);
    dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &parent_window);
    dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &title);
    dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &opts);
    appendDictString(&opts, "handle_token", token.c_str());
    if (is_save) {
        if (!default_name.empty()) {
            appendDictString(&opts, "current_name", default_name.c_str());
        }
        if (!initial_dir.empty()) {
            appendDictByteArrayPath(&opts, "current_folder", initial_dir);
        }
    } else {
        appendDictBool(&opts, "multiple", allow_multiple ? TRUE : FALSE);
    }
    appendTextFilters(&opts);
    dbus_message_iter_close_container(&args, &opts);

    DBusMessage* reply = dbus_connection_send_with_reply_and_block(conn, msg, 5000, &err);
    dbus_message_unref(msg);
    if (!reply || dbus_error_is_set(&err)) {
        if (dbus_error_is_set(&err)) dbus_error_free(&err);
        if (reply) dbus_message_unref(reply);
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
        return false;
    }

    std::string actual_req_path = expected_path;
    const char* req_path_c = nullptr;
    if (dbus_message_get_args(reply, nullptr, DBUS_TYPE_OBJECT_PATH, &req_path_c, DBUS_TYPE_INVALID) && req_path_c) {
        actual_req_path = req_path_c;
        if (actual_req_path != expected_path) {
            std::string rule2 =
                "type='signal',interface='org.freedesktop.portal.Request',member='Response',path='" + actual_req_path + "'";
            dbus_bus_add_match(conn, rule2.c_str(), nullptr);
            dbus_connection_flush(conn);
        }
    }
    dbus_message_unref(reply);

    bool ok = waitForPortalResponse(conn, actual_req_path, out_paths);
    dbus_connection_close(conn);
    dbus_connection_unref(conn);
    return ok;
}

#endif // VTEXT_HAS_DBUS

std::vector<std::string> runCommandLines(const std::string& cmd) {
    std::vector<std::string> paths;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return paths;

    char buf[4096];
    std::string line;
    while (std::fgets(buf, sizeof(buf), pipe)) {
        line += buf;
        if (!line.empty() && line.back() == '\n') {
            line.pop_back();
            if (!line.empty()) paths.push_back(line);
            line.clear();
        }
    }
    if (!line.empty()) paths.push_back(line);
    pclose(pipe);
    return paths;
}

std::vector<std::string> runOpenFallback(bool allow_multiple) {
    if (std::system("command -v zenity >/dev/null 2>&1") == 0) {
        std::string title = shellSingleQuote(allow_multiple ? i18n::tr("Open Files") : i18n::tr("Open File"));
        std::string cmd = "zenity --file-selection --title=" + title;
        if (allow_multiple) cmd += " --multiple --separator='\n'";
        cmd += " 2>/dev/null";
        return runCommandLines(cmd);
    }
    if (std::system("command -v kdialog >/dev/null 2>&1") == 0) {
        std::string cmd = allow_multiple
            ? "kdialog --getopenfilename --multiple --separate-output ~ 2>/dev/null"
            : "kdialog --getopenfilename ~ 2>/dev/null";
        return runCommandLines(cmd);
    }
    return {};
}

std::string runSaveFallback(const std::string& default_name, const std::string& initial_dir) {
    std::string hint = default_name;
    if (!initial_dir.empty()) {
        hint = (std::filesystem::path(initial_dir) / (default_name.empty() ? "untitled.txt" : default_name)).string();
    }
    if (std::system("command -v zenity >/dev/null 2>&1") == 0) {
        std::string cmd = "zenity --file-selection --save --confirm-overwrite --title=" +
                          shellSingleQuote(i18n::tr("Save File"));
        if (!hint.empty()) cmd += " --filename=" + shellSingleQuote(hint);
        cmd += " 2>/dev/null";
        auto res = runCommandLines(cmd);
        return res.empty() ? "" : res.front();
    }
    if (std::system("command -v kdialog >/dev/null 2>&1") == 0) {
        std::string cmd = "kdialog --getsavefilename " + shellSingleQuote(hint.empty() ? "~" : hint) + " 2>/dev/null";
        auto res = runCommandLines(cmd);
        return res.empty() ? "" : res.front();
    }
    return {};
}

} // namespace

void openNativeFileDialog(bool allow_multiple,
                          std::function<void(std::vector<std::string>)> on_done) {
    std::thread([allow_multiple, cb = std::move(on_done)]() {
        std::vector<std::string> paths;
        bool handled = false;
#ifdef VTEXT_HAS_DBUS
        handled = tryXdgPortalDialog(false, allow_multiple, "", "", paths);
#endif
        if (!handled) {
            paths = runOpenFallback(allow_multiple);
        }
        if (cb) cb(std::move(paths));
    }).detach();
}

void saveNativeFileDialog(const std::string& default_filename,
                          const std::string& initial_directory,
                          std::function<void(std::string)> on_done) {
    std::thread([default_filename, initial_directory, cb = std::move(on_done)]() {
        std::vector<std::string> paths;
        bool handled = false;
#ifdef VTEXT_HAS_DBUS
        handled = tryXdgPortalDialog(true, false, default_filename, initial_directory, paths);
#endif
        std::string chosen;
        if (handled) {
            if (!paths.empty()) chosen = paths.front();
        } else {
            chosen = runSaveFallback(default_filename, initial_directory);
        }
        if (cb) cb(std::move(chosen));
    }).detach();
}

} // namespace vtext

