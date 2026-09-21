# 证明照片上传（Android）

这是登记端配套的极轻量局域网照片上传应用。打开应用后会广播查找登记端：

- 只发现一个登记端时自动连接。
- 发现多个登记端时弹出列表，由用户选择。
- 可调用系统相机拍照或从系统文件选择器选图。
- 上传前把图片缩放至最长边 1600 px，并压缩到 550 KB 以内。
- 不使用账号、云端、数据库、后台服务、AndroidX、Compose 或第三方网络库。

## 构建

可直接在 Android Studio 中打开本目录。当前仓库也提供无需下载 Gradle 依赖的 Windows 构建脚本：

```powershell
.\build-apk.ps1
```

脚本要求 Android SDK 36、Build Tools 36.1.0 和 JDK 17。输出位于：

`app/build/outputs/apk/debug/badge-proof-uploader-debug.apk`

## 网络

- UDP `17893`：发现登记端。
- TCP `17892`：优先使用的图片上传端口；占用时登记端自动改用空闲端口，并通过发现响应告知手机。
- Windows 首次运行登记端时，需要允许其访问专用网络。
