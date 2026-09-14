# LpkUnpacker C++ CLI

无 GUI 的 LPK 解包命令行工具，逻辑移植自 `LpkUnpacker-1.0.0` 的 Python 版本。

项目同时包含一个 C++/Win32 的 `LpkUnpackerGUI`，界面布局和交互风格参照 Python 版的 `ExtractorPage`：文件选择、拖放、进度条和日志面板。

## GUI

直接运行：

```powershell
.\build\LpkUnpackerGUI.exe
```

或通过 VS 解决方案运行 `LpkUnpackerGUI` 项目。

## 用法

```text
LpkUnpacker [options] <target.lpk> <output_dir>
LpkUnpacker -s <model_dir_or_model.json> [standard_dir]
LpkUnpacker -l <model_dir_or_model.json> [standard_dir]

Options:
  -c, --config <config.json>  Required for Steam workshop STM_1_0 packs.
  -s, --standardize-spine     Standardize Live2DViewerEX Spine output.
  -l, --standardize-live2d    Standardize Live2DViewerEX Live2D output.
  -o, --output <dir>          Standardized output directory (optional).
  -v, --verbosity             Increase output verbosity.
  -h, --help                  Show this help.
```

示例：

```powershell
.\build\lpk_unpacker_cli.exe -c config.json model.lpk output
.\build\lpk_unpacker_cli.exe -s "output\model"
.\build\lpk_unpacker_cli.exe -l "output\model"
```

## 构建

Visual Studio 可直接打开 `LpkUnpacker.sln` 构建。也可用 CMake：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

构建后会生成：

- `build/Release/LpkUnpacker.exe`：命令行版本
- `build/Release/LpkUnpackerGUI.exe`：GUI 版本

## 依赖

- `third_party/nlohmann/json.hpp`
- `third_party/miniz/miniz.c` 与 `third_party/miniz/miniz.h`
- `src/md5.cpp` 提供 MD5 实现
