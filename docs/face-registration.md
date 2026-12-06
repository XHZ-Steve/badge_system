# 人脸快速登记

## 在其他 Windows 电脑使用

将 `BadgeSystem-portable-windows-x64.zip` 完整解压后运行 `BadgeSystem.exe`。包内的 `face-runtime/python.exe`、OpenCV、模型和运行库可以随目录移动。请在新电脑的设置中指定人员数据库目录，并确认人员档案关联的照片在新电脑可读。

从已编译并安装人脸组件的 `build-codex` 重新打包：

```powershell
& build-codex/face-runtime/Scripts/python.exe tools/package-windows-portable.py build-codex
```

## 开发电脑配置

在已安装 Python 3 的 Windows 电脑上，从项目目录执行：

```powershell
powershell -ExecutionPolicy Bypass -File tools/setup-face-registration.ps1 -AppDirectory build-codex
```

`-AppDirectory` 指向包含 `BadgeSystem.exe` 的构建目录。脚本安装独立 Python 环境和 [OpenCV Zoo 模型](https://github.com/opencv/opencv_zoo/tree/48b10fa505aeb51fbd127fc60a5c660040e823b7/models)。安装需要联网，识别在本机运行。

1. 在管理端给人员档案关联清晰的单人正脸照片。
2. 在同一台电脑、同一数据目录启动登记端并连接本机管理端，在姓名旁点击 **人脸识别**。
3. 面向摄像头。预览实时标出检测到的人脸，候选稳定后可点击 **填入登记表**，再按原流程提交。

实时预览难以匹配时，可点 **拍照识别** 获取相机静态照片，匹配成功后会短暂保留拍摄画面和候选供确认。

管理端启动和照片导入后会在后台检查索引。未变化的照片只检查文件元数据，新增或变更的照片才重新提取特征。登记端每次匹配使用本机索引和当前人员档案。首次建索引期间可继续使用其他功能。索引存放在管理端数据库旁的 `.face-index.json`，应和人员数据库使用相同的访问限制。可关闭程序后删除索引，下次启动管理端会重建。摄像头画面通过进程管道传递。

较长的索引检查会在管理端状态栏右侧显示已检查数和总数，悬停可查看复用、重新处理和跳过的数量。应用重启或升级后，只要数据目录及识别模型兼容、照片未变化，就直接复用缓存。

此功能用于辅助查找档案，使用者须核对候选，特别是同名或相似人员。照片模糊、非单人、无匹配或多个高分候选时可继续按姓名登记。跨电脑的登记端沿用原有姓名搜索流程。
