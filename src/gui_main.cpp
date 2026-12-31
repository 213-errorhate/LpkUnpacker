#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include "lpk_unpacker.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <uxtheme.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uxtheme.lib")

namespace fs = std::filesystem;

namespace {

constexpr wchar_t kWindowClassName[] = L"LpkUnpackerGUIWindow";
constexpr wchar_t kWindowTitle[] = L"Live2DViewerEX Resource Tool";

constexpr UINT_PTR kIdLpkEdit = 1001;
constexpr UINT_PTR kIdConfigEdit = 1002;
constexpr UINT_PTR kIdOutputEdit = 1003;
constexpr UINT_PTR kIdBrowseLpk = 1004;
constexpr UINT_PTR kIdBrowseConfig = 1005;
constexpr UINT_PTR kIdBrowseOutput = 1006;
constexpr UINT_PTR kIdExtract = 1007;
constexpr UINT_PTR kIdOpenOutput = 1008;
constexpr UINT_PTR kIdProgress = 1009;
constexpr UINT_PTR kIdLog = 1010;
constexpr UINT_PTR kIdStatus = 1011;
constexpr UINT_PTR kIdTitle = 1012;
constexpr UINT_PTR kIdSubtitle = 1013;
constexpr UINT_PTR kIdSpineInputEdit = 1014;
constexpr UINT_PTR kIdSpineOutputEdit = 1015;
constexpr UINT_PTR kIdBrowseSpineInput = 1016;
constexpr UINT_PTR kIdBrowseSpineOutput = 1017;
constexpr UINT_PTR kIdStandardizeButton = 1018;
constexpr UINT_PTR kIdOpenStandardOutput = 1019;
constexpr UINT_PTR kIdLpkLabel = 1021;
constexpr UINT_PTR kIdConfigLabel = 1022;
constexpr UINT_PTR kIdOutputLabel = 1023;
constexpr UINT_PTR kIdSpineInputLabel = 1024;
constexpr UINT_PTR kIdSpineOutputLabel = 1025;
constexpr UINT_PTR kIdTabExtract = 1026;
constexpr UINT_PTR kIdTabStandardize = 1027;
constexpr UINT_PTR kIdLive2dInputEdit = 1028;
constexpr UINT_PTR kIdLive2dOutputEdit = 1029;
constexpr UINT_PTR kIdBrowseLive2dInput = 1030;
constexpr UINT_PTR kIdBrowseLive2dOutput = 1031;
constexpr UINT_PTR kIdLive2dStandardizeButton = 1032;
constexpr UINT_PTR kIdOpenLive2dOutput = 1033;
constexpr UINT_PTR kIdLive2dInputLabel = 1034;
constexpr UINT_PTR kIdLive2dOutputLabel = 1035;
constexpr UINT_PTR kIdTabLive2d = 1036;

constexpr UINT kMsgExtractFinished = WM_APP + 1;
constexpr UINT kMsgExtractFailed = WM_APP + 2;

constexpr int kTabLeft = 24;
constexpr int kTabTop = 96;
constexpr int kTabWidth = 176;
constexpr int kTabHeight = 46;
constexpr int kPageLeft = 232;

HINSTANCE g_instance = nullptr;
HFONT g_font_ui = nullptr;
HFONT g_font_title = nullptr;
HFONT g_font_subtitle = nullptr;
HBRUSH g_brush_background = nullptr;

std::wstring utf8_to_wide(const std::string& value) {
    if (value.empty()) {
        return {};
    }
    int size = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0);
    UINT code_page = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (size <= 0) {
        // std::filesystem::path::string() and some runtime exceptions use the
        // active Windows code page. Fall back to it so paths containing local
        // characters do not hide the original error message.
        code_page = CP_ACP;
        flags = 0;
        size = MultiByteToWideChar(
            code_page, flags, value.data(), static_cast<int>(value.size()),
            nullptr, 0);
    }
    if (size <= 0) {
        return L"<unable to decode error message>";
    }
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(code_page, flags, value.data(),
                        static_cast<int>(value.size()), result.data(), size);
    return result;
}

std::wstring get_control_text(HWND parent, UINT_PTR control_id) {
    const HWND control = GetDlgItem(parent, static_cast<int>(control_id));
    if (control == nullptr) {
        return {};
    }
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(length), L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    return text;
}

void append_log(HWND parent, const std::wstring& message) {
    const HWND log = GetDlgItem(parent, static_cast<int>(kIdLog));
    if (log == nullptr) {
        return;
    }

    SYSTEMTIME time;
    GetLocalTime(&time);
    wchar_t header[64]{};
    swprintf_s(header, L"[%02d:%02d:%02d] ",
               static_cast<int>(time.wHour),
               static_cast<int>(time.wMinute),
               static_cast<int>(time.wSecond));

    const std::wstring line = header + message + L"\r\n";
    const int end = GetWindowTextLengthW(log);
    SendMessageW(log, EM_SETSEL, end, end);
    SendMessageW(log, EM_REPLACESEL, FALSE,
                 reinterpret_cast<LPARAM>(line.c_str()));
    SendMessageW(log, WM_VSCROLL, SB_BOTTOM, 0);
}

void set_status(HWND parent, const std::wstring& text) {
    SetDlgItemTextW(parent, static_cast<int>(kIdStatus), text.c_str());
}

void set_operation_buttons_enabled(HWND parent, bool enabled) {
    EnableWindow(GetDlgItem(parent, static_cast<int>(kIdExtract)), enabled);
    EnableWindow(GetDlgItem(parent, static_cast<int>(kIdStandardizeButton)),
                 enabled);
    EnableWindow(GetDlgItem(parent, static_cast<int>(kIdLive2dStandardizeButton)),
                 enabled);
}

void show_page(HWND parent, int page) {
    static const std::vector<UINT_PTR> extract_controls = {
        kIdLpkLabel, kIdConfigLabel, kIdOutputLabel,
        kIdLpkEdit, kIdConfigEdit, kIdOutputEdit,
        kIdBrowseLpk, kIdBrowseConfig, kIdBrowseOutput,
        kIdExtract, kIdOpenOutput};
    static const std::vector<UINT_PTR> standardize_controls = {
        kIdSpineInputLabel, kIdSpineOutputLabel,
        kIdSpineInputEdit, kIdSpineOutputEdit,
        kIdBrowseSpineInput, kIdBrowseSpineOutput,
        kIdStandardizeButton, kIdOpenStandardOutput};
    static const std::vector<UINT_PTR> live2d_controls = {
        kIdLive2dInputLabel, kIdLive2dOutputLabel,
        kIdLive2dInputEdit, kIdLive2dOutputEdit,
        kIdBrowseLive2dInput, kIdBrowseLive2dOutput,
        kIdLive2dStandardizeButton, kIdOpenLive2dOutput};

    for (UINT_PTR id : extract_controls) {
        ShowWindow(GetDlgItem(parent, static_cast<int>(id)),
                   page == 0 ? SW_SHOW : SW_HIDE);
    }
    for (UINT_PTR id : standardize_controls) {
        ShowWindow(GetDlgItem(parent, static_cast<int>(id)),
                   page == 1 ? SW_SHOW : SW_HIDE);
    }
    for (UINT_PTR id : live2d_controls) {
        ShowWindow(GetDlgItem(parent, static_cast<int>(id)),
                   page == 2 ? SW_SHOW : SW_HIDE);
    }

    SendMessageW(GetDlgItem(parent, static_cast<int>(kIdTabExtract)),
                 BM_SETCHECK, page == 0 ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(GetDlgItem(parent, static_cast<int>(kIdTabStandardize)),
                 BM_SETCHECK, page == 1 ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(GetDlgItem(parent, static_cast<int>(kIdTabLive2d)),
                 BM_SETCHECK, page == 2 ? BST_CHECKED : BST_UNCHECKED, 0);
}

void try_find_config(HWND parent, const std::wstring& lpk_path) {
    const fs::path candidate =
        fs::path(lpk_path).parent_path() / L"config.json";
    if (fs::exists(candidate)) {
        SetDlgItemTextW(parent, static_cast<int>(kIdConfigEdit),
                        candidate.c_str());
    }
}

void browse_lpk(HWND parent) {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = parent;
    dialog.lpstrFilter = L"LPK Files (*.lpk)\0*.lpk\0All Files (*.*)\0*.*\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;

    if (GetOpenFileNameW(&dialog)) {
        SetDlgItemTextW(parent, static_cast<int>(kIdLpkEdit), file);
        try_find_config(parent, file);
    }
}

void browse_config(HWND parent) {
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = parent;
    dialog.lpstrFilter = L"JSON Files (*.json)\0*.json\0All Files (*.*)\0*.*\0";
    dialog.lpstrFile = file;
    dialog.nMaxFile = MAX_PATH;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;

    if (GetOpenFileNameW(&dialog)) {
        SetDlgItemTextW(parent, static_cast<int>(kIdConfigEdit), file);
    }
}

std::wstring browse_folder(HWND parent, const std::wstring& title) {
    BROWSEINFOW info{};
    info.hwndOwner = parent;
    info.lpszTitle = title.c_str();
    info.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

    LPITEMIDLIST pidl = SHBrowseForFolderW(&info);
    if (pidl == nullptr) {
        return {};
    }

    wchar_t path[MAX_PATH]{};
    const bool ok = SHGetPathFromIDListW(pidl, path);
    CoTaskMemFree(pidl);
    return ok ? std::wstring(path) : std::wstring{};
}

void open_output_folder(HWND parent) {
    const std::wstring output = get_control_text(parent, kIdOutputEdit);
    if (output.empty()) {
        MessageBoxW(parent, L"Please choose an output directory first.",
                    kWindowTitle, MB_ICONINFORMATION);
        return;
    }
    ShellExecuteW(nullptr, L"open", output.c_str(), nullptr, nullptr,
                  SW_SHOWNORMAL);
}

void open_standard_output(HWND parent) {
    const std::wstring output = get_control_text(parent, kIdSpineOutputEdit);
    if (output.empty()) {
        MessageBoxW(parent, L"Please choose a standardized output directory "
                            L"first.",
                    kWindowTitle, MB_ICONINFORMATION);
        return;
    }
    if (!fs::exists(fs::path(output))) {
        MessageBoxW(parent, L"The standardized output directory does not "
                            L"exist yet.",
                    kWindowTitle, MB_ICONINFORMATION);
        return;
    }
    ShellExecuteW(nullptr, L"open", output.c_str(), nullptr, nullptr,
                  SW_SHOWNORMAL);
}

void open_live2d_output(HWND parent) {
    const std::wstring output = get_control_text(parent, kIdLive2dOutputEdit);
    if (output.empty()) {
        MessageBoxW(parent, L"Please choose a standardized Live2D output "
                            L"directory first.",
                    kWindowTitle, MB_ICONINFORMATION);
        return;
    }
    if (!fs::exists(fs::path(output))) {
        MessageBoxW(parent, L"The standardized Live2D output directory does "
                            L"not exist yet.",
                    kWindowTitle, MB_ICONINFORMATION);
        return;
    }
    ShellExecuteW(nullptr, L"open", output.c_str(), nullptr, nullptr,
                  SW_SHOWNORMAL);
}

struct ExtractionContext {
    HWND window;
    std::wstring lpk_path;
    std::wstring config_path;
    std::wstring output_dir;
};

void start_extraction(HWND parent) {
    const std::wstring lpk = get_control_text(parent, kIdLpkEdit);
    const std::wstring config = get_control_text(parent, kIdConfigEdit);
    std::wstring output = get_control_text(parent, kIdOutputEdit);

    if (lpk.empty()) {
        MessageBoxW(parent, L"Please select an LPK file.", kWindowTitle,
                    MB_ICONWARNING);
        return;
    }
    const fs::path lpk_path(lpk);
    if (!fs::exists(lpk_path)) {
        MessageBoxW(parent, L"The selected LPK file does not exist.",
                    kWindowTitle, MB_ICONWARNING);
        return;
    }
    if (output.empty()) {
        output = (fs::current_path() / L"output").wstring();
        SetDlgItemTextW(parent, static_cast<int>(kIdOutputEdit),
                        output.c_str());
    }

    const HWND progress =
        GetDlgItem(parent, static_cast<int>(kIdProgress));
    set_operation_buttons_enabled(parent, FALSE);
    SendMessageW(progress, PBM_SETRANGE32, 0, 100);
    SendMessageW(progress, PBM_SETPOS, 50, 0);
    set_status(parent, L"Extracting...");
    append_log(parent, L"Starting extraction");

    auto context = std::make_unique<ExtractionContext>(
        ExtractionContext{parent, lpk, config, output});
    std::thread([context = std::move(context)]() mutable {
        lpk::UnpackOptions options;
        options.config_path = fs::path(context->config_path);
        options.verbose = false;
        options.allow_manual_fileid = false;

        std::wstring message;
        int result = 0;
        try {
            result = lpk::unpack(fs::path(context->lpk_path),
                                 fs::path(context->output_dir), options);
            message =
                L"Extraction completed successfully.\nOutput: " +
                context->output_dir;
        } catch (const std::exception& error) {
            result = 1;
            message = utf8_to_wide(error.what());
        }

        auto* payload = new std::wstring(message);
        PostMessageW(context->window,
                     result == 0 ? kMsgExtractFinished : kMsgExtractFailed,
                     static_cast<WPARAM>(result),
                     reinterpret_cast<LPARAM>(payload));
    }).detach();
}

struct StandardizeContext {
    HWND window;
    std::wstring input_dir;
    std::wstring standard_dir;
};

void start_standardize(HWND parent) {
    std::wstring input = get_control_text(parent, kIdSpineInputEdit);
    std::wstring output = get_control_text(parent, kIdSpineOutputEdit);
    if (input.empty()) {
        input = (fs::current_path() / L"output").wstring();
        SetDlgItemTextW(parent, static_cast<int>(kIdSpineInputEdit),
                        input.c_str());
    }

    const fs::path input_dir(input);
    if (!fs::exists(input_dir)) {
        MessageBoxW(parent, L"The selected extracted model directory does "
                            L"not exist.",
                    kWindowTitle, MB_ICONWARNING);
        return;
    }

    fs::path standard_dir = output.empty()
                                ? fs::path(input_dir.native() + L"_spine")
                                : fs::path(output);
    SetDlgItemTextW(parent, static_cast<int>(kIdSpineOutputEdit),
                    standard_dir.c_str());

    const HWND progress =
        GetDlgItem(parent, static_cast<int>(kIdProgress));
    set_operation_buttons_enabled(parent, FALSE);
    SendMessageW(progress, PBM_SETRANGE32, 0, 100);
    SendMessageW(progress, PBM_SETPOS, 50, 0);
    set_status(parent, L"Standardizing Spine...");
    append_log(parent, L"Starting Spine standardization");

    auto context = std::make_unique<StandardizeContext>(
        StandardizeContext{parent, input, standard_dir.wstring()});
    std::thread([context = std::move(context)]() mutable {
        lpk::SpineStandardizeOptions options;
        options.verbose = false;

        std::wstring message;
        int count = 0;
        try {
            count = lpk::standardize_spine(fs::path(context->input_dir),
                                           fs::path(context->standard_dir),
                                           options);
            message =
                L"Standardized " + std::to_wstring(count) +
                L" Spine model(s) to " + context->standard_dir;
        } catch (const std::exception& error) {
            count = -1;
            message = utf8_to_wide(error.what());
        }

        auto* payload = new std::wstring(message);
        PostMessageW(context->window,
                     count >= 0 ? kMsgExtractFinished : kMsgExtractFailed,
                     static_cast<WPARAM>(count),
                     reinterpret_cast<LPARAM>(payload));
    }).detach();
}

struct Live2DContext {
    HWND window;
    std::wstring input_dir;
    std::wstring standard_dir;
};

void start_live2d_standardize(HWND parent) {
    std::wstring input = get_control_text(parent, kIdLive2dInputEdit);
    std::wstring output = get_control_text(parent, kIdLive2dOutputEdit);
    if (input.empty()) {
        input = (fs::current_path() / L"output").wstring();
        SetDlgItemTextW(parent, static_cast<int>(kIdLive2dInputEdit),
                        input.c_str());
    }

    const fs::path input_dir(input);
    if (!fs::exists(input_dir)) {
        MessageBoxW(parent, L"The selected extracted model directory does "
                            L"not exist.",
                    kWindowTitle, MB_ICONWARNING);
        return;
    }

    fs::path standard_dir = output.empty()
                                ? fs::path(input_dir.native() + L"_live2d")
                                : fs::path(output);
    SetDlgItemTextW(parent, static_cast<int>(kIdLive2dOutputEdit),
                    standard_dir.c_str());

    const HWND progress =
        GetDlgItem(parent, static_cast<int>(kIdProgress));
    set_operation_buttons_enabled(parent, FALSE);
    SendMessageW(progress, PBM_SETRANGE32, 0, 100);
    SendMessageW(progress, PBM_SETPOS, 50, 0);
    set_status(parent, L"Standardizing Live2D...");
    append_log(parent, L"Starting Live2D standardization");

    auto context = std::make_unique<Live2DContext>(
        Live2DContext{parent, input, standard_dir.wstring()});
    std::thread([context = std::move(context)]() mutable {
        lpk::Live2DStandardizeOptions options;
        options.verbose = false;

        std::wstring message;
        int count = 0;
        try {
            count = lpk::standardize_live2d(fs::path(context->input_dir),
                                            fs::path(context->standard_dir),
                                            options);
            message =
                L"Standardized " + std::to_wstring(count) +
                L" Live2D model(s) to " + context->standard_dir;
        } catch (const std::exception& error) {
            count = -1;
            message = utf8_to_wide(error.what());
        }

        auto* payload = new std::wstring(message);
        PostMessageW(context->window,
                     count >= 0 ? kMsgExtractFinished : kMsgExtractFailed,
                     static_cast<WPARAM>(count),
                     reinterpret_cast<LPARAM>(payload));
    }).detach();
}

HWND create_label(HWND parent, UINT_PTR id, const wchar_t* text, int x,
                  int y, int width, int height) {
    return CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE, x, y,
                           width, height, parent,
                           reinterpret_cast<HMENU>(id), g_instance, nullptr);
}

HWND create_edit(HWND parent, UINT_PTR id, int x, int y, int width,
                 int height) {
    return CreateWindowExW(
        WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                                             ES_AUTOHSCROLL,
        x, y, width, height, parent,
        reinterpret_cast<HMENU>(id), g_instance, nullptr);
}

HWND create_button(HWND parent, UINT_PTR id, const wchar_t* text, int x,
                   int y, int width, int height) {
    return CreateWindowExW(0, L"BUTTON", text,
                           WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                           x, y, width, height, parent,
                           reinterpret_cast<HMENU>(id), g_instance, nullptr);
}

HWND create_tab_button(HWND parent, UINT_PTR id, const wchar_t* text, int x,
                       int y, bool first) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                  BS_AUTORADIOBUTTON | BS_PUSHLIKE;
    if (first) {
        style |= WS_GROUP;
    }
    return CreateWindowExW(
        0, L"BUTTON", text, style, x, y, kTabWidth, kTabHeight, parent,
        reinterpret_cast<HMENU>(id), g_instance, nullptr);
}

bool create_tab_buttons(HWND parent) {
    const HWND extract =
        create_tab_button(parent, kIdTabExtract, L"Extract LPK", kTabLeft,
                          kTabTop, true);
    const HWND standardize =
        create_tab_button(parent, kIdTabStandardize, L"Spine Standardize",
                          kTabLeft, kTabTop + kTabHeight + 8, false);
    const HWND live2d =
        create_tab_button(parent, kIdTabLive2d, L"Live2D Standardize",
                          kTabLeft, kTabTop + (kTabHeight + 8) * 2, false);
    return extract != nullptr && standardize != nullptr &&
           live2d != nullptr;
}

bool create_ui(HWND parent) {
    create_label(parent, kIdTitle, L"Live2DViewerEX Resource Tool", 32, 24,
                 460, 38);
    create_label(parent, kIdSubtitle,
                 L"Unpack LPK files and standardize Live2DViewerEX Spine and "
                 L"Live2D models.",
                 32, 62, 900, 24);

    if (!create_tab_buttons(parent)) {
        return false;
    }

    create_label(parent, kIdLpkLabel, L"LPK File:", kPageLeft, 104, 200, 22);
    create_edit(parent, kIdLpkEdit, kPageLeft, 128, 520, 30);
    create_button(parent, kIdBrowseLpk, L"Browse", kPageLeft + 528, 127, 170,
                  34);

    create_label(parent, kIdConfigLabel, L"Config File:", kPageLeft, 170, 200,
                 22);
    create_edit(parent, kIdConfigEdit, kPageLeft, 194, 520, 30);
    create_button(parent, kIdBrowseConfig, L"Browse", kPageLeft + 528, 193,
                  170, 34);

    create_label(parent, kIdOutputLabel, L"Output Directory:", kPageLeft, 236,
                 220, 22);
    create_edit(parent, kIdOutputEdit, kPageLeft, 260, 520, 30);
    create_button(parent, kIdBrowseOutput, L"Browse", kPageLeft + 528, 259,
                  170, 34);

    create_label(parent, kIdSpineInputLabel, L"Extracted Model Directory:",
                 kPageLeft, 104, 240, 22);
    create_edit(parent, kIdSpineInputEdit, kPageLeft, 128, 520, 30);
    create_button(parent, kIdBrowseSpineInput, L"Browse", kPageLeft + 528, 127,
                  170, 34);

    create_label(parent, kIdSpineOutputLabel,
                 L"Standardized Output Directory:", kPageLeft, 170, 260, 22);
    create_edit(parent, kIdSpineOutputEdit, kPageLeft, 194, 520, 30);
    create_button(parent, kIdBrowseSpineOutput, L"Browse", kPageLeft + 528,
                  193, 170, 34);

    create_button(parent, kIdStandardizeButton, L"Standardize Spine",
                  kPageLeft, 260, 170, 38);
    create_button(parent, kIdOpenStandardOutput,
                  L"Open Standardized Output", kPageLeft + 180, 260, 220, 38);

    create_label(parent, kIdLive2dInputLabel, L"Extracted Model Directory:",
                 kPageLeft, 104, 240, 22);
    create_edit(parent, kIdLive2dInputEdit, kPageLeft, 128, 520, 30);
    create_button(parent, kIdBrowseLive2dInput, L"Browse", kPageLeft + 528,
                  127, 170, 34);

    create_label(parent, kIdLive2dOutputLabel,
                 L"Standardized Output Directory:", kPageLeft, 170, 260, 22);
    create_edit(parent, kIdLive2dOutputEdit, kPageLeft, 194, 520, 30);
    create_button(parent, kIdBrowseLive2dOutput, L"Browse", kPageLeft + 528,
                  193, 170, 34);

    create_button(parent, kIdLive2dStandardizeButton,
                  L"Standardize Live2D", kPageLeft, 260, 170, 38);
    create_button(parent, kIdOpenLive2dOutput,
                  L"Open Standardized Output", kPageLeft + 180, 260, 220, 38);

    const HWND progress =
        CreateWindowExW(0, L"msctls_progress32", L"",
                        WS_CHILD | WS_VISIBLE | PBS_SMOOTH, kPageLeft, 320,
                        700, 24, parent,
                        reinterpret_cast<HMENU>(kIdProgress), g_instance,
                        nullptr);

    create_button(parent, kIdExtract, L"Extract", kPageLeft, 360, 150, 38);
    create_button(parent, kIdOpenOutput, L"Open Output Folder",
                  kPageLeft + 160, 360, 190, 38);
    create_label(parent, kIdStatus, L"Ready", kPageLeft + 360, 370, 190, 22);

    create_label(parent, 0, L"Log:", kPageLeft, 418, 120, 24);
    const HWND log =
        CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
                            ES_AUTOVSCROLL | ES_READONLY,
                        kPageLeft, 444, 700, 150, parent,
                        reinterpret_cast<HMENU>(kIdLog), g_instance, nullptr);

    if (progress == nullptr || log == nullptr) {
        return false;
    }

    const auto apply_font = [](HWND hwnd) {
        EnumChildWindows(hwnd, [](HWND child, LPARAM) -> BOOL {
            SendMessageW(child, WM_SETFONT,
                         reinterpret_cast<WPARAM>(g_font_ui), TRUE);
            return TRUE;
        }, 0);
    };
    apply_font(parent);

    SendMessageW(GetDlgItem(parent, static_cast<int>(kIdStatus)),
                 WM_SETFONT, reinterpret_cast<WPARAM>(g_font_ui), TRUE);
    SendMessageW(GetDlgItem(parent, static_cast<int>(kIdTitle)),
                 WM_SETFONT, reinterpret_cast<WPARAM>(g_font_title), TRUE);
    SendMessageW(GetDlgItem(parent, static_cast<int>(kIdSubtitle)),
                 WM_SETFONT, reinterpret_cast<WPARAM>(g_font_subtitle), TRUE);

    show_page(parent, 0);
    return true;
}

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam,
                             LPARAM lparam) {
    switch (message) {
        case WM_CREATE:
            if (!create_ui(hwnd)) {
                return -1;
            }
            DragAcceptFiles(hwnd, TRUE);
            return 0;

        case WM_COMMAND: {
            const UINT_PTR id = LOWORD(wparam);
            if (HIWORD(wparam) == BN_CLICKED) {
                switch (id) {
                    case kIdTabExtract:
                        show_page(hwnd, 0);
                        return 0;
                    case kIdTabStandardize:
                        show_page(hwnd, 1);
                        return 0;
                    case kIdTabLive2d:
                        show_page(hwnd, 2);
                        return 0;
                    case kIdBrowseLpk:
                        browse_lpk(hwnd);
                        return 0;
                    case kIdBrowseConfig:
                        browse_config(hwnd);
                        return 0;
                    case kIdBrowseOutput:
                        {
                            const std::wstring folder =
                                browse_folder(hwnd,
                                              L"Select output directory");
                            if (!folder.empty()) {
                                SetDlgItemTextW(
                                    hwnd, static_cast<int>(kIdOutputEdit),
                                    folder.c_str());
                            }
                        }
                        return 0;
                    case kIdBrowseSpineInput:
                        {
                            const std::wstring folder =
                                browse_folder(hwnd,
                                              L"Select extracted model directory");
                            if (!folder.empty()) {
                                SetDlgItemTextW(
                                    hwnd,
                                    static_cast<int>(kIdSpineInputEdit),
                                    folder.c_str());
                            }
                        }
                        return 0;
                    case kIdBrowseSpineOutput:
                        {
                            const std::wstring folder =
                                browse_folder(
                                    hwnd,
                                    L"Select standardized output directory");
                            if (!folder.empty()) {
                                SetDlgItemTextW(
                                    hwnd,
                                    static_cast<int>(kIdSpineOutputEdit),
                                    folder.c_str());
                            }
                        }
                        return 0;
                    case kIdBrowseLive2dInput:
                        {
                            const std::wstring folder =
                                browse_folder(hwnd,
                                              L"Select extracted Live2D model directory");
                            if (!folder.empty()) {
                                SetDlgItemTextW(
                                    hwnd,
                                    static_cast<int>(kIdLive2dInputEdit),
                                    folder.c_str());
                            }
                        }
                        return 0;
                    case kIdBrowseLive2dOutput:
                        {
                            const std::wstring folder =
                                browse_folder(
                                    hwnd,
                                    L"Select standardized Live2D output directory");
                            if (!folder.empty()) {
                                SetDlgItemTextW(
                                    hwnd,
                                    static_cast<int>(kIdLive2dOutputEdit),
                                    folder.c_str());
                            }
                        }
                        return 0;
                    case kIdExtract:
                        start_extraction(hwnd);
                        return 0;
                    case kIdStandardizeButton:
                        start_standardize(hwnd);
                        return 0;
                    case kIdLive2dStandardizeButton:
                        start_live2d_standardize(hwnd);
                        return 0;
                    case kIdOpenOutput:
                        open_output_folder(hwnd);
                        return 0;
                    case kIdOpenStandardOutput:
                        open_standard_output(hwnd);
                        return 0;
                    case kIdOpenLive2dOutput:
                        open_live2d_output(hwnd);
                        return 0;
                    default:
                        break;
                }
            }
            break;
        }

        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wparam);
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                const UINT length = DragQueryFileW(drop, i, nullptr, 0);
                std::wstring path(length, L'\0');
                DragQueryFileW(drop, i, path.data(), length + 1);

                const fs::path file(path);
                std::wstring extension = file.extension().wstring();
                std::transform(extension.begin(), extension.end(),
                               extension.begin(), towlower);
                if (extension == L".lpk") {
                    SetDlgItemTextW(hwnd, static_cast<int>(kIdLpkEdit),
                                    path.c_str());
                    try_find_config(hwnd, path);
                    show_page(hwnd, 0);
                } else if (file.filename() == L"config.json") {
                    SetDlgItemTextW(hwnd, static_cast<int>(kIdConfigEdit),
                                    path.c_str());
                    show_page(hwnd, 0);
                } else if (fs::is_directory(file)) {
                    SetDlgItemTextW(hwnd,
                                    static_cast<int>(kIdSpineInputEdit),
                                    path.c_str());
                    SetDlgItemTextW(hwnd,
                                    static_cast<int>(kIdLive2dInputEdit),
                                    path.c_str());
                    bool has_moc = false;
                    for (const auto& entry : fs::directory_iterator(file)) {
                        const std::wstring extension =
                            entry.path().extension().wstring();
                        std::wstring lower = extension;
                        std::transform(lower.begin(), lower.end(),
                                       lower.begin(), towlower);
                        if (lower == L".moc3") {
                            has_moc = true;
                            break;
                        }
                    }
                    show_page(hwnd, has_moc ? 2 : 1);
                }
            }
            DragFinish(drop);
            return 0;
        }

        case WM_ERASEBKGND: {
            HDC dc = reinterpret_cast<HDC>(wparam);
            RECT rect{};
            GetClientRect(hwnd, &rect);
            FillRect(dc, &rect, g_brush_background);

            HBRUSH accent =
                CreateSolidBrush(RGB(0, 120, 212));
            RECT bar{0, 0, rect.right, 4};
            FillRect(dc, &bar, accent);
            DeleteObject(accent);
            return 1;
        }

        case WM_CTLCOLORSTATIC: {
            HDC dc = reinterpret_cast<HDC>(wparam);
            SetTextColor(dc, RGB(28, 36, 47));
            SetBkMode(dc, TRANSPARENT);
            return reinterpret_cast<LRESULT>(g_brush_background);
        }

        case kMsgExtractFinished: {
            auto* message = reinterpret_cast<std::wstring*>(lparam);
            append_log(hwnd, *message);
            set_status(hwnd, L"Finished");
            SendMessageW(GetDlgItem(hwnd, static_cast<int>(kIdProgress)),
                         PBM_SETPOS, 100, 0);
            set_operation_buttons_enabled(hwnd, TRUE);
            delete message;
            return 0;
        }

        case kMsgExtractFailed: {
            auto* message = reinterpret_cast<std::wstring*>(lparam);
            append_log(hwnd, L"Operation failed: " + *message);
            set_status(hwnd, L"Failed");
            SendMessageW(GetDlgItem(hwnd, static_cast<int>(kIdProgress)),
                         PBM_SETPOS, 0, 0);
            set_operation_buttons_enabled(hwnd, TRUE);
            MessageBoxW(hwnd, message->c_str(), kWindowTitle, MB_ICONERROR);
            delete message;
            return 0;
        }

        case WM_DESTROY:
            if (g_font_ui != nullptr) {
                DeleteObject(g_font_ui);
            }
            if (g_font_title != nullptr) {
                DeleteObject(g_font_title);
            }
            if (g_font_subtitle != nullptr) {
                DeleteObject(g_font_subtitle);
            }
            if (g_brush_background != nullptr) {
                DeleteObject(g_brush_background);
            }
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show_command) {
    g_instance = instance;

    INITCOMMONCONTROLSEX common_controls{};
    common_controls.dwSize = sizeof(common_controls);
    common_controls.dwICC = ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS;
    InitCommonControls();
    (void)InitCommonControlsEx(&common_controls);

    g_brush_background = CreateSolidBrush(RGB(247, 249, 252));
    g_font_ui = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH, L"Segoe UI");
    g_font_title =
        CreateFontW(-26, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                    DEFAULT_PITCH, L"Segoe UI");
    g_font_subtitle =
        CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                    DEFAULT_PITCH, L"Segoe UI");

    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.style = CS_HREDRAW | CS_VREDRAW;
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hbrBackground = g_brush_background;
    window_class.lpszClassName = kWindowClassName;

    if (RegisterClassExW(&window_class) == 0) {
        return 1;
    }

    RECT rect{0, 0, 1010, 640};
    AdjustWindowRectEx(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0);

    HWND window =
        CreateWindowExW(0, kWindowClassName, kWindowTitle, WS_OVERLAPPEDWINDOW,
                        CW_USEDEFAULT, CW_USEDEFAULT,
                        rect.right - rect.left, rect.bottom - rect.top,
                        nullptr, nullptr, instance, nullptr);
    if (window == nullptr) {
        return 1;
    }

    SetDlgItemTextW(
        window, static_cast<int>(kIdOutputEdit),
        (fs::current_path() / L"output").wstring().c_str());

    ShowWindow(window, show_command);
    UpdateWindow(window);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    return static_cast<int>(message.wParam);
}
