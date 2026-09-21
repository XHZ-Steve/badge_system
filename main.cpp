#include "mainwindow.h"
#include <QApplication>
#include <QFileInfo>
#include <QDir>
#include <QTimer>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    a.setApplicationName(QStringLiteral("BadgeSystem"));
    a.setOrganizationName(QStringLiteral("BadgeMaker"));
    a.setWindowIcon(QIcon(QStringLiteral(":/resources/app-icon/badge-system-icon.png")));
    MainWindow w;
    if (!w.startupAllowed()) return 0;
    w.show();

    // 自动化 UI 验收入口：正常启动不受影响；仅在显式设置环境变量时截图并退出。
    const QString previewPath = qEnvironmentVariable("BADGE_UI_PREVIEW_PATH").trimmed();
    if (!previewPath.isEmpty()) {
        QTimer::singleShot(700, &w, [&a, &w, previewPath]{
            QDir().mkpath(QFileInfo(previewPath).absolutePath());
            QWidget *target = QApplication::activeModalWidget();
            (target ? target : static_cast<QWidget*>(&w))->grab().save(previewPath);
            a.quit();
        });
    }
    return a.exec();
}
