#include "lpk_unpacker.h"

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

void print_help() {
    std::cout
        << "Usage:\n"
        << "  LpkUnpacker [options] <target.lpk> <output_dir>\n"
        << "  LpkUnpacker -s <model_dir_or_model.json> [standard_dir]\n"
        << "  LpkUnpacker -l <model_dir_or_model.json> [standard_dir]\n\n"
        << "Options:\n"
        << "  -c, --config <config.json>  Required for Steam workshop STM_1_0 packs.\n"
        << "  -s, --standardize-spine <path>  Standardize Live2DViewerEX Spine output.\n"
        << "  -l, --standardize-live2d <path>  Standardize Live2DViewerEX Live2D output.\n"
        << "  -o, --output <dir>  Standardized output directory (optional).\n"
        << "  -v, --verbosity             Increase output verbosity.\n"
        << "  -h, --help                  Show this help.\n";
}

fs::path standardize_default_output(const fs::path& input, bool live2d) {
    fs::path base = input;
    if (!fs::is_directory(input)) {
        base = input.parent_path() / input.stem();
    }
#ifdef _WIN32
    return fs::path(base.wstring() + (live2d ? L"_live2d" : L"_spine"));
#else
    return fs::path(base.string() + (live2d ? "_live2d" : "_spine"));
#endif
}

#ifdef _WIN32

int native_main(int argc, wchar_t** argv) {
    std::vector<fs::path> positional;
    fs::path config_path;
    fs::path standardize_input;
    fs::path standardize_output;
    bool standardize_mode = false;
    bool live2d_mode = false;
    bool verbose = false;

    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"-h" || arg == L"--help") {
            print_help();
            return 0;
        }
        if (arg == L"-v" || arg == L"--verbosity") {
            verbose = true;
            continue;
        }
        if (arg == L"-c" || arg == L"--config") {
            if (i + 1 >= argc) {
                std::wcerr << L"error: missing value for " << arg << L"\n";
                print_help();
                return 2;
            }
            config_path = argv[++i];
            continue;
        }
        if (arg.rfind(L"--config=", 0) == 0) {
            config_path = arg.substr(9);
            continue;
        }
        if (arg == L"-s" || arg == L"--standardize-spine") {
            if (i + 1 >= argc) {
                std::wcerr << L"error: missing value for " << arg << L"\n";
                print_help();
                return 2;
            }
            standardize_mode = true;
            standardize_input = argv[++i];
            continue;
        }
        if (arg.rfind(L"--standardize-spine=", 0) == 0) {
            standardize_mode = true;
            standardize_input = arg.substr(20);
            continue;
        }
        if (arg == L"-l" || arg == L"--standardize-live2d") {
            if (i + 1 >= argc) {
                std::wcerr << L"error: missing value for " << arg << L"\n";
                print_help();
                return 2;
            }
            standardize_mode = true;
            live2d_mode = true;
            standardize_input = argv[++i];
            continue;
        }
        if (arg.rfind(L"--standardize-live2d=", 0) == 0) {
            standardize_mode = true;
            live2d_mode = true;
            standardize_input = arg.substr(21);
            continue;
        }
        if (arg == L"-o" || arg == L"--output") {
            if (i + 1 >= argc) {
                std::wcerr << L"error: missing value for " << arg << L"\n";
                print_help();
                return 2;
            }
            standardize_output = argv[++i];
            continue;
        }
        if (arg.rfind(L"--output=", 0) == 0) {
            standardize_output = arg.substr(9);
            continue;
        }
        if (!arg.empty() && arg[0] == L'-') {
            std::wcerr << L"error: unknown option: " << arg << L"\n";
            print_help();
            return 2;
        }
        positional.emplace_back(arg);
    }

    if (standardize_mode) {
        if (standardize_input.empty() && !positional.empty()) {
            standardize_input = positional.front();
            positional.erase(positional.begin());
        }
        if (standardize_output.empty() && !positional.empty()) {
            standardize_output = positional.front();
            positional.erase(positional.begin());
        }
        if (standardize_input.empty()) {
            std::wcerr << L"error: standardize mode requires a model directory "
                          L"or modelN.json\n";
            print_help();
            return 2;
        }
        if (standardize_output.empty()) {
            standardize_output =
                standardize_default_output(standardize_input, live2d_mode);
        }
        if (!positional.empty()) {
            std::wcerr << L"error: too many arguments for standardize mode\n";
            print_help();
            return 2;
        }

        try {
            int count = 0;
            if (live2d_mode) {
                lpk::Live2DStandardizeOptions live2d_options;
                live2d_options.verbose = verbose;
                count = lpk::standardize_live2d(
                    standardize_input, standardize_output, live2d_options);
                std::wcout << L"Standardized " << count
                           << L" Live2D model(s) to "
                           << standardize_output.wstring() << L"\n";
            } else {
                lpk::SpineStandardizeOptions spine_options;
                spine_options.verbose = verbose;
                count = lpk::standardize_spine(
                    standardize_input, standardize_output, spine_options);
                std::wcout << L"Standardized " << count
                           << L" Spine model(s) to "
                           << standardize_output.wstring() << L"\n";
            }
            return 0;
        } catch (const std::exception& error) {
            std::cerr << "error: " << error.what() << "\n";
            return 1;
        }
    }

    if (positional.size() != 2) {
        std::cerr << "error: target.lpk and output_dir are required\n";
        print_help();
        return 2;
    }

    lpk::UnpackOptions options;
    options.config_path = config_path;
    options.verbose = verbose;

    try {
        fs::create_directories(positional[1]);
        return lpk::unpack(positional[0], positional[1], options);
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}

#else

int native_main(int argc, char** argv) {
    std::vector<fs::path> positional;
    fs::path config_path;
    fs::path standardize_input;
    fs::path standardize_output;
    bool standardize_mode = false;
    bool live2d_mode = false;
    bool verbose = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_help();
            return 0;
        }
        if (arg == "-v" || arg == "--verbosity") {
            verbose = true;
            continue;
        }
        if (arg == "-c" || arg == "--config") {
            if (i + 1 >= argc) {
                std::cerr << "error: missing value for " << arg << "\n";
                print_help();
                return 2;
            }
            config_path = argv[++i];
            continue;
        }
        if (arg.rfind("--config=", 0) == 0) {
            config_path = arg.substr(9);
            continue;
        }
        if (arg == "-s" || arg == "--standardize-spine") {
            if (i + 1 >= argc) {
                std::cerr << "error: missing value for " << arg << "\n";
                print_help();
                return 2;
            }
            standardize_mode = true;
            standardize_input = argv[++i];
            continue;
        }
        if (arg.rfind("--standardize-spine=", 0) == 0) {
            standardize_mode = true;
            standardize_input = arg.substr(20);
            continue;
        }
        if (arg == "-l" || arg == "--standardize-live2d") {
            if (i + 1 >= argc) {
                std::cerr << "error: missing value for " << arg << "\n";
                print_help();
                return 2;
            }
            standardize_mode = true;
            live2d_mode = true;
            standardize_input = argv[++i];
            continue;
        }
        if (arg.rfind("--standardize-live2d=", 0) == 0) {
            standardize_mode = true;
            live2d_mode = true;
            standardize_input = arg.substr(21);
            continue;
        }
        if (arg == "-o" || arg == "--output") {
            if (i + 1 >= argc) {
                std::cerr << "error: missing value for " << arg << "\n";
                print_help();
                return 2;
            }
            standardize_output = argv[++i];
            continue;
        }
        if (arg.rfind("--output=", 0) == 0) {
            standardize_output = arg.substr(9);
            continue;
        }
        if (!arg.empty() && arg[0] == '-') {
            std::cerr << "error: unknown option: " << arg << "\n";
            print_help();
            return 2;
        }
        positional.emplace_back(arg);
    }

    if (standardize_mode) {
        if (standardize_input.empty() && !positional.empty()) {
            standardize_input = positional.front();
            positional.erase(positional.begin());
        }
        if (standardize_output.empty() && !positional.empty()) {
            standardize_output = positional.front();
            positional.erase(positional.begin());
        }
        if (standardize_input.empty()) {
            std::cerr << "error: standardize mode requires a model directory "
                         "or modelN.json\n";
            print_help();
            return 2;
        }
        if (standardize_output.empty()) {
            standardize_output =
                standardize_default_output(standardize_input, live2d_mode);
        }
        if (!positional.empty()) {
            std::cerr << "error: too many arguments for standardize mode\n";
            print_help();
            return 2;
        }

        try {
            int count = 0;
            if (live2d_mode) {
                lpk::Live2DStandardizeOptions live2d_options;
                live2d_options.verbose = verbose;
                count = lpk::standardize_live2d(
                    standardize_input, standardize_output, live2d_options);
                std::cout << "Standardized " << count
                          << " Live2D model(s) to "
                          << standardize_output.string() << "\n";
            } else {
                lpk::SpineStandardizeOptions spine_options;
                spine_options.verbose = verbose;
                count = lpk::standardize_spine(
                    standardize_input, standardize_output, spine_options);
                std::cout << "Standardized " << count
                          << " Spine model(s) to "
                          << standardize_output.string() << "\n";
            }
            return 0;
        } catch (const std::exception& error) {
            std::cerr << "error: " << error.what() << "\n";
            return 1;
        }
    }

    if (positional.size() != 2) {
        std::cerr << "error: target.lpk and output_dir are required\n";
        print_help();
        return 2;
    }

    lpk::UnpackOptions options;
    options.config_path = config_path;
    options.verbose = verbose;

    try {
        fs::create_directories(positional[1]);
        return lpk::unpack(positional[0], positional[1], options);
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << "\n";
        return 1;
    }
}

#endif

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    return native_main(argc, argv);
}
#else
int main(int argc, char** argv) {
    return native_main(argc, argv);
}
#endif
