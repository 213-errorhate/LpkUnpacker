#pragma once

#include <filesystem>
#include <string>

namespace lpk {

struct UnpackOptions {
    std::filesystem::path config_path;
    bool verbose = false;
    bool allow_manual_fileid = true;
};

enum class SpineExport { CompositeAndCharacter, Composite, Separate };

struct SpineStandardizeOptions {
    bool verbose = false;
    SpineExport layout = SpineExport::CompositeAndCharacter;
};

struct Live2DStandardizeOptions {
    bool verbose = false;
};

int unpack(const std::filesystem::path& lpk_path,
           const std::filesystem::path& output_dir,
           const UnpackOptions& options);

int standardize_spine(const std::filesystem::path& input_path,
                      const std::filesystem::path& output_path,
                      const SpineStandardizeOptions& options);

int standardize_live2d(const std::filesystem::path& input_path,
                       const std::filesystem::path& output_path,
                       const Live2DStandardizeOptions& options);

}  // namespace lpk
