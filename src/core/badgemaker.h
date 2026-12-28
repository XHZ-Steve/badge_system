#ifndef BADGEMAKER_H
#define BADGEMAKER_H

#include <QImage>
#include <QPainter>
#include <QString>
#include <QVector>
#include "badgecardsize.h"
#include "student.h"

struct BadgeLayout {
    QSizeF cardSizeMm = BadgeCardSize::defaultSize();

    // 版面元素的坐标基准，独立于扫描图和输出分辨率。
    int canvasW = 837;
    int canvasH = 1241;

    // 照片位置
    int photoX = 268;
    int photoY = 80;
    int photoW = 300;
    int photoH = 400;

    // 用户指定的精确绘制坐标 (来自用户要求)
    int deptX = 295;        // 专业部 X (左对齐)
    int deptY = 965;        // 专业部 Y
    int deptSize = 32;

    int classX = 702;       // 班级 X (左对齐)
    int classY = 965;       // 班级 Y
    int classSize = 32;

    int nameX = 280;        // 姓名 X (居中对齐中心点)
    int nameY = 1052;       // 姓名 Y (居中对齐中心点)
    int nameSize = 40;

    int genderY = 700;      // 性别 Y
    int cohortY = 650;      // 届数 Y
    int centerX = 418;      // 胸卡水平中心线

    int fieldSize = 28;
    bool showLabels = true; // 显示"性别:"等前缀
    QString fontFamily = QStringLiteral("Microsoft YaHei");
    QColor textColor = QColor(0, 0, 0);
    QColor bgColor = QColor(255, 255, 255);
};

struct LayerInfo {
    QString name;
    int left = 0, top = 0, width = 0, height = 0;
};

enum class BadgeElement { Background, Photo, Department, Class, Name };

struct BadgeElementBounds {
    BadgeElement element;
    QRect rect;
};

struct BadgePreviewImage {
    QImage image;
    QList<BadgeElementBounds> elements;
    QSize layoutCoordinates;
};

class BadgeMaker
{
public:
    BadgeMaker();

    // 版面预览背景模式: 0=自适应(按学生住宿/走读) 1=空白 2=走读 3=住宿
    enum BgMode { BgAuto = 0, BgBlank = 1, BgDay = 2, BgBoard = 3 };
    void setBgMode(int mode) { m_bgMode = mode; }
    int bgMode() const { return m_bgMode; }

    const BadgeLayout &layout() const { return m_layout; }
    BadgeLayout &layoutRef() { return m_layout; }
    void setLayout(const BadgeLayout &L) { m_layout = L; }

    const QImage &templateImage() const { return m_tmpl; }
    void setTemplateImage(const QImage &img) { m_tmpl = img; }

    bool loadLayers(const QString &path);
    const QVector<LayerInfo> &layers() const { return m_layers; }

    // 用模板合成一张胸卡，photoDir 可选照片目录（在该目录下搜索 姓名.jpg/png 等）。
    // 背景与人员照片是两个独立预览层；打印、导出时都可分别关闭。
    QImage makeBadge(const Student &s, const QString &photoDir = QString(),
                     bool withBackground = true, bool withPhoto = true,
                     QList<BadgeElementBounds> *elements = nullptr) const;

private:
    QImage m_tmpl;
    QVector<LayerInfo> m_layers;
    BadgeLayout m_layout;
    int m_bgMode = 0; // 版面预览背景模式, 默认自适应
};

#endif
