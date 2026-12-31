#include "lpk_unpacker.h"
#include "md5.h"

#include "../third_party/miniz/miniz.h"
#include "../third_party/nlohmann/json.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace lpk {
namespace {

using ordered_json = nlohmann::ordered_json;
namespace fs = std::filesystem;

class LpkError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

std::string json_to_string(const ordered_json& value) {
    if (value.is_string()) {
        return value.get<std::string>();
    }
    if (value.is_number_integer()) {
        return std::to_string(value.get<long long>());
    }
    if (value.is_number_unsigned()) {
        return std::to_string(value.get<unsigned long long>());
    }
    if (value.is_boolean()) {
        return value.get<bool>() ? "true" : "false";
    }
    if (value.is_null()) {
        return {};
    }
    return value.dump();
}

std::string get_string(const ordered_json& object,
                       const std::string& key,
                       const std::string& fallback = {}) {
    const auto it = object.find(key);
    if (it == object.end()) {
        return fallback;
    }
    return json_to_string(*it);
}

std::vector<std::uint8_t> read_file_bytes(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw LpkError("Unable to open file: " + path.u8string());
    }
    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    input.seekg(0, std::ios::beg);

    std::vector<std::uint8_t> bytes;
    if (size > 0) {
        bytes.resize(static_cast<std::size_t>(size));
        input.read(reinterpret_cast<char*>(bytes.data()), size);
        if (!input) {
            throw LpkError("Failed to read file: " + path.u8string());
        }
    }
    return bytes;
}

void write_binary(const fs::path& path, const std::vector<std::uint8_t>& data) {
    if (!path.parent_path().empty()) {
        fs::create_directories(path.parent_path());
    }
    std::ofstream output(path, std::ios::binary);
    if (!output) {
        throw LpkError("Unable to write file: " + path.u8string());
    }
    if (!data.empty()) {
        output.write(reinterpret_cast<const char*>(data.data()),
                     static_cast<std::streamsize>(data.size()));
    }
    if (!output) {
        throw LpkError("Failed to write file: " + path.u8string());
    }
}

#ifdef _WIN32
std::filesystem::path path_from_utf8(std::string_view value) {
    if (value.empty()) {
        return {};
    }

    const int wide_size = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
        static_cast<int>(value.size()), nullptr, 0);
    if (wide_size <= 0) {
        throw LpkError("Invalid UTF-8 in resource path");
    }

    std::wstring wide(static_cast<std::size_t>(wide_size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                        static_cast<int>(value.size()), wide.data(), wide_size);
    return fs::path(wide);
}
#else
std::filesystem::path path_from_utf8(std::string_view value) {
    return fs::path(std::string(value));
}
#endif

std::string sanitize_segment(std::string_view segment) {
    std::string out;
    out.reserve(segment.size());
    for (char ch : segment) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 32 || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '|' || c == '?' || c == '*') {
            continue;
        }
        out.push_back(ch);
    }

    if (out == "." || out == "..") {
        out = "unnamed";
    }
    if (out.empty()) {
        out = "unnamed";
    }
    if (out.size() > 240) {
        std::size_t end = 240;
        while (end && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80) {
            --end;
        }
        out.resize(end);
    }
    return out;
}

fs::path safe_join_path(const fs::path& base, std::string_view relative) {
    std::string normalized(relative);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');

    fs::path result = base;
    std::istringstream stream(normalized);
    std::string part;
    while (std::getline(stream, part, '/')) {
        part = sanitize_segment(part);
        if (part.empty()) {
            continue;
        }
        result /= path_from_utf8(part);
    }
    return result;
}

std::optional<std::vector<std::uint8_t>> read_zip_entry(
    mz_zip_archive& archive, const std::string& name) {
    const mz_uint index =
        mz_zip_reader_locate_file(&archive, name.c_str(), nullptr, 0);
    if (index == MZ_UINT32_MAX) {
        return std::nullopt;
    }

    std::size_t size = 0;
    void* raw = mz_zip_reader_extract_to_heap(&archive, index, &size, 0);
    if (raw == nullptr && size != 0) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> bytes;
    if (raw != nullptr) {
        const auto* first = static_cast<const std::uint8_t*>(raw);
        bytes.assign(first, first + size);
        MZ_FREE(raw);
    }
    return bytes;
}

ordered_json parse_json_bytes(const std::vector<std::uint8_t>& bytes) {
    std::string text(bytes.begin(), bytes.end());
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    return ordered_json::parse(text);
}

bool ends_with(const std::string& value, const std::string& suffix) {
    return value.size() >= suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string ascii_lower(std::string value) {
    for (char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

std::vector<std::string> split(const std::string& value, char delimiter) {
    std::vector<std::string> parts;
    std::string current;
    for (char ch : value) {
        if (ch == delimiter) {
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    parts.push_back(current);
    return parts;
}

void replace_all(std::string& text, const std::string& from,
                 const std::string& to) {
    if (from.empty()) {
        return;
    }
    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

std::vector<char32_t> utf8_codepoints(std::string_view text, bool* ok = nullptr) {
    std::vector<char32_t> result;
    bool valid = true;
    const auto* data = reinterpret_cast<const unsigned char*>(text.data());
    std::size_t i = 0;

    while (i < text.size()) {
        const unsigned char first = data[i];
        char32_t cp = 0;
        std::size_t length = 0;

        if (first < 0x80) {
            cp = first;
            length = 1;
        } else if ((first & 0xE0) == 0xC0) {
            cp = first & 0x1F;
            length = 2;
        } else if ((first & 0xF0) == 0xE0) {
            cp = first & 0x0F;
            length = 3;
        } else if ((first & 0xF8) == 0xF0) {
            cp = first & 0x07;
            length = 4;
        } else {
            valid = false;
            result.push_back(first);
            ++i;
            continue;
        }

        if (i + length > text.size()) {
            valid = false;
            result.push_back(first);
            ++i;
            continue;
        }

        for (std::size_t j = 1; j < length; ++j) {
            if ((data[i + j] & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            cp = (cp << 6) | (data[i + j] & 0x3F);
        }

        if (!valid) {
            result.push_back(first);
            ++i;
            continue;
        }
        result.push_back(cp);
        i += length;
    }

    if (ok != nullptr) {
        *ok = valid;
    }
    return result;
}

bool is_valid_utf8(std::string_view text) {
    bool ok = false;
    (void)utf8_codepoints(text, &ok);
    return ok;
}

std::string_view bytes_view(const std::vector<std::uint8_t>& data) {
    if (data.empty()) {
        return {};
    }
    return std::string_view(reinterpret_cast<const char*>(data.data()),
                            data.size());
}

std::uint32_t gen_key(std::string_view material) {
    std::uint64_t key = 0;
    for (char32_t cp : utf8_codepoints(material)) {
        key = (key * 31U + static_cast<std::uint64_t>(cp)) & 0xFFFFFFFFULL;
    }
    return static_cast<std::uint32_t>(key);
}

std::vector<std::uint8_t> decrypt_data(
    std::uint32_t key, const std::vector<std::uint8_t>& data) {
    std::vector<std::uint8_t> output(data.size());
    constexpr std::size_t kChunkSize = 1024;

    for (std::size_t offset = 0; offset < data.size(); offset += kChunkSize) {
        std::uint32_t tmpkey = key;
        const std::size_t end = std::min(offset + kChunkSize, data.size());
        for (std::size_t i = offset; i < end; ++i) {
            tmpkey = static_cast<std::uint32_t>(
                ((2531011ULL + 214013ULL * tmpkey) >> 16) & 0xFFFFULL);
            output[i] =
                static_cast<std::uint8_t>(tmpkey & 0xFFU) ^ data[i];
        }
    }
    return output;
}

const std::regex& encrypted_file_regex() {
    static const std::regex pattern(R"([0-9a-f]{32}.bin3?)");
    return pattern;
}

bool is_encrypted_file(const std::string& value) {
    return std::regex_match(value, encrypted_file_regex());
}

std::optional<std::string> find_encrypted_file(const std::string& text) {
    std::smatch match;
    if (std::regex_search(text, match, encrypted_file_regex())) {
        return match.str();
    }
    return std::nullopt;
}

bool starts_with(const std::vector<std::uint8_t>& data,
                 std::string_view magic) {
    if (data.empty()) {
        return magic.empty();
    }
    const std::string_view view(
        reinterpret_cast<const char*>(data.data()), data.size());
    return view.size() >= magic.size() &&
           view.compare(0, magic.size(), magic) == 0;
}

bool starts_with(std::string_view data, std::string_view magic) {
    return data.size() >= magic.size() &&
           data.compare(0, magic.size(), magic) == 0;
}

std::string guess_type(const std::vector<std::uint8_t>& data) {
    if (starts_with(data, "MOC3")) {
        return ".moc3";
    }
    if (starts_with(data, "moc")) {
        return ".moc";
    }
    if (data.size() >= 8 && starts_with(data, "\x89PNG\r\n\x1a\n")) {
        return ".png";
    }
    if (data.size() >= 3 && data[0] == 0xFF && data[1] == 0xD8 &&
        data[2] == 0xFF) {
        return ".jpg";
    }
    if (data.size() >= 6 &&
        (starts_with(data, "GIF87a") || starts_with(data, "GIF89a"))) {
        return ".gif";
    }
    if (data.size() >= 2 && data[0] == 'B' && data[1] == 'M') {
        return ".bmp";
    }
    if (data.size() >= 12 && starts_with(data, "RIFF") &&
        starts_with(std::string_view(
                        reinterpret_cast<const char*>(data.data()) + 8, 4),
                    "WEBP")) {
        return ".webp";
    }
    if (starts_with(data, "OggS")) {
        return ".ogg";
    }
    if (data.size() >= 3 && data[0] == 'I' && data[1] == 'D' &&
        data[2] == '3') {
        return ".mp3";
    }
    if (data.size() >= 2 && data[0] == 0xFF &&
        (data[1] & 0xE0U) == 0xE0U) {
        return ".mp3";
    }
    if (data.size() >= 12 && starts_with(data, "RIFF") &&
        starts_with(std::string_view(
                        reinterpret_cast<const char*>(data.data()) + 8, 4),
                    "WAVE")) {
        return ".wav";
    }
    if (starts_with(data, "PK")) {
        return ".zip";
    }

    try {
        std::string text(data.begin(), data.end());
        if (text.size() >= 3 &&
            static_cast<unsigned char>(text[0]) == 0xEF &&
            static_cast<unsigned char>(text[1]) == 0xBB &&
            static_cast<unsigned char>(text[2]) == 0xBF) {
            text.erase(0, 3);
        }
        (void)ordered_json::parse(text);
        return ".json";
    } catch (...) {
        return {};
    }
}

std::string strip_python_lpk_chars(std::string value) {
    const auto is_lpk_char = [](char ch) {
        return ch == '.' || ch == 'l' || ch == 'p' || ch == 'k';
    };
    while (!value.empty() && is_lpk_char(value.front())) {
        value.erase(value.begin());
    }
    while (!value.empty() && is_lpk_char(value.back())) {
        value.pop_back();
    }
    return value;
}

struct Archive {
    std::vector<std::uint8_t> bytes;
    mz_zip_archive zip{};
    bool open = false;

    explicit Archive(const fs::path& path) : bytes(read_file_bytes(path)) {
        std::memset(&zip, 0, sizeof(zip));
        if (!mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), 0)) {
            throw LpkError("Failed to open LPK as a ZIP archive: " +
                           path.u8string());
        }
        open = true;
    }

    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;

    ~Archive() {
        if (open) {
            mz_zip_reader_end(&zip);
        }
    }
};

class LpkLoader {
public:
    LpkLoader(const fs::path& lpk_path, const fs::path& config_path,
              bool verbose, bool allow_manual_fileid)
        : archive_(std::make_unique<Archive>(lpk_path)),
          lpk_path_(lpk_path),
          config_path_(config_path),
          verbose_(verbose),
          allow_manual_fileid_(allow_manual_fileid) {
        load_config_mlve();
    }

    void extract(const fs::path& output_dir) {
        if (lpk_type_ == "STD2_0" || lpk_type_ == "STM_1_0") {
            extract_modern(output_dir);
        } else {
            extract_legacy(output_dir);
        }
    }

private:
    void load_config_mlve() {
        const std::string hashed_name = md5_hex("config.mlve");
        auto config_bytes = read_zip_entry(archive_->zip, hashed_name);
        if (!config_bytes) {
            config_bytes = read_zip_entry(archive_->zip, "config.mlve");
        }
        if (!config_bytes) {
            throw LpkError("Failed to retrieve lpk config");
        }

        mlve_config_ = parse_json_bytes(*config_bytes);
        lpk_type_ = get_string(mlve_config_, "type");

        if (lpk_type_ == "STM_1_0") {
            if (config_path_.empty()) {
                throw LpkError(
                    "STM_1_0 LPK requires --config config.json from the same "
                    "workshop item");
            }
            const auto config_bytes = read_file_bytes(config_path_);
            config_ = parse_json_bytes(config_bytes);
        }
    }

    void extract_modern(const fs::path& output_dir) {
        if (!mlve_config_.contains("list") || !mlve_config_["list"].is_array()) {
            throw LpkError("LPK config has no list array");
        }

        for (const auto& character : mlve_config_["list"]) {
            std::string character_name;
            if (lpk_type_ == "STM_1_0" && config_.contains("title")) {
                character_name = json_to_string(config_["title"]);
            } else {
                character_name = get_string(character, "character");
                if (character_name.empty()) {
                    character_name = "character";
                }
            }

            const fs::path subdir = safe_join_path(output_dir, character_name);
            fs::create_directories(subdir);

            if (!character.contains("costume") ||
                !character["costume"].is_array()) {
                throw LpkError("Character entry has no costume array");
            }
            for (const auto& costume : character["costume"]) {
                extract_costume(costume, subdir);
            }

            for (const auto& [name, content] : entrys_) {
                std::string model_text = content;
                for (const auto& [from, to] : trans_) {
                    replace_all(model_text, from, to);
                }
                write_binary(subdir / path_from_utf8(name),
                             std::vector<std::uint8_t>(model_text.begin(),
                                                       model_text.end()));
            }
        }
    }

    void extract_legacy(const fs::path& output_dir) {
        const ordered_json encrypt_value =
            mlve_config_.value("encrypt", ordered_json("true"));
        if (encrypt_value.is_string()) {
            encrypted_ = encrypt_value.get<std::string>();
        } else if (encrypt_value.is_boolean()) {
            encrypted_ = encrypt_value.get<bool>() ? "true" : "false";
        }

        if (encrypted_ == "false") {
            std::cout << "lpk is not encrypted, extracting all files...\n";
        }

        const mz_uint count = mz_zip_reader_get_num_files(&archive_->zip);
        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat stat{};
            if (!mz_zip_reader_file_stat(&archive_->zip, i, &stat)) {
                continue;
            }
            if (stat.m_is_directory) {
                continue;
            }

            const std::string file_name(stat.m_filename);
            const fs::path zip_path = path_from_utf8(file_name);
            const std::string extension = zip_path.extension().u8string();
            if (extension.empty()) {
                continue;
            }

            auto data = read_zip_entry(archive_->zip, file_name);
            if (!data) {
                continue;
            }

            const fs::path outdir =
                safe_join_path(output_dir, zip_path.parent_path().u8string());
            const fs::path outpath =
                safe_join_path(outdir, zip_path.filename().u8string());

            if (extension == ".json" || extension == ".mlve" ||
                extension == ".txt") {
                write_binary(outpath, *data);
            } else {
                if (encrypted_ == "false") {
                    write_binary(outpath, *data);
                } else {
                    write_binary(outpath, decrypt_data(get_key(file_name), *data));
                }
            }
        }
    }

    void extract_costume(const ordered_json& costume, const fs::path& dir) {
        const std::string path_value = get_string(costume, "path");
        if (path_value.empty()) {
            return;
        }
        check_decrypt(path_value);
        extract_model_json(path_value, dir);
    }

    void check_decrypt(const std::string& filename) {
        auto data = decrypt_file(filename);
        if (is_valid_utf8(bytes_view(data))) {
            return;
        }

        if (verbose_) {
            std::cout << "try to decrypt entry model.json\n";
        }

        if (lpk_type_ != "STM_1_0") {
            throw LpkError("Failed to decrypt model.json");
        }

        if (!config_.contains("lpkFile")) {
            throw LpkError("STM_1_0 config has no lpkFile for fileId recovery");
        }

        const std::string candidate =
            strip_python_lpk_chars(json_to_string(config_["lpkFile"]));
        if (!candidate.empty()) {
            config_["fileId"] = candidate;
            data = decrypt_file(filename);
            if (is_valid_utf8(bytes_view(data))) {
                return;
            }
        }

        if (!allow_manual_fileid_) {
            throw LpkError(
                "Failed to decrypt model.json; check fileId in config.json");
        }

        std::cout << "steam workshop fileid is usually a folder under "
                     "PATH_TO_YOUR_STEAM/steamapps/workshop/content/616720/"
                     "([0-9]+)\n";
        std::cout << "auto fix failed, please input fileid manually: ";
        std::string file_id;
        if (!std::getline(std::cin, file_id) || file_id.empty()) {
            throw LpkError("Failed to decrypt model.json");
        }
        config_["fileId"] = file_id;

        data = decrypt_file(filename);
        if (!is_valid_utf8(bytes_view(data))) {
            throw LpkError("Failed to decrypt model.json");
        }
    }

    void extract_model_json(const std::string& model_json,
                            const fs::path& dir) {
        if (has_trans(model_json)) {
            return;
        }

        const auto data = decrypt_file(model_json);
        const std::string text(reinterpret_cast<const char*>(data.data()),
                               data.size());
        ordered_json entry;
        try {
            entry = ordered_json::parse(text);
        } catch (const std::exception&) {
            throw LpkError("Decrypted model JSON is invalid: " + model_json);
        }

        const std::string out_s = entry.dump(-1, ' ', false);
        const std::size_t id = entrys_.size();
        const std::string model_name =
            "model" + std::to_string(id) + ".json";
        entrys_.emplace_back(model_name, out_s);
        set_trans(model_json, model_name);

        walk_json(entry, {},
                  [&](const std::string& original_name,
                      const ordered_json& value) {
                      handle_json_value(original_name, value, dir, id);
                  });
    }

    void handle_json_value(const std::string& original_name,
                           const ordered_json& value, const fs::path& dir,
                           std::size_t id) {
        const std::string lower_name = ascii_lower(original_name);
        std::string name = original_name;
        const std::string id_text = std::to_string(id);

        const bool is_command =
            (ends_with(lower_name, "_command") ||
             ends_with(lower_name, "_postcommand")) &&
            value.is_string() && !value.get<std::string>().empty();

        if (is_command) {
            for (const std::string& command : split(value.get<std::string>(), ';')) {
                auto encrypted = find_encrypted_file(command);
                if (!encrypted) {
                    continue;
                }

                if (command.rfind("change_cos", 0) == 0 ||
                    command.rfind("add_submodel", 0) == 0) {
                    extract_model_json(*encrypted, dir);
                } else {
                    name += "_" + id_text;
                    name = name_change(name);
                    const std::string suffix =
                        recover_file(*encrypted, safe_join_path(dir, name));
                    set_trans(*encrypted, name + suffix);
                }
            }
        }

        if (value.is_string() && is_encrypted_file(value.get<std::string>())) {
            const std::string encrypted = value.get<std::string>();
            if (has_trans(encrypted)) {
                return;
            }

            name += "_" + id_text;
            name = name_change(name);
            const std::string suffix =
                recover_file(encrypted, safe_join_path(dir, name));
            set_trans(encrypted, name + suffix);
        }
    }

    std::string name_change(std::string name) const {
        replace_all(name, "FileReferences_", "");
        replace_all(name, "\\", "/");
        return name;
    }

    std::string recover_file(const std::string& filename,
                             const fs::path& output) {
        const auto data = decrypt_file(filename);
        const std::string suffix = guess_type(data);
        if (verbose_) {
            std::cout << "recovering " << filename << " -> "
                      << output.u8string() << suffix << "\n";
        }
        fs::path final_path = output;
        final_path += path_from_utf8(suffix);
        write_binary(final_path, data);
        return suffix;
    }

    std::uint32_t get_key(const std::string& filename) const {
        if (lpk_type_ == "STM_1_0") {
            if (get_string(mlve_config_, "encrypt", "true") != "true") {
                return 0;
            }
            return gen_key(json_to_string(mlve_config_.at("id")) +
                           json_to_string(config_.at("fileId")) + filename +
                           json_to_string(config_.at("metaData")));
        }
        if (lpk_type_ == "STD2_0" || lpk_type_ == "STD_1_0") {
            return gen_key(json_to_string(mlve_config_.at("id")) + filename);
        }
        throw LpkError("Unsupported LPK type: " + lpk_type_);
    }

    std::vector<std::uint8_t> decrypt_file(const std::string& filename) const {
        auto data = read_zip_entry(archive_->zip, filename);
        if (!data) {
            throw LpkError("LPK entry not found: " + filename);
        }
        return decrypt_data(get_key(filename), *data);
    }

    bool has_trans(const std::string& key) const {
        return std::any_of(trans_.begin(), trans_.end(),
                           [&](const auto& item) { return item.first == key; });
    }

    void set_trans(const std::string& key, const std::string& value) {
        for (auto& item : trans_) {
            if (item.first == key) {
                item.second = value;
                return;
            }
        }
        trans_.emplace_back(key, value);
    }

    template <typename Callback>
    static void walk_json(const ordered_json& node,
                          const std::string& prefix,
                          Callback&& callback) {
        if (node.is_object()) {
            for (auto it = node.begin(); it != node.end(); ++it) {
                const std::string name =
                    prefix.empty() ? it.key() : prefix + "_" + it.key();
                if (it.value().is_object() || it.value().is_array()) {
                    walk_json(it.value(), name, callback);
                } else {
                    callback(name, it.value());
                }
            }
        } else if (node.is_array()) {
            for (std::size_t i = 0; i < node.size(); ++i) {
                const std::string name =
                    prefix.empty() ? std::to_string(i)
                                   : prefix + "_" + std::to_string(i);
                if (node[i].is_object() || node[i].is_array()) {
                    walk_json(node[i], name, callback);
                } else {
                    callback(name, node[i]);
                }
            }
        }
    }

    std::unique_ptr<Archive> archive_;
    fs::path lpk_path_;
    fs::path config_path_;
    bool verbose_ = false;
    bool allow_manual_fileid_ = true;
    ordered_json mlve_config_;
    ordered_json config_;
    std::string lpk_type_;
    std::string encrypted_ = "true";
    std::vector<std::pair<std::string, std::string>> trans_;
    std::vector<std::pair<std::string, std::string>> entrys_;
};

ordered_json read_model_config(const fs::path& path) {
    const auto data = read_file_bytes(path);
    try {
        return parse_json_bytes(data);
    } catch (const std::exception&) {
        throw LpkError("Invalid model config JSON: " + path.u8string());
    }
}

bool looks_like_spine_json(const std::vector<std::uint8_t>& data) {
    if (data.empty()) {
        return false;
    }

    std::string text(data.begin(), data.end());
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos || text[first] != '{') {
        return false;
    }

    try {
        const ordered_json value = ordered_json::parse(text);
        return value.is_object() &&
               (value.contains("bones") || value.contains("skeleton"));
    } catch (...) {
        return false;
    }
}

std::string skeleton_extension(const std::vector<std::uint8_t>& data) {
    return looks_like_spine_json(data) ? ".json" : ".skel";
}

void copy_bytes_to(const fs::path& source, const fs::path& target) {
    write_binary(target, read_file_bytes(source));
}

std::vector<std::string> read_atlas_page_names(const fs::path& atlas_path) {
    const auto data = read_file_bytes(atlas_path);
    std::string text(data.begin(), data.end());
    std::vector<std::string> names;

    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (line.empty() || line.front() == ' ' || line.front() == '\t' ||
            line.front() == '\r' || line.front() == '\n') {
            continue;
        }

        std::string name = line;
        while (!name.empty() && (name.back() == '\r' || name.back() == '\n')) {
            name.pop_back();
        }

        const std::string lower = ascii_lower(name);
        if (ends_with(lower, ".png") || ends_with(lower, ".jpg") ||
            ends_with(lower, ".jpeg") || ends_with(lower, ".webp") ||
            ends_with(lower, ".bmp")) {
            names.push_back(name);
        }
    }
    return names;
}

std::string texture_target_name(const std::string& page_name,
                                const std::string& source_name) {
    std::string target = page_name;
    if (target.empty()) {
        return path_from_utf8(source_name).filename().u8string();
    }
    if (path_from_utf8(target).extension().empty()) {
        target += path_from_utf8(source_name).extension().u8string();
    }
    return target;
}

void standardize_atlas_textures(const ordered_json& atlas_entry,
                                const fs::path& atlas_source,
                                const fs::path& model_dir,
                                const fs::path& output_dir) {
    const auto textures_it = atlas_entry.find("textures");
    if (textures_it == atlas_entry.end() || !textures_it->is_array()) {
        return;
    }

    std::vector<std::string> page_names;
    const auto tex_names_it = atlas_entry.find("tex_names");
    if (tex_names_it != atlas_entry.end() && tex_names_it->is_array()) {
        for (const auto& value : *tex_names_it) {
            page_names.push_back(json_to_string(value));
        }
    } else {
        page_names = read_atlas_page_names(atlas_source);
    }

    std::size_t index = 0;
    for (const auto& value : *textures_it) {
        const std::string source_name = json_to_string(value);
        if (source_name.empty()) {
            ++index;
            continue;
        }

        const fs::path source = safe_join_path(model_dir, source_name);
        const std::string page_name =
            index < page_names.size() ? page_names[index] : std::string{};
        const std::string target_name =
            texture_target_name(page_name, source_name);
        copy_bytes_to(source, safe_join_path(output_dir, target_name));
        ++index;
    }
}

struct StandardizedSpineFiles {
    std::string skeleton;
    std::vector<std::string> atlases;
};

StandardizedSpineFiles standardize_spine_config(
    const fs::path& config_path, const fs::path& output_dir,
    const SpineStandardizeOptions& options, const ordered_json* filtered = nullptr) {
    const ordered_json config = read_model_config(config_path);
    const std::string type = get_string(config, "type");
    if (type != "9") {
        throw LpkError(config_path.u8string() +
                       " is not a Live2DViewerEX Spine model config (type=" +
                       type + ")");
    }

    const std::string skeleton_name = get_string(config, "skeleton");
    if (skeleton_name.empty()) {
        throw LpkError(config_path.u8string() + " has no skeleton field");
    }

    const fs::path model_dir = config_path.parent_path();
    const fs::path skeleton_source = safe_join_path(model_dir, skeleton_name);
    std::vector<std::uint8_t> skeleton_data;
    if (filtered) {
        const auto text = filtered->dump();
        skeleton_data.assign(text.begin(), text.end());
    } else {
        skeleton_data = read_file_bytes(skeleton_source);
    }
    const std::string extension = filtered ? ".json" : skeleton_extension(skeleton_data);
    StandardizedSpineFiles files;
    files.skeleton = "skeleton" + extension;

    write_binary(safe_join_path(output_dir, files.skeleton), skeleton_data);

    const auto atlases_it = config.find("atlases");
    if (atlases_it != config.end() && atlases_it->is_array()) {
        const bool single_atlas = atlases_it->size() == 1;
        std::size_t index = 0;
        for (const auto& atlas_entry : *atlases_it) {
            const std::string atlas_name = get_string(atlas_entry, "atlas");
            if (atlas_name.empty()) {
                ++index;
                continue;
            }

            const fs::path atlas_source =
                safe_join_path(model_dir, atlas_name);
            const std::string atlas_target =
                single_atlas ? "skeleton.atlas"
                             : "skeleton_" + std::to_string(index) + ".atlas";
            copy_bytes_to(atlas_source,
                          safe_join_path(output_dir, atlas_target));
            files.atlases.push_back(atlas_target);
            standardize_atlas_textures(atlas_entry, atlas_source, model_dir,
                                       output_dir);
            ++index;
        }
    }

    if (options.verbose) {
        std::cout << "standardized " << config_path.u8string() << " -> "
                  << output_dir.u8string() << "\n";
    }
    return files;
}

// Keep bone and slot indices stable for weighted meshes, draw order and masks.
// Only slots containing exclusively drawable attachments can be suppressed.
std::string internal_role(const std::string& name) {
    static const std::regex background(
        R"(^(bg|background|backdrop|scenery|beijing?|yugang|jiazi|bjfw|lvzhi)([ _./0-9-]|$)|^(背景|沙发|鱼缸|绿植))");
    static const std::regex effects(
        R"(^(fx|vfx|effect|effects|particle|particles|light|sparkle|yumao|ygpp)([ _./0-9-]|$)|^(特效|光效|粒子|羽毛))");
    const auto lower = ascii_lower(name);
    if (std::regex_search(lower, background)) return "background";
    if (std::regex_search(lower, effects)) return "effects";
    return "character";
}

void split_internal_slots(const fs::path& config_path, const fs::path& base,
                          const SpineStandardizeOptions& options) {
    const auto config = read_model_config(config_path);
    const auto source = safe_join_path(config_path.parent_path(), get_string(config, "skeleton"));
    const auto bytes = read_file_bytes(source);
    if (!looks_like_spine_json(bytes)) return;
    const auto original = parse_json_bytes(bytes);
    if (!original.contains("slots") || !original["slots"].is_array() ||
        !original.contains("skins")) return;

    auto visit_skins = [](auto& skins, auto visit) {
        for (auto& skin : skins) {
            if (skins.is_object()) visit(skin); // Spine 3.x
            else if (skin.contains("attachments")) visit(skin["attachments"]);
        }
    };
    std::set<std::string> drawable, required, roles;
    visit_skins(original["skins"], [&](const auto& slots) {
        for (const auto& [name, attachments] : slots.items()) {
            for (const auto& item : attachments) {
                const auto type = get_string(item, "type");
                if (type.empty() || type == "region" || type == "mesh" ||
                    type == "linkedmesh" || type == "weightedmesh" || type == "skinnedmesh")
                    drawable.insert(name);
                else
                    required.insert(name);
            }
        }
    });
    ordered_json groups = ordered_json::object();
    for (const auto& slot : original["slots"]) {
        const auto name = get_string(slot, "name");
        if (!drawable.count(name) || required.count(name)) continue;
        const auto role = internal_role(name);
        roles.insert(role);
        groups[role].push_back(name);
    }
    if (roles.size() < 2) return;

    for (const auto& role : roles) {
        auto model = original;
        std::set<std::string> hidden;
        for (auto& slot : model["slots"]) {
            const auto name = get_string(slot, "name");
            if (drawable.count(name) && !required.count(name) && internal_role(name) != role) {
                hidden.insert(name);
                slot.erase("attachment");
            }
        }
        auto prune = [&](ordered_json& entries) {
            if (!entries.is_object()) return;
            for (auto it = entries.begin(); it != entries.end();) {
                if (hidden.count(it.key())) it = entries.erase(it);
                else ++it;
            }
        };
        visit_skins(model["skins"], prune);
        if (model.contains("animations")) {
            for (auto& animation : model["animations"]) {
                if (animation.contains("slots")) prune(animation["slots"]);
                for (auto key : {"attachments", "deform", "ffd"}) {
                    if (animation.contains(key))
                        for (auto& skin : animation[key]) prune(skin);
                }
            }
        }
        const auto target = base / "separate" / role;
        standardize_spine_config(config_path, target, options, &model);
    }
    const auto report = groups.dump(2);
    write_binary(base / "separate" / "slot-groups.json",
                 std::vector<std::uint8_t>(report.begin(), report.end()));
}

std::vector<fs::path> find_spine_configs(const fs::path& root) {
    std::vector<fs::path> configs;
    const std::filesystem::directory_options scan_options =
        std::filesystem::directory_options::skip_permission_denied;

    for (std::filesystem::recursive_directory_iterator it(root, scan_options),
         end;
         it != end; ++it) {
        if (!it->is_regular_file()) {
            continue;
        }
        if (ascii_lower(it->path().extension().u8string()) != ".json") {
            continue;
        }

        try {
            const ordered_json config = read_model_config(it->path());
            if (get_string(config, "type") == "9") {
                // The unpacker saves change_model command payloads verbatim.
                // Their archive-only references are not standalone models.
                static const std::regex payload(
                    R"(^motions_.*_(post)?command_[0-9]+\.json$)", std::regex::icase);
                const auto skeleton = get_string(config, "skeleton");
                const auto dir = it->path().parent_path();
                if (std::regex_match(it->path().filename().u8string(), payload) &&
                    is_encrypted_file(skeleton) &&
                    fs::is_regular_file(dir / "model0.json") &&
                    !fs::exists(safe_join_path(dir, skeleton))) {
                    continue;
                }
                configs.push_back(it->path());
            }
        } catch (...) {
            // Ignore unrelated JSON files found while scanning a directory.
        }
    }

    return configs;
}

struct SpineSubmodelReference {
    fs::path config_path;
    int order = 0;
};

bool same_file_path(const fs::path& left, const fs::path& right) {
    std::error_code ec;
    const bool equivalent = fs::equivalent(left, right, ec);
    if (!ec) {
        return equivalent;
    }
    ec.clear();
    const fs::path absolute_left = fs::absolute(left, ec).lexically_normal();
    if (ec) {
        return left.lexically_normal() == right.lexically_normal();
    }
    const fs::path absolute_right = fs::absolute(right, ec).lexically_normal();
    return !ec && absolute_left == absolute_right;
}

void collect_spine_submodels(const ordered_json& node,
                             const fs::path& model_dir,
                             std::vector<SpineSubmodelReference>& references) {
    if (node.is_object()) {
        for (const auto& [key, value] : node.items()) {
            (void)key;
            collect_spine_submodels(value, model_dir, references);
        }
        return;
    }
    if (node.is_array()) {
        for (const auto& value : node) {
            collect_spine_submodels(value, model_dir, references);
        }
        return;
    }
    if (!node.is_string()) {
        return;
    }

    static const std::regex pattern(
        R"((^|;)[ \t\r\n]*add_submodel[ \t\r\n]+([^ \t\r\n;]+)([ \t\r\n]+(-?[0-9]+))?)",
        std::regex::icase);
    const std::string command_text = node.get<std::string>();
    for (std::sregex_iterator it(command_text.begin(), command_text.end(),
                                 pattern),
         end;
         it != end; ++it) {
        SpineSubmodelReference reference;
        reference.config_path = safe_join_path(model_dir, (*it)[2].str());
        if ((*it)[4].matched) {
            try {
                reference.order = std::stoi((*it)[4].str());
            } catch (...) {
                reference.order = 0;
            }
        }
        const bool duplicate = std::any_of(
            references.begin(), references.end(), [&](const auto& existing) {
                return same_file_path(existing.config_path,
                                      reference.config_path);
            });
        if (!duplicate) {
            references.push_back(std::move(reference));
        }
    }
}

std::vector<SpineSubmodelReference> read_spine_submodels(
    const fs::path& config_path) {
    std::vector<SpineSubmodelReference> references;
    const ordered_json config = read_model_config(config_path);
    collect_spine_submodels(config, config_path.parent_path(), references);
    return references;
}

std::string spine_config_name(const fs::path& config_path) {
    const ordered_json config = read_model_config(config_path);
    const auto options = config.find("options");
    if (options == config.end() || !options->is_object()) {
        return config_path.stem().u8string();
    }
    const std::string name = get_string(*options, "name");
    return name.empty() ? config_path.stem().u8string() : name;
}

std::string spine_layer_role(const std::string& name, int order,
                             bool character) {
    if (character) {
        return "character";
    }
    const std::string lower = ascii_lower(name);
    if (lower == "bg" || lower.find("background") != std::string::npos ||
        order < 0) {
        return "background";
    }
    if (lower == "front" || lower.find("foreground") != std::string::npos ||
        lower.find("effect") != std::string::npos || order > 0) {
        return "foreground";
    }
    return "layer";
}

std::string unique_layer_directory(const std::string& role,
                                   std::vector<std::string>& used) {
    std::string candidate = role;
    std::size_t suffix = 2;
    while (std::find(used.begin(), used.end(), candidate) != used.end()) {
        candidate = role + "_" + std::to_string(suffix++);
    }
    used.push_back(candidate);
    return candidate;
}

ordered_json standard_live2d_motion(const ordered_json& source,
                                    bool include_audio) {
    ordered_json motion;
    for (const char* key : {"File", "FadeIn", "FadeOut"}) {
        if (source.contains(key)) {
            motion[key] = source[key];
        }
    }
    if (include_audio && source.contains("Sound")) {
        motion["Sound"] = source["Sound"];
    }
    if (motion.find("File") == motion.end()) {
        return {};
    }
    if (motion.find("FadeIn") == motion.end() &&
        source.contains("FadeInLoop")) {
        motion["FadeIn"] = source["FadeInLoop"];
    }
    return motion;
}

bool is_modern_live2d_config(const ordered_json& config) {
    if (!config.is_object()) {
        return false;
    }
    const auto refs = config.find("FileReferences");
    if (refs == config.end() || !refs->is_object()) {
        return false;
    }
    const auto moc = refs->find("Moc");
    return moc != refs->end() && moc->is_string() &&
           !moc->get<std::string>().empty();
}

bool is_legacy_live2d_config(const ordered_json& config) {
    if (!config.is_object()) {
        return false;
    }
    const auto model = config.find("model");
    const auto textures = config.find("textures");
    return model != config.end() && model->is_string() &&
           !model->get<std::string>().empty() && textures != config.end() &&
           textures->is_array();
}

bool is_live2d_config(const ordered_json& config) {
    return is_modern_live2d_config(config) ||
           is_legacy_live2d_config(config);
}

std::vector<fs::path> find_live2d_configs(const fs::path& root) {
    std::vector<fs::path> configs;
    const std::filesystem::directory_options scan_options =
        std::filesystem::directory_options::skip_permission_denied;

    for (std::filesystem::recursive_directory_iterator it(root, scan_options),
         end;
         it != end; ++it) {
        if (!it->is_regular_file()) {
            continue;
        }
        if (ascii_lower(it->path().extension().u8string()) != ".json") {
            continue;
        }

        try {
            const ordered_json config = read_model_config(it->path());
            if (is_live2d_config(config)) {
                configs.push_back(it->path());
            }
        } catch (...) {
            // Ignore unrelated JSON files found while scanning a directory.
        }
    }
    return configs;
}

std::string copy_live2d_relative_file(const fs::path& model_dir,
                                      const std::string& relative,
                                      const fs::path& output_dir,
                                      std::vector<std::string>& copied) {
    if (relative.empty() ||
        std::find(copied.begin(), copied.end(), relative) != copied.end()) {
        return relative;
    }
    copy_bytes_to(safe_join_path(model_dir, relative),
                  safe_join_path(output_dir, relative));
    copied.push_back(relative);
    return relative;
}

void copy_live2d_named_file(const fs::path& model_dir,
                            const std::string& source_name,
                            const fs::path& output_dir,
                            const std::string& target_name) {
    copy_bytes_to(safe_join_path(model_dir, source_name),
                  safe_join_path(output_dir, target_name));
}

enum class Live2DCoreFormat {
    Cubism2,
    Cubism3,
};

Live2DCoreFormat detect_live2d_core_format(const fs::path& path) {
    const std::vector<std::uint8_t> data = read_file_bytes(path);
    if (starts_with(data, "MOC3")) {
        return Live2DCoreFormat::Cubism3;
    }
    if (starts_with(data, "moc")) {
        return Live2DCoreFormat::Cubism2;
    }
    throw LpkError("Unrecognized Live2D core file header: " +
                   path.u8string());
}

std::string detected_resource_target(const fs::path& model_dir,
                                     const std::string& source_name,
                                     const std::string& fallback_extension) {
    if (!path_from_utf8(source_name).extension().empty()) {
        return source_name;
    }
    const std::vector<std::uint8_t> data =
        read_file_bytes(safe_join_path(model_dir, source_name));
    const std::string detected = guess_type(data);
    return source_name + (detected.empty() ? fallback_extension : detected);
}

std::string legacy_motion_target(const std::string& source_name) {
    const std::string lower = ascii_lower(source_name);
    return ends_with(lower, ".mtn") ? source_name : source_name + ".mtn";
}

std::string legacy_expression_target(const std::string& source_name) {
    const std::string lower = ascii_lower(source_name);
    if (ends_with(lower, ".exp.json")) {
        return source_name;
    }
    if (ends_with(lower, ".json")) {
        return source_name.substr(0, source_name.size() - 5) + ".exp.json";
    }
    return source_name + ".exp.json";
}

void standardize_modern_live2d_config(
    const fs::path& config_path, const fs::path& output_dir,
    const Live2DStandardizeOptions& options, bool include_audio) {
    const ordered_json config = read_model_config(config_path);
    const auto refs_it = config.find("FileReferences");
    if (refs_it == config.end() || !refs_it->is_object() ||
        !is_modern_live2d_config(config)) {
        throw LpkError(config_path.u8string() +
                       " is not a Live2DViewerEX Live2D model config");
    }

    const fs::path model_dir = config_path.parent_path();
    const auto& refs = *refs_it;
    const std::string moc_name = get_string(refs, "Moc");
    if (moc_name.empty()) {
        throw LpkError(config_path.u8string() + " has no Moc file");
    }

    const fs::path moc_source = safe_join_path(model_dir, moc_name);
    if (detect_live2d_core_format(moc_source) !=
        Live2DCoreFormat::Cubism3) {
        throw LpkError(moc_source.u8string() +
                       " is a Cubism 2 .moc file, not a .moc3 file");
    }

    copy_bytes_to(moc_source, safe_join_path(output_dir, "model.moc3"));

    ordered_json standard_refs;
    standard_refs["Moc"] = "model.moc3";

    std::vector<std::string> copied;
    ordered_json textures = ordered_json::array();
    const auto textures_it = refs.find("Textures");
    if (textures_it != refs.end() && textures_it->is_array()) {
        for (const auto& value : *textures_it) {
            const std::string texture_name = json_to_string(value);
            if (texture_name.empty()) {
                continue;
            }
            copy_live2d_relative_file(model_dir, texture_name, output_dir,
                                      copied);
            textures.push_back(texture_name);
        }
    }
    standard_refs["Textures"] = textures;

    std::string physics_name = get_string(refs, "Physics");
    if (physics_name.empty() && refs.contains("PhysicsV2") &&
        refs["PhysicsV2"].is_object()) {
        physics_name = get_string(refs["PhysicsV2"], "File");
    }
    if (!physics_name.empty()) {
        copy_bytes_to(safe_join_path(model_dir, physics_name),
                      safe_join_path(output_dir, "physics.json"));
        standard_refs["Physics"] = "physics.json";
    }

    const std::string user_data_name = get_string(refs, "UserData");
    if (!user_data_name.empty()) {
        copy_live2d_relative_file(model_dir, user_data_name, output_dir,
                                  copied);
        standard_refs["UserData"] = user_data_name;
    }

    const auto motions_it = refs.find("Motions");
    if (motions_it != refs.end() && motions_it->is_object()) {
        ordered_json motions = ordered_json::object();
        for (auto& [group, entries] : motions_it->items()) {
            if (!entries.is_array()) {
                continue;
            }
            ordered_json standard_entries = ordered_json::array();
            for (const auto& entry : entries) {
                ordered_json motion =
                    standard_live2d_motion(entry, include_audio);
                if (motion.empty()) {
                    continue;
                }
                const std::string motion_file =
                    json_to_string(motion["File"]);
                copy_live2d_relative_file(model_dir, motion_file, output_dir,
                                          copied);
                if (motion.contains("Sound")) {
                    const std::string sound_file =
                        json_to_string(motion["Sound"]);
                    copy_live2d_relative_file(model_dir, sound_file,
                                              output_dir, copied);
                }
                standard_entries.push_back(motion);
            }
            if (!standard_entries.empty()) {
                motions[group] = standard_entries;
            }
        }
        if (!motions.empty()) {
            standard_refs["Motions"] = motions;
        }
    }

    const auto expressions_it = refs.find("Expressions");
    if (expressions_it != refs.end() && expressions_it->is_array()) {
        ordered_json expressions = ordered_json::array();
        for (const auto& entry : *expressions_it) {
            const std::string name = get_string(entry, "Name");
            const std::string file = get_string(entry, "File");
            if (name.empty() || file.empty()) {
                continue;
            }
            copy_live2d_relative_file(model_dir, file, output_dir, copied);
            ordered_json expression;
            expression["Name"] = name;
            expression["File"] = file;
            expressions.push_back(std::move(expression));
        }
        if (!expressions.empty()) {
            standard_refs["Expressions"] = std::move(expressions);
        }
    }

    ordered_json model;
    model["Version"] = 3;
    model["FileReferences"] = standard_refs;
    model["Groups"] = ordered_json::array();

    const auto hit_areas_it = config.find("HitAreas");
    if (hit_areas_it != config.end() && hit_areas_it->is_array()) {
        ordered_json hit_areas = ordered_json::array();
        for (const auto& area : *hit_areas_it) {
            const std::string name = get_string(area, "Name");
            const std::string id = get_string(area, "Id");
            if (name.empty() || id.empty()) {
                continue;
            }
            ordered_json standard_area;
            standard_area["Name"] = name;
            standard_area["Id"] = id;
            hit_areas.push_back(standard_area);
        }
        if (!hit_areas.empty()) {
            model["HitAreas"] = hit_areas;
        }
    }

    const auto bounds_it = config.find("Bounds");
    if (bounds_it != config.end() && bounds_it->is_object()) {
        ordered_json layout;
        for (const char* key : {"Width", "Height", "CenterX", "CenterY"}) {
            if (bounds_it->contains(key)) {
                layout[key] = (*bounds_it)[key];
            }
        }
        if (!layout.empty()) {
            model["Layout"] = layout;
        }
    }

    const auto display_it = config.find("DisplayInfo");
    if (display_it != config.end() && display_it->is_string()) {
        const std::string display_name = display_it->get<std::string>();
        if (!display_name.empty() &&
            fs::exists(safe_join_path(model_dir, display_name))) {
            copy_live2d_relative_file(model_dir, display_name, output_dir,
                                      copied);
            model["DisplayInfo"] = display_name;
        }
    }

    const std::string model_text = model.dump(2);
    write_binary(output_dir / "model3.json",
                 std::vector<std::uint8_t>(model_text.begin(),
                                           model_text.end()));

    if (options.verbose) {
        std::cout << "standardized " << config_path.u8string() << " -> "
                  << output_dir.u8string() << "\n";
    }
}

void standardize_legacy_live2d_config(
    const fs::path& config_path, const fs::path& output_dir,
    const Live2DStandardizeOptions& options, bool include_audio) {
    const ordered_json config = read_model_config(config_path);
    if (!is_legacy_live2d_config(config)) {
        throw LpkError(config_path.u8string() +
                       " is not a Cubism 2 Live2D model config");
    }

    const fs::path model_dir = config_path.parent_path();
    const std::string moc_name = get_string(config, "model");
    const fs::path moc_source = safe_join_path(model_dir, moc_name);
    if (detect_live2d_core_format(moc_source) !=
        Live2DCoreFormat::Cubism2) {
        throw LpkError(moc_source.u8string() +
                       " is a .moc3 file, not a Cubism 2 .moc file");
    }
    copy_bytes_to(moc_source, safe_join_path(output_dir, "model.moc"));

    ordered_json model;
    model["model"] = "model.moc";

    ordered_json textures = ordered_json::array();
    for (const auto& value : config["textures"]) {
        const std::string source_name = json_to_string(value);
        if (source_name.empty()) {
            continue;
        }
        const std::string target_name =
            detected_resource_target(model_dir, source_name, {});
        copy_live2d_named_file(model_dir, source_name, output_dir,
                               target_name);
        textures.push_back(target_name);
    }
    model["textures"] = std::move(textures);

    const auto motions_it = config.find("motions");
    if (motions_it != config.end() && motions_it->is_object()) {
        ordered_json motions = ordered_json::object();
        for (const auto& [group, entries] : motions_it->items()) {
            if (!entries.is_array()) {
                continue;
            }
            ordered_json standard_entries = ordered_json::array();
            for (const auto& entry : entries) {
                const std::string source_file = get_string(entry, "file");
                if (source_file.empty()) {
                    continue;
                }
                const std::string target_file =
                    legacy_motion_target(source_file);
                copy_live2d_named_file(model_dir, source_file, output_dir,
                                       target_file);

                ordered_json motion;
                motion["file"] = target_file;
                for (const char* key : {"fade_in", "fade_out"}) {
                    if (entry.contains(key)) {
                        motion[key] = entry[key];
                    }
                }
                if (include_audio && entry.contains("sound")) {
                    const std::string source_sound =
                        get_string(entry, "sound");
                    if (!source_sound.empty()) {
                        const std::string target_sound =
                            detected_resource_target(model_dir, source_sound,
                                                     {});
                        copy_live2d_named_file(model_dir, source_sound,
                                               output_dir, target_sound);
                        motion["sound"] = target_sound;
                    }
                }
                standard_entries.push_back(std::move(motion));
            }
            if (!standard_entries.empty()) {
                motions[group] = std::move(standard_entries);
            }
        }
        if (!motions.empty()) {
            model["motions"] = std::move(motions);
        }
    }

    const auto expressions_it = config.find("expressions");
    if (expressions_it != config.end() && expressions_it->is_array()) {
        ordered_json expressions = ordered_json::array();
        for (const auto& entry : *expressions_it) {
            const std::string name = get_string(entry, "name");
            const std::string source_file = get_string(entry, "file");
            if (name.empty() || source_file.empty()) {
                continue;
            }
            const std::string target_file =
                legacy_expression_target(source_file);
            copy_live2d_named_file(model_dir, source_file, output_dir,
                                   target_file);
            ordered_json expression;
            expression["name"] = name;
            expression["file"] = target_file;
            expressions.push_back(std::move(expression));
        }
        if (!expressions.empty()) {
            model["expressions"] = std::move(expressions);
        }
    }

    std::string physics_name = get_string(config, "physics");
    if (physics_name.empty() && config.contains("physics_v2") &&
        config["physics_v2"].is_object()) {
        physics_name = get_string(config["physics_v2"], "file");
    }
    if (!physics_name.empty()) {
        copy_live2d_named_file(model_dir, physics_name, output_dir,
                               "physics.json");
        model["physics"] = "physics.json";
    }

    const auto hit_areas_it = config.find("hit_areas");
    if (hit_areas_it != config.end() && hit_areas_it->is_array()) {
        ordered_json hit_areas = ordered_json::array();
        for (const auto& area : *hit_areas_it) {
            const std::string name = get_string(area, "name");
            const std::string id = get_string(area, "id");
            if (name.empty() || id.empty()) {
                continue;
            }
            ordered_json standard_area;
            standard_area["name"] = name;
            standard_area["id"] = id;
            hit_areas.push_back(std::move(standard_area));
        }
        if (!hit_areas.empty()) {
            model["hit_areas"] = std::move(hit_areas);
        }
    }

    for (const char* key : {"layout", "init_param", "init_parts_visible"}) {
        if (config.contains(key)) {
            model[key] = config[key];
        }
    }

    const std::string model_text = model.dump(2);
    write_binary(output_dir / "model.json",
                 std::vector<std::uint8_t>(model_text.begin(),
                                           model_text.end()));

    if (options.verbose) {
        std::cout << "standardized Cubism 2 " << config_path.u8string()
                  << " -> " << output_dir.u8string() << "\n";
    }
}

void standardize_live2d_config(const fs::path& config_path,
                               const fs::path& output_dir,
                               const Live2DStandardizeOptions& options,
                               bool include_audio) {
    const ordered_json config = read_model_config(config_path);
    if (is_modern_live2d_config(config)) {
        standardize_modern_live2d_config(config_path, output_dir, options,
                                         include_audio);
        return;
    }
    if (is_legacy_live2d_config(config)) {
        standardize_legacy_live2d_config(config_path, output_dir, options,
                                         include_audio);
        return;
    }
    throw LpkError(config_path.u8string() +
                   " is not a supported Live2D model config");
}

}  // namespace

int standardize_spine(const fs::path& input_path, const fs::path& output_path,
                      const SpineStandardizeOptions& options) {
    if (!fs::exists(input_path)) {
        throw LpkError("Input path does not exist: " + input_path.u8string());
    }

    fs::create_directories(output_path);
    std::vector<fs::path> configs;
    fs::path model_root = input_path;

    if (fs::is_regular_file(input_path)) {
        configs.push_back(input_path);
        model_root = input_path.parent_path();
    } else if (fs::is_directory(input_path)) {
        configs = find_spine_configs(input_path);
        if (configs.empty()) {
            throw LpkError("No Live2DViewerEX Spine model config found in: " +
                           input_path.u8string());
        }
    } else {
        throw LpkError("Input path is neither a file nor a directory: " +
                       input_path.u8string());
    }

    // A single explicitly selected config may still reference sibling
    // add_submodel configs. Include them so the composite export is complete.
    for (std::size_t index = 0; index < configs.size(); ++index) {
        const fs::path config_path = configs[index];
        for (const auto& reference : read_spine_submodels(config_path)) {
            if (!fs::is_regular_file(reference.config_path)) {
                continue;
            }
            const bool known = std::any_of(
                configs.begin(), configs.end(), [&](const fs::path& existing) {
                    return same_file_path(existing, reference.config_path);
                });
            if (known) {
                continue;
            }
            try {
                const ordered_json child =
                    read_model_config(reference.config_path);
                if (get_string(child, "type") == "9") {
                    configs.push_back(reference.config_path);
                }
            } catch (...) {
                // Leave malformed or unrelated references to the normal file
                // validation performed while exporting the parent model.
            }
        }
    }

    std::vector<std::vector<SpineSubmodelReference>> submodels;
    submodels.reserve(configs.size());
    for (const fs::path& config_path : configs) {
        submodels.push_back(read_spine_submodels(config_path));
    }

    const auto config_index = [&](const fs::path& path) -> std::size_t {
        for (std::size_t index = 0; index < configs.size(); ++index) {
            if (same_file_path(configs[index], path)) {
                return index;
            }
        }
        return configs.size();
    };

    std::vector<bool> referenced(configs.size(), false);
    for (const auto& references : submodels) {
        for (const auto& reference : references) {
            const std::size_t index = config_index(reference.config_path);
            if (index < referenced.size()) {
                referenced[index] = true;
            }
        }
    }

    std::vector<std::size_t> roots;
    for (std::size_t index = 0; index < configs.size(); ++index) {
        if (!referenced[index]) {
            roots.push_back(index);
        }
    }
    if (roots.empty()) {
        for (std::size_t index = 0; index < configs.size(); ++index) {
            roots.push_back(index);
        }
    }

    const auto output_base_for = [&](const fs::path& config_path) {
        fs::path output_dir = output_path;
        if (fs::is_directory(input_path)) {
            std::error_code ec;
            fs::path relative =
                fs::relative(config_path.parent_path(), model_root, ec);
            if (ec || relative.empty()) {
                relative = config_path.parent_path().filename();
            }
            output_dir /= relative / config_path.stem();
        }
        return output_dir;
    };

    struct LayerPlan {
        std::size_t config_index = 0;
        int order = 0;
        bool character = false;
        std::string parent;
    };

    int standardized_models = 0;
    for (const std::size_t root : roots) {
        std::vector<LayerPlan> layers;
        std::vector<bool> visited(configs.size(), false);
        layers.push_back({root, 0, true, {}});
        visited[root] = true;

        std::function<void(std::size_t)> add_children =
            [&](std::size_t parent_index) {
                for (const auto& reference : submodels[parent_index]) {
                    const std::size_t child =
                        config_index(reference.config_path);
                    if (child >= configs.size() || visited[child]) {
                        continue;
                    }
                    visited[child] = true;
                    layers.push_back({child, reference.order, false,
                                      configs[parent_index].stem().u8string()});
                    add_children(child);
                }
            };
        add_children(root);

        const fs::path output_base = output_base_for(configs[root]);
        if (layers.size() == 1) {
            (void)standardize_spine_config(configs[root], output_base,
                                           options);
            if (options.layout == SpineExport::Separate)
                split_internal_slots(configs[root], output_base, options);
            ++standardized_models;
            continue;
        }

        const fs::path composite_dir = output_base / "composite";
        if (options.layout == SpineExport::CompositeAndCharacter) {
            standardize_spine_config(configs[root], output_base / "character_only", options);
        }

        std::stable_sort(layers.begin(), layers.end(),
                         [](const LayerPlan& left, const LayerPlan& right) {
                             return left.order < right.order;
                         });

        ordered_json manifest;
        manifest["format"] = "lpk-spine-composite";
        manifest["version"] = 1;
        manifest["layers"] = ordered_json::array();
        std::vector<std::string> used_directories;

        for (const LayerPlan& plan : layers) {
            const fs::path& config_path = configs[plan.config_index];
            const std::string name = spine_config_name(config_path);
            const std::string role =
                spine_layer_role(name, plan.order, plan.character);
            const std::string directory =
                unique_layer_directory(role, used_directories);
            if (options.layout == SpineExport::Separate) {
                standardize_spine_config(config_path, output_base / "separate" / directory, options);
                continue;
            }
            const fs::path relative_dir = fs::path("layers") / directory;
            const StandardizedSpineFiles files = standardize_spine_config(
                config_path, composite_dir / relative_dir, options);

            ordered_json layer;
            layer["id"] = config_path.stem().u8string();
            layer["name"] = name;
            layer["role"] = role;
            layer["order"] = plan.order;
            if (!plan.parent.empty()) {
                layer["parent"] = plan.parent;
            }
            layer["skeleton"] =
                (relative_dir / files.skeleton).generic_u8string();
            ordered_json atlases = ordered_json::array();
            for (const std::string& atlas : files.atlases) {
                atlases.push_back((relative_dir / atlas).generic_u8string());
            }
            layer["atlases"] = std::move(atlases);
            manifest["layers"].push_back(std::move(layer));
            if (plan.character) {
                manifest["character"] = relative_dir.generic_u8string();
            }
        }

        ++standardized_models;
        if (options.layout == SpineExport::Separate) continue;
        const std::string manifest_text = manifest.dump(2);
        write_binary(
            composite_dir / "spine-composite.json",
            std::vector<std::uint8_t>(manifest_text.begin(),
                                      manifest_text.end()));
    }

    return standardized_models;
}

int standardize_live2d(const fs::path& input_path, const fs::path& output_path,
                       const Live2DStandardizeOptions& options) {
    if (!fs::exists(input_path)) {
        throw LpkError("Input path does not exist: " + input_path.u8string());
    }

    fs::create_directories(output_path);
    std::vector<fs::path> configs;
    fs::path model_root = input_path;

    if (fs::is_regular_file(input_path)) {
        configs.push_back(input_path);
        model_root = input_path.parent_path();
    } else if (fs::is_directory(input_path)) {
        configs = find_live2d_configs(input_path);
        if (configs.empty()) {
            throw LpkError(
                "No Live2DViewerEX Live2D model config found in: " +
                input_path.u8string());
        }
    } else {
        throw LpkError("Input path is neither a file nor a directory: " +
                       input_path.u8string());
    }

    for (const fs::path& config_path : configs) {
        fs::path output_dir = output_path;
        if (fs::is_directory(input_path)) {
            std::error_code ec;
            fs::path relative =
                fs::relative(config_path.parent_path(), model_root, ec);
            if (ec || relative.empty()) {
                relative = config_path.parent_path().filename();
            }
            output_dir /= relative / config_path.stem();
        }
        standardize_live2d_config(config_path, output_dir / "complete",
                                  options, true);
        standardize_live2d_config(config_path,
                                  output_dir / "character_only", options,
                                  false);
    }

    return static_cast<int>(configs.size());
}

int unpack(const fs::path& lpk_path, const fs::path& output_dir,
           const UnpackOptions& options) {
    LpkLoader loader(lpk_path, options.config_path, options.verbose,
                     options.allow_manual_fileid);
    loader.extract(output_dir);
    return 0;
}

}  // namespace lpk
