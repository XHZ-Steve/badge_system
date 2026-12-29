# 胸卡登记（Android）

原生 Android 局域网直连登记应用，通过非 HTTP 协议与电脑管理端通信，无需配置 HTTPS 证书。支持自动发现管理端、实时人脸识别、前后置镜头切换与镜像预览、选择补办/变更原因、按需拍摄证明、选择配件并提交登记任务。

## 使用要求

- 手机与电脑管理端位于同一局域网。
- 管理端已开启监听并完成人脸组件配置及照片索引（详见 [人脸登记安装说明](../docs/face-registration.md)）。
- 首次使用时允许应用访问摄像头。

打开应用后会自动发现局域网内的管理端；发现单个目标时可直接连接，发现多个时可手动选择。

## 局域网通信协议

- **UDP `17893`**：局域网自动发现广播。
- **TCP `17896`**：使用 `BMG2` 二进制长度前缀 JSON 帧通信，不走 HTTP。

## 构建

可直接在 Android Studio 中打开本目录，或运行：

```powershell
.\build-apk.ps1
```

脚本要求 Android SDK 36、Build Tools 36.1.0 和 JDK 17。输出位于：

`app/build/outputs/apk/debug/badge-proof-uploader-debug.apk`
