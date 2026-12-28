# “证好办”人员信息管理系统（BadgeSystem）v3.0.0

> **开源与免费声明**
>
> 本软件（“证好办”人员信息管理系统 / BadgeSystem）**完全开源、完全免费**，任何人都可以免费使用、学习、修改与传播（须遵循 [GNU General Public License v3.0 (GPL-3.0)](LICENSE) 协议）。
> **坚决反对任何形式的私自闭源、违规打包或剥离开源声明的闭源行为。**

“证好办”是一套面向学校与机构的胸卡制作与人员信息管理系统，覆盖人员档案管理、局域网多端协同登记、本地人脸快速识别、胸卡排版打印及移动端拍照上传等完整工作流。

## v3.0.0 核心特性

- **双角色桌面客户端（Qt 6 / C++17）**
  - 支持「管理端」与「登记端」双角色运行，界面采用统一现代设计语言，支持亮色 / 暗色主题并在同机实例间实时同步。
  - 提供类 VSCode 命令面板（`Ctrl+Shift+P` / `F1`）、全局快捷键体系、三档动画预设（完全动画 / 更少动画 / 关闭动画）、自适应等高设置页与滚动渐入操作日志视图。
- **人员管理与历史版本管理**
  - 支持批量导入 Excel / CSV 花名册与照片归档导入，提供多条件正则 / 多词筛选、`Ctrl` / `Shift` 表格多选（含按住 `Ctrl` 滑动选择）。
  - 内置数据库历史快照、自动备份与版本回溯功能，防止误操作导致数据丢失。
- **胸卡制作与灵活打印**
  - 所见即所得胸卡预览与悬浮版面参数面板，调整单个参数时支持透视隐藏其余控件以清晰观察排版变化。
  - 取消打印安全边限制，支持自定义 X / Y 偏移（含 0 与负值）以适配各类物理打印机。
- **局域网协同与安全连接**
  - 登记端支持 UDP 自动嗅探管理端 IP 并通过下拉列表选择，无需每次手动输入地址。
  - 管理端可选开启「客户端连接二次确认」，通过双端核对相同 6 位识别码确认连接，保障局域网协作安全。
- **本地人脸识别快速登记**
  - 基于 OpenCV YuNet + SFace，照片特征索引与实时识别均在本地离线完成，详见 [人脸登记安装说明](docs/face-registration.md)。
- **移动端登记与证明上传**
  - 提供原生 Android 局域网直连应用（`android-proof-uploader/`），支持局域网自动发现、实时人脸识别、前后置镜头镜像切换与证明拍照提交。
  - 同时保留局域网 HTTPS 网页登记入口（详见下文）。

## 项目目录结构

```text
badge_system/
├── src/
│   ├── main.cpp              # 程序入口
│   ├── core/                 # 领域模型、数据库、导入导出、筛选与胸卡渲染
│   ├── network/              # 局域网通信、自动发现、任务协议与二维码链路
│   └── ui/
│       ├── mainwindow/       # 主窗口与各工作区页面
│       ├── widgets/          # 通用控件、表格委托、命令面板、操作日志与 UiKit
│       └── dialogs/          # 弹窗（人员编辑、打印预览、角色选择、二维码打印）
├── resources/                # 图标、SVG、背景模板、网页登记页与 .qrc/.rc
├── tests/                    # CTest 单元测试与集成测试
├── tools/                    # 人脸组件配置、图标生成与 Windows 打包脚本
├── docs/                     # 使用与安装文档
├── android-proof-uploader/   # 原生 Android 移动端登记应用
└── third_party/              # 第三方依赖（qrcodegen）
```

## 局域网网页登记

管理端开启监听后，在「打印任务」页复制登记地址，端口为 TCP `17894`。手机与管理端需在同一局域网，管理端须先安装人脸组件并完成照片索引，见 [人脸登记安装说明](docs/face-registration.md)。

手机浏览器需要可信 HTTPS 才能在页面中打开摄像头。在安装 OpenSSL 的管理端电脑上运行以下命令（将示例目录与 IP 替换为管理端「设置」中的数据库目录和局域网地址）：

```powershell
powershell -ExecutionPolicy Bypass -File tools/setup-web-camera.ps1 -DatabaseDirectory "D:\胸卡数据" -LanAddress 192.168.111.19
```

将数据目录下的 `web-tls/BadgeRegistrationCA.cer` 安装为登记设备信任的证书（iOS 若提示还需启用完全信任），仅分发 `.cer` 公共证书。重启管理端监听后，使用手机访问 `https://<局域网 IP>:17894/`（也可通过 `http://<局域网 IP>:17895/` 自动跳转）。防火墙需允许专用网络 TCP `17894`（使用跳转入口时还需允许 `17895`）。

## 构建与打包

### 桌面端（Windows x64）

环境要求：Qt 6（Widgets / Sql / Gui / PrintSupport / Concurrent / Network / Multimedia / MultimediaWidgets / HttpServer）、CMake ≥ 3.16、Ninja、MinGW 13.1、ZLIB。

```powershell
cmake -B build-codex -G Ninja
cmake --build build-codex -j 4
ctest --test-dir build-codex --output-on-failure
```

### 打包 Windows 便携版与安装程序

在已安装人脸组件（`face-runtime`、`face-models`）的构建目录上运行：

```powershell
& build-codex/face-runtime/Scripts/python.exe tools/package-windows-portable.py build-codex
& build-codex/face-runtime/Scripts/python.exe tools/package-windows-installer.py build-codex
```

### Android 移动端

环境要求：Android SDK 36、Build Tools 36.1.0、JDK 17。

```powershell
cd android-proof-uploader
.\build-apk.ps1
```

## 开源许可证

本项目基于 [GNU General Public License v3.0 (GPL-3.0)](LICENSE) 协议开源。

- 任何人均可免费使用、复制、修改与再分发本项目及其衍生作品。
- 任何基于本项目的再分发或修改版本均须继续以 GPL-3.0 协议开放源代码并保留原作者版权与许可证声明。
- 本项目坚决反对任何未经许可的私自闭源行为。
