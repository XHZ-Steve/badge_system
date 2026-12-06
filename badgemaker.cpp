#include "badgemaker.h"
#include <QFile>
#include <QPainterPath>
#include <QPainter>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFontMetrics>
#include <QDir>
#include <QRegularExpression>
#include <QCoreApplication>
#include <QFileInfo>

// 按住宿/走读类型加载胸卡底图(背景图):
// 查找顺序: exe 旁 resources/ → 当前目录 resources/ → Qt 资源(:/resources/)
static QImage loadBoardingBg(const QString &boarding)
{
    QString name;
    if (boarding == QStringLiteral("住宿"))      name = QStringLiteral("住宿.jpg");
    else if (boarding == QStringLiteral("走读")) name = QStringLiteral("走读.jpg");
    else if (boarding == QStringLiteral("空白")) name = QStringLiteral("空白.png");
    if (name.isEmpty()) return QImage();
    QString p1 = QCoreApplication::applicationDirPath() + QStringLiteral("/resources/") + name;
    if (QFileInfo::exists(p1)) return QImage(p1);
    QString p2 = QStringLiteral("resources/") + name;
    if (QFileInfo::exists(p2)) return QImage(p2);
    // 嵌入式 Qt 资源 (编译进 exe, 部署时无需带 resources 文件夹)
    QString p3 = QStringLiteral(":/resources/") + name;
    if (QFileInfo::exists(p3)) return QImage(p3);
    return QImage();
}

BadgeMaker::BadgeMaker()
{
    // 使用白色模板 (不再加载 PSD 模板图片)
    m_tmpl = QImage(837, 1241, QImage::Format_ARGB32);
    m_tmpl.fill(Qt::white);
}

bool BadgeMaker::loadLayers(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QByteArray ba = f.readAll();
    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(ba, &err);
    if (err.error != QJsonParseError::NoError) return false;
    m_layers.clear();
    QJsonArray arr = doc.array();
    for (const QJsonValue &v : arr) {
        QJsonObject o = v.toObject();
        LayerInfo li;
        li.name = o.value("name").toString();
        li.left = o.value("left").toInt();
        li.top = o.value("top").toInt();
        li.width = o.value("width").toInt();
        li.height = o.value("height").toInt();
        m_layers.append(li);
    }
    return true;
}

// 左对齐绘制: (x, y) 为文字区域左上(像素坐标)
static QRect drawLeftText(QPainter &p, int x, int y, const QString &text,
                         const QString &family, int pixelSize, bool bold)
{
    if (text.isEmpty()) return {};
    QFont f(family);
    f.setPixelSize(pixelSize);
    if (bold) f.setBold(true);
    p.setFont(f);
    const QFontMetrics metrics(f);
    const QPoint origin(x, y + metrics.ascent());
    p.drawText(origin, text);
    return metrics.boundingRect(text).translated(origin);
}

// 居中对齐绘制: (cx, cy) 为文字区域中心
static QRect drawCenteredAtPoint(QPainter &p, int cx, int cy, const QString &text,
                                const QString &family, int pixelSize, bool bold)
{
    if (text.isEmpty()) return {};
    QFont f(family);
    f.setPixelSize(pixelSize);
    if (bold) f.setBold(true);
    p.setFont(f);
    QFontMetrics fm(f);
    QRect br = fm.boundingRect(text);
    int x = cx - br.center().x();
    int y = cy + fm.ascent() / 2 - fm.descent() / 2;
    p.drawText(QPoint(x, y), text);
    return br.translated(x, y);
}

// 水平居中一行: 行基线 y, 可选前缀 + 值
static void drawField(QPainter &p, int cx, int y, const QString &label, const QString &value,
                      const QString &family, int pixelSize, bool withLabel)
{
    QString text = withLabel ? QStringLiteral("%1%2").arg(label, value) : value;
    if (text.isEmpty()) return;
    QFont f(family);
    f.setPixelSize(pixelSize);
    p.setFont(f);
    QFontMetrics fm(f);
    QRect br = fm.boundingRect(text);
    int x = cx - br.center().x();
    int yy = y + fm.ascent();
    p.drawText(QPoint(x, yy), text);
}

// 圆角裁切照片
static QImage roundImage(const QImage &src, int r)
{
    if (src.isNull()) return QImage();
    QImage out(src.size(), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addRoundedRect(0, 0, src.width(), src.height(), r, r);
    p.setClipPath(path);
    p.drawImage(0, 0, src);
    return out;
}

QImage BadgeMaker::makeBadge(const Student &s, const QString &photoDir,
                             bool withBackground, bool withPhoto, QList<BadgeElementBounds> *elements) const
{
    const BadgeLayout &L = m_layout;
    if (elements) elements->clear();
    const auto record = [elements](BadgeElement element, const QRect &rect) {
        if (elements && !rect.isEmpty()) elements->append({element, rect});
    };
    QImage base;
    if (!m_tmpl.isNull())
        base = m_tmpl.scaled(L.canvasW, L.canvasH, Qt::IgnoreAspectRatio,
                             Qt::SmoothTransformation).convertToFormat(QImage::Format_ARGB32);
    else {
        base = QImage(L.canvasW, L.canvasH, QImage::Format_ARGB32);
        base.fill(L.bgColor);
    }
    if (withBackground) {
        record(BadgeElement::Background, QRect(L.bgX, L.bgY, L.bgW, L.bgH));
        // 底图: 按版面预览背景模式 + 学生住宿/走读类型选择背景图(替换白色模板)
        // 0=自适应(按学生类型) 1=空白(用白色模板) 2=强制走读 3=强制住宿
        QString boarding;
        if (m_bgMode == 1) boarding = QStringLiteral("空白");
        else if (m_bgMode == 2) boarding = QStringLiteral("走读");
        else if (m_bgMode == 3) boarding = QStringLiteral("住宿");
        else boarding = s.boarding;                              // 自适应
        if (!boarding.isEmpty()) {
            QImage bg = loadBoardingBg(boarding);
            if (!bg.isNull()) {
                QPainter backgroundPainter(&base);
                backgroundPainter.setRenderHint(QPainter::SmoothPixmapTransform);
                backgroundPainter.drawImage(QRect(L.bgX, L.bgY,
                                                   qMax(1, L.bgW), qMax(1, L.bgH)), bg);
            }
        }
    }

    QImage img = base;
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);

    // 白色模板, 无需擦除文字图层

    // ---- 第2步: 绘制照片 ----
    if (withPhoto && L.photoW > 0 && L.photoH > 0) {
        // 查找照片
        QString photoPath;
        auto tryExt = [&](const QString &stem) {
            for (const QString &ext : {".jpg", ".jpeg", ".png", ".JPG", ".PNG", ".bmp", ".BMP"}) {
                QString fp = QDir(photoDir).filePath(stem + ext);
                if (QFileInfo::exists(fp)) { photoPath = fp; return; }
            }
        };
        if (!s.photoPath.isEmpty() && QFileInfo::exists(s.photoPath))
            photoPath = s.photoPath;
        else if (!photoDir.isEmpty()) {
            tryExt(s.name);
            if (photoPath.isEmpty()) tryExt(QStringLiteral("%1_%2").arg(s.className, s.name));
        }

        if (!photoPath.isEmpty()) {
            QImage ph(photoPath);
            if (!ph.isNull()) {
                QImage scaled = ph.scaled(L.photoW, L.photoH,
                                          Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                int x = (scaled.width() - L.photoW) / 2;
                int y = (scaled.height() - L.photoH) / 2;
                QImage cropped = scaled.copy(x, y, L.photoW, L.photoH);
                QImage rounded = roundImage(cropped, 16);
                p.drawImage(L.photoX, L.photoY, rounded);
                record(BadgeElement::Photo, QRect(L.photoX, L.photoY, L.photoW, L.photoH));
            }
        }
        // 找不到照片时不覆盖模板, 保持模板原样
    }

    // ---- 第3步: 按用户指定的精确坐标绘制文字 ----
    p.setPen(L.textColor);

    // 专业部: (295, 965) 左对齐
    record(BadgeElement::Department, drawLeftText(p, L.deptX, L.deptY, s.department,
                 L.fontFamily, L.deptSize, true));

    // 班级: (702, 965) 左对齐
    record(BadgeElement::Class, drawLeftText(p, L.classX, L.classY, s.className,
                 L.fontFamily, L.classSize, true));

    // 姓名: (280, 1052) 居中对齐 (以该点为中心)
    record(BadgeElement::Name, drawCenteredAtPoint(p, L.nameX, L.nameY, s.name,
                        L.fontFamily, L.nameSize, true));

    p.end();
    return img;
}
