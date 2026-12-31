# LpkUnpacker

提供 Qt 6 中文桌面界面和命令行工具，支持 LPK 解包、Spine 和 Live2D 规范化。

## GUI

直接运行：

```powershell
.\build-qt\Release\LpkUnpackerGUI.exe
```

保留程序同目录下的 Qt DLL 和插件文件夹。拖入 LPK 时自动查找同目录的 config.json。解包完成后切换到对应规范化页面即可使用解包目录，也可直接拖入已解包的模型目录。手动指定的输出路径在切换页面时保留。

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
.\build-qt\Release\LpkUnpacker.exe -c config.json model.lpk output
.\build-qt\Release\LpkUnpacker.exe -s "output\model"
.\build-qt\Release\LpkUnpacker.exe -l "output\model"
```

当 Spine 主模型通过 `add_submodel` 组合背景或前景特效时，Qt 界面的「Spine 规范化」可以选择导出方式。

- **组合 + 单独人物**（默认）同时生成组合目录和独立人物目录，命令行也沿用此模式。
- **保留组合**仅生成 `modelN/composite/`，清单保留图层顺序与父子关系。需要支持该清单的加载器，不会合并成单个骨骼。
- **按图层分开**在 `modelN/separate/` 下为人物、背景、特效分别生成独立 Spine 目录，不生成组合清单。

切换方式会更新自动建议的目录。手动指定的目录保持不变，已有文件不会自动清理。

默认模式的目录结构如下。

- `modelN/composite/spine-composite.json`：组合模型清单，`layers` 按 `order` 记录背景、人物和前景资源。
- `modelN/composite/layers/`：组合模型的各个标准 Spine 图层。
- `modelN/character_only/`：只含人物主模型的标准 Spine 文件，可直接使用 `skeleton.atlas` 与 `skeleton.skel`（或 `skeleton.json`）加载。

没有 `add_submodel` 时保留完整模型。选择「按图层分开」后，单骨骼 Spine JSON 还会按插槽名尝试分组。可识别至少两组时，在 `separate/` 下输出 `character`、`background`、`effects` 中存在的组，并写入 `slot-groups.json` 供核对。

分组按名称推断，例如 BG、yugang 归入背景，FX、light、yumao 归入特效，未匹配的可绘制插槽归入人物。保留骨骼、插槽顺序、约束与裁切等依赖，通过筛选皮肤附件和相关动画轨道分离画面。各目录保留完整 Atlas 和贴图副本，未重新打包图片。二进制 .skel 不做内部插槽拆分。

Live2D 规范化会检查核心文件头，并分别处理 Cubism 2 `moc` 与 Cubism 3/4
`MOC3`。每个模型会输出：

- `complete/`：完整模型，包含动作引用的音频。
- `character_only/`：人物模型、贴图、动作、表情和物理，不包含音频引用。

Cubism 2 会生成标准的 `model.json`、`model.moc`、`.mtn` 和 `.exp.json`；
Cubism 3/4 会生成 `model3.json` 与 `model.moc3`。规范化不会在两种二进制
格式之间进行伪转换。

## 构建

Qt 版使用 CMake 和 Qt 6 Widgets、Concurrent。默认搜索项目下的 `.qt-sdk/6.8.3/msvc2022_64`，其他安装位置可传入 `-DCMAKE_PREFIX_PATH=你的Qt安装目录`。仅构建命令行工具可传入 `-DBUILD_GUI=OFF`。原有 `LpkUnpacker.sln` 保留 Win32 旧版界面。

```powershell
cmake -S . -B build-qt -G "Visual Studio 17 2022" -A x64
cmake --build build-qt --config Release
```

构建后会生成：

- `build-qt/Release/LpkUnpacker.exe`：命令行版本
- `build-qt/Release/LpkUnpackerGUI.exe`：Qt 版本

## 依赖

- `third_party/nlohmann/json.hpp`
- `third_party/miniz/miniz.c` 与 `third_party/miniz/miniz.h`
- `src/md5.cpp` 提供 MD5 实现
