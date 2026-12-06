# 人脸快速登记

在已安装 Python 3 的 Windows 电脑上，从项目目录执行：

```powershell
powershell -ExecutionPolicy Bypass -File tools/setup-face-registration.ps1 -AppDirectory build-codex-verify
```

`-AppDirectory` 指向包含 `BadgeSystem.exe` 的构建目录。脚本安装独立 Python 环境和 [OpenCV Zoo 模型](https://github.com/opencv/opencv_zoo/tree/48b10fa505aeb51fbd127fc60a5c660040e823b7/models)。安装需要联网，识别在本机运行。

1. 在管理端给人员档案关联清晰的单人正脸照片。
2. 在同一台电脑、同一数据目录启动登记端并连接本机管理端，在姓名旁点击 **人脸识别**。
3. 拍摄后确认候选姓名和班级，点击 **填入登记表**，再按原流程提交。

第一次使用会对目录中可用的人员照片生成特征，以后复用未变化的特征。照片更换、档案移除会在下次识别时反映到索引中。索引存放在管理端数据库旁的 `.face-index.json`，属于人脸特征数据，应和人员数据库使用相同的访问限制。可在识别结束后删除此文件，下次识别会重建。摄像头画面通过进程管道传递。

此功能用于辅助查找档案，使用者须核对候选，特别是同名或相似人员。照片模糊、非单人、无匹配或多个高分候选时可继续按姓名登记。跨电脑的登记端沿用原有姓名搜索流程。
