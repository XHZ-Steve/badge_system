#include "printpreviewdialog.h"
#include "badgeprintgeometry.h"

#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPrinterInfo>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <functional>
#include <utility>

namespace {
constexpr qreal A4_W_MM = 210.0;
constexpr qreal A4_H_MM = 297.0;
constexpr qreal PREVIEW_SCALE = 2.0;
}

// ---- A4 纸预览区 (可拖拽胸卡) ----
class PrintPreviewWidget : public QWidget {
public:
    explicit PrintPreviewWidget(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setFixedSize(int(A4_W_MM * PREVIEW_SCALE), int(A4_H_MM * PREVIEW_SCALE));
        setMouseTracking(true);
        // 默认中置靠上
        m_xMm = (A4_W_MM - m_cardSize.width()) / 2.0;
        m_yMm = 5.0;
    }

    void setCardImage(const QImage &img) { m_cardImage = img; update(); }
    void setCardSize(const QSizeF &size) { m_cardSize = size; update(); }
    void setPrintableArea(const QRectF &area) { m_printable = area; update(); }
    QRectF printableArea() const { return m_printable; }

    void setOffsetMm(qreal xMm, qreal yMm)
    {
        m_xMm = qBound(0.0, xMm, A4_W_MM - m_cardSize.width());
        m_yMm = qBound(0.0, yMm, A4_H_MM - m_cardSize.height());
        update();
    }

    qreal offsetXMm() const { return m_xMm; }
    qreal offsetYMm() const { return m_yMm; }

    void setOffsetCallback(std::function<void(qreal, qreal)> cb) { m_cb = std::move(cb); }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        // A4 纸: 白色背景 + 灰边框
        QRectF paper(0.5, 0.5, A4_W_MM * PREVIEW_SCALE - 1, A4_H_MM * PREVIEW_SCALE - 1);
        p.fillRect(paper, Qt::white);
        QPen pen(QColor(180, 180, 180));
        pen.setWidth(1);
        p.setPen(pen);
        p.drawRect(paper);
        if (m_printable.isValid()) {
            p.setPen(QPen(QColor(145, 145, 145), 1, Qt::DotLine));
            p.drawRect(QRectF(m_printable.topLeft() * PREVIEW_SCALE, m_printable.size() * PREVIEW_SCALE));
        }

        // 画胸卡
        if (!m_cardImage.isNull()) {
            QRectF cardRect(m_xMm * PREVIEW_SCALE, m_yMm * PREVIEW_SCALE,
                            m_cardSize.width() * PREVIEW_SCALE, m_cardSize.height() * PREVIEW_SCALE);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(cardRect, m_cardImage);
            // 胸卡边框
            p.setPen(QPen(QColor(0, 120, 215), 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(cardRect);
        }

        // 标尺刻度 (mm)
        p.setPen(QPen(QColor(200, 200, 200), 1));
        p.setFont(QFont(QStringLiteral("Arial"), 6));
        for (int mm = 0; mm <= int(A4_W_MM); mm += 50) {
            qreal x = mm * PREVIEW_SCALE;
            p.drawLine(QPointF(x, 0), QPointF(x, 8));
            p.drawText(QRectF(x - 15, 8, 30, 12), Qt::AlignCenter, QString::number(mm));
        }
        for (int mm = 0; mm <= int(A4_H_MM); mm += 50) {
            qreal y = mm * PREVIEW_SCALE;
            p.drawLine(QPointF(0, y), QPointF(8, y));
            p.drawText(QRectF(8, y - 6, 30, 12), Qt::AlignLeft, QString::number(mm));
        }
    }

    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton) return;
        QRectF cardRect(m_xMm * PREVIEW_SCALE, m_yMm * PREVIEW_SCALE,
                        m_cardSize.width() * PREVIEW_SCALE, m_cardSize.height() * PREVIEW_SCALE);
        if (cardRect.contains(e->pos())) {
            m_dragging = true;
            m_dragStart = e->pos();
            m_dragOrigX = m_xMm;
            m_dragOrigY = m_yMm;
            setCursor(Qt::SizeAllCursor);
        }
    }

    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (!m_dragging) return;
        qreal dxMm = (e->pos().x() - m_dragStart.x()) / PREVIEW_SCALE;
        qreal dyMm = (e->pos().y() - m_dragStart.y()) / PREVIEW_SCALE;
        setOffsetMm(m_dragOrigX + dxMm, m_dragOrigY + dyMm);
        if (m_cb) m_cb(m_xMm, m_yMm);
    }

    void mouseReleaseEvent(QMouseEvent *) override
    {
        m_dragging = false;
        setCursor(Qt::ArrowCursor);
    }

private:
    QImage m_cardImage;
    QSizeF m_cardSize = BadgePrintGeometry::defaultSize();
    QRectF m_printable;
    qreal m_xMm = 0, m_yMm = 0;
    QPointF m_dragStart;
    qreal m_dragOrigX = 0, m_dragOrigY = 0;
    bool m_dragging = false;
    std::function<void(qreal, qreal)> m_cb;
};

PrintPreviewDialog::PrintPreviewDialog(const QVector<QImage> &images, const QStringList &names,
                       QWidget *parent)
        : QDialog(parent), m_images(images), m_names(names)
    {
        setWindowTitle(QStringLiteral("打印预览 - A4 纸模拟"));
        setMinimumSize(720, 660);

        auto *root = new QHBoxLayout(this);

        // 左侧: A4 预览区 (可滚动)
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        m_preview = new PrintPreviewWidget;
        scroll->setWidget(m_preview);
        scroll->setMinimumWidth(440);
        root->addWidget(scroll, 1);

        // 右侧: 控制面板
        auto *panel = new QVBoxLayout;
        panel->setSpacing(8);

        // 学生导航
        auto *navBox = new QGroupBox(QStringLiteral("学生导航"));
        auto *navLay = new QHBoxLayout(navBox);
        auto *prevBtn = new QPushButton(QStringLiteral("<< 上一个"));
        m_nameLabel = new QLabel;
        m_nameLabel->setAlignment(Qt::AlignCenter);
        m_nameLabel->setStyleSheet(QStringLiteral("font-weight:bold;font-size:14px;"));
        auto *nextBtn = new QPushButton(QStringLiteral("下一个 >>"));
        navLay->addWidget(prevBtn);
        navLay->addWidget(m_nameLabel, 1);
        navLay->addWidget(nextBtn);
        panel->addWidget(navBox);

        // 打印位置
        auto *posBox = new QGroupBox(QStringLiteral("打印位置 (mm)"));
        auto *posLay = new QFormLayout(posBox);
        m_xSpin = new QDoubleSpinBox;
        m_xSpin->setRange(0.0, A4_W_MM - BadgePrintGeometry::defaultSize().width());
        m_xSpin->setDecimals(2);
        m_xSpin->setSuffix(QStringLiteral(" mm"));
        m_ySpin = new QDoubleSpinBox;
        m_ySpin->setRange(0.0, A4_H_MM - BadgePrintGeometry::defaultSize().height());
        m_ySpin->setDecimals(2);
        m_ySpin->setSuffix(QStringLiteral(" mm"));
        posLay->addRow(QStringLiteral("X 偏移:"), m_xSpin);
        posLay->addRow(QStringLiteral("Y 偏移:"), m_ySpin);

        auto *resetBtn = new QPushButton(QStringLiteral("重置为中置靠上"));
        posLay->addRow(resetBtn);
        panel->addWidget(posBox);

        // 打印设置
        auto *printerBox = new QGroupBox(QStringLiteral("打印设置"));
        auto *printerLay = new QFormLayout(printerBox);
        m_printerCombo = new QComboBox;
        QStringList printers = QPrinterInfo::availablePrinterNames();
        if (printers.isEmpty())
            m_printerCombo->addItem(QStringLiteral("(未检测到打印机)"));
        else
            m_printerCombo->addItems(printers);
        m_copiesSpin = new QSpinBox;
        m_copiesSpin->setRange(1, 999);
        m_copiesSpin->setValue(1);
        printerLay->addRow(QStringLiteral("打印机:"), m_printerCombo);
        m_cardSizeCombo = new QComboBox;
        m_cardSizeCombo->setObjectName(QStringLiteral("printCardSize"));
        m_cardSizeCombo->addItem(QStringLiteral("原版 70.1 × 105.1 mm"), BadgePrintGeometry::defaultSize());
        m_cardSizeCombo->addItem(QStringLiteral("CR80 竖版 54 × 85.6 mm"), QSizeF(54, 85.6));
        m_cardSizeCombo->addItem(QStringLiteral("CR80 横版 85.6 × 54 mm"), QSizeF(85.6, 54));
        m_cardSizeCombo->addItem(QStringLiteral("胸卡 70 × 100 mm"), QSizeF(70, 100));
        m_cardSizeCombo->addItem(QStringLiteral("胸卡 90 × 120 mm"), QSizeF(90, 120));
        m_cardSizeCombo->addItem(QStringLiteral("自定义"));
        printerLay->addRow(QStringLiteral("卡片尺寸:"), m_cardSizeCombo);
        m_cardWidth = new QDoubleSpinBox;
        m_cardHeight = new QDoubleSpinBox;
        m_cardWidth->setObjectName(QStringLiteral("printCardWidth"));
        m_cardHeight->setObjectName(QStringLiteral("printCardHeight"));
        for (auto *dimension : {m_cardWidth, m_cardHeight}) {
            dimension->setDecimals(2);
            dimension->setSuffix(QStringLiteral(" mm"));
        }
        m_cardWidth->setRange(10, A4_W_MM);
        m_cardHeight->setRange(10, A4_H_MM);
        m_cardWidth->setValue(BadgePrintGeometry::defaultSize().width());
        m_cardHeight->setValue(BadgePrintGeometry::defaultSize().height());
        printerLay->addRow(QStringLiteral("宽度:"), m_cardWidth);
        printerLay->addRow(QStringLiteral("高度:"), m_cardHeight);
        printerLay->addRow(QStringLiteral("份数:"), m_copiesSpin);
        panel->addWidget(printerBox);

        // 读取上次使用的打印机
        {
            QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            QFile f(QDir(docDir).filePath(QStringLiteral("badge_system/app_settings.json")));
            if (f.open(QIODevice::ReadOnly)) {
                QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
                QString last = obj.value(QStringLiteral("last_printer")).toString();
                if (!last.isEmpty()) {
                    int idx = m_printerCombo->findText(last);
                    if (idx >= 0) m_printerCombo->setCurrentIndex(idx);
                }
            }
        }

        // 提示
        auto *tip = new QLabel;
        tip->setWordWrap(true);
        tip->setStyleSheet(QStringLiteral("color:#666;font-size:11px;"));
        panel->addWidget(tip);

        panel->addStretch();

        // 底部按钮
        auto *btnRow = new QHBoxLayout;
        auto *printBtn = new QPushButton(QStringLiteral("  打  印  "));
        printBtn->setStyleSheet(QStringLiteral("font-size:14px;font-weight:bold;padding:6px 24px;"));
        auto *closeBtn = new QPushButton(QStringLiteral("关闭"));
        const auto updateFit = [this, tip, printBtn] {
            const auto printable = m_preview->printableArea();
            const QRectF card(QPointF(offsetXMm(), offsetYMm()), cardSizeMm());
            const bool fits = printable.adjusted(-0.05, -0.05, 0.05, 0.05).contains(card);
            printBtn->setEnabled(fits);
            tip->setText(!printable.isValid() ? QStringLiteral("未检测到可用的打印区域")
                : !fits ? QStringLiteral("卡片超出虚线范围，请调整尺寸或位置。")
                        : QString());
            tip->setVisible(!tip->text().isEmpty());
        };
        btnRow->addStretch();
        btnRow->addWidget(printBtn);
        btnRow->addWidget(closeBtn);
        panel->addLayout(btnRow);

        root->addLayout(panel);

        // --- 连接 ---
        connect(prevBtn, &QPushButton::clicked, this, [this]{ showCard(m_curIdx - 1); });
        connect(nextBtn, &QPushButton::clicked, this, [this]{ showCard(m_curIdx + 1); });
        connect(m_xSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this, updateFit](double v){ m_preview->setOffsetMm(v, m_ySpin->value()); updateFit(); });
        connect(m_ySpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this,
            [this, updateFit](double v){ m_preview->setOffsetMm(m_xSpin->value(), v); updateFit(); });
        const auto syncSize = [this, updateFit] {
            const auto size = cardSizeMm();
            m_preview->setCardSize(size);
            m_xSpin->setMaximum(A4_W_MM - size.width());
            m_ySpin->setMaximum(A4_H_MM - size.height());
            m_preview->setOffsetMm(m_xSpin->value(), m_ySpin->value());
            updateFit();
        };
        const auto selectSize = [this, syncSize] {
            const auto size = m_cardSizeCombo->currentData().toSizeF();
            m_cardWidth->setEnabled(!size.isValid());
            m_cardHeight->setEnabled(!size.isValid());
            if (size.isValid()) {
                const QSignalBlocker width(m_cardWidth), height(m_cardHeight);
                m_cardWidth->setValue(size.width());
                m_cardHeight->setValue(size.height());
            }
            syncSize();
        };
        connect(m_cardSizeCombo, &QComboBox::currentIndexChanged, this, selectSize);
        connect(m_cardWidth, &QDoubleSpinBox::valueChanged, this, syncSize);
        connect(m_cardHeight, &QDoubleSpinBox::valueChanged, this, syncSize);
        const auto syncPrinter = [this, updateFit] {
            const QPrinterInfo info = QPrinterInfo::printerInfo(printerName());
            QRectF area;
            if (!info.isNull()) {
                QPrinter printer(info, QPrinter::HighResolution);
                BadgePrintGeometry::configure(printer, printerName());
                if (printer.pageLayout().pageSize().id() == QPageSize::A4)
                    area = BadgePrintGeometry::printableArea(printer);
            }
            m_preview->setPrintableArea(area);
            updateFit();
        };
        connect(m_printerCombo, &QComboBox::currentIndexChanged, this, syncPrinter);
        connect(resetBtn, &QPushButton::clicked, this, [this]{
            qreal cx = (A4_W_MM - cardSizeMm().width()) / 2.0;
            m_xSpin->setValue(cx);
            m_ySpin->setValue(qMax(5.0, m_preview->printableArea().top()));
        });
        connect(printBtn, &QPushButton::clicked, this, [this]{
            // 保存打印机选择 + 打印位置偏移量
            QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            QString path = QDir(docDir).filePath(QStringLiteral("badge_system/app_settings.json"));
            QJsonObject obj;
            QFile fIn(path);
            if (fIn.open(QIODevice::ReadOnly))
                obj = QJsonDocument::fromJson(fIn.readAll()).object();
            obj[QStringLiteral("last_printer")] = m_printerCombo->currentText();
            obj[QStringLiteral("last_print_x")] = m_xSpin->value();
            obj[QStringLiteral("last_print_y")] = m_ySpin->value();
            obj[QStringLiteral("last_card_width")] = cardSizeMm().width();
            obj[QStringLiteral("last_card_height")] = cardSizeMm().height();
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile fOut(path);
            if (fOut.open(QIODevice::WriteOnly))
                fOut.write(QJsonDocument(obj).toJson());
            accept();
        });
        connect(closeBtn, &QPushButton::clicked, this, &QDialog::reject);

        // 拖拽 → 回写 SpinBox
        m_preview->setOffsetCallback([this, updateFit](qreal xMm, qreal yMm){
            const QSignalBlocker x(m_xSpin), y(m_ySpin);
            m_xSpin->setValue(xMm);
            m_ySpin->setValue(yMm);
            m_preview->setOffsetMm(m_xSpin->value(), m_ySpin->value());
            updateFit();
        });

        // 初始化: 读取上次保存的打印位置, 没有则用默认中置靠上
        qreal defaultX = (A4_W_MM - cardSizeMm().width()) / 2.0;
        qreal defaultY = 5.0;
        {
            QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
            QFile f(QDir(docDir).filePath(QStringLiteral("badge_system/app_settings.json")));
            if (f.open(QIODevice::ReadOnly)) {
                QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
                const QSizeF saved(obj.value(QStringLiteral("last_card_width")).toDouble(),
                                   obj.value(QStringLiteral("last_card_height")).toDouble());
                if (saved.width() >= 10 && saved.height() >= 10) {
                    const int index = m_cardSizeCombo->findData(saved);
                    m_cardSizeCombo->setCurrentIndex(index >= 0 ? index : m_cardSizeCombo->count() - 1);
                    if (index < 0) {
                        m_cardWidth->setValue(saved.width());
                        m_cardHeight->setValue(saved.height());
                    }
                    defaultX = (A4_W_MM - cardSizeMm().width()) / 2.0;
                }
                if (obj.contains(QStringLiteral("last_print_x")))
                    defaultX = obj.value(QStringLiteral("last_print_x")).toDouble();
                if (obj.contains(QStringLiteral("last_print_y")))
                    defaultY = obj.value(QStringLiteral("last_print_y")).toDouble();
            }
        }
        m_xSpin->setValue(defaultX);
        m_ySpin->setValue(defaultY);
        selectSize();
        syncPrinter();
        showCard(0);
    }

void PrintPreviewDialog::showCard(int idx)
    {
        if (m_images.isEmpty()) return;
        m_curIdx = qBound(0, idx, m_images.size() - 1);
        m_preview->setCardImage(m_images[m_curIdx]);
        QString name = (m_curIdx < m_names.size()) ? m_names[m_curIdx] : QString();
        m_nameLabel->setText(QStringLiteral("[%1/%2] %3")
            .arg(m_curIdx + 1).arg(m_images.size()).arg(name));
    }

qreal PrintPreviewDialog::offsetXMm() const { return m_preview->offsetXMm(); }
qreal PrintPreviewDialog::offsetYMm() const { return m_preview->offsetYMm(); }
int PrintPreviewDialog::cardCount() const { return m_images.size(); }
QString PrintPreviewDialog::printerName() const { return m_printerCombo->currentText(); }
int PrintPreviewDialog::copies() const { return m_copiesSpin->value(); }
QSizeF PrintPreviewDialog::cardSizeMm() const { return {m_cardWidth->value(), m_cardHeight->value()}; }
