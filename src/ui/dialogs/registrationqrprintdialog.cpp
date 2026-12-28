#include "registrationqrprintdialog.h"
#include "appsettingsfile.h"
#include "badgeprintgeometry.h"
#include "uikit.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPrinterInfo>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QtMath>

class RegistrationQrPaperPreview : public QWidget
{
public:
    explicit RegistrationQrPaperPreview(const RegistrationQr &code) : m_code(code)
    {
        setMinimumSize(250, 300);
        setAccessibleName(QStringLiteral("二维码打印纸张预览"));
    }

    void setPage(const QRectF &paper, const QRectF &printable, const QRectF &square)
    {
        m_paper = paper;
        m_printable = printable;
        m_square = square;
        update();
    }

    const RegistrationQr &code() const { return m_code; }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (!m_paper.isValid()) return;
        QPainter painter(this);
        painter.fillRect(rect(), palette().alternateBase());
        const QRectF viewport = QRectF(rect()).adjusted(12, 12, -12, -12);
        const qreal scale = qMin(viewport.width() / m_paper.width(), viewport.height() / m_paper.height());
        const QPointF origin = viewport.center() - m_paper.center() * scale;
        painter.translate(origin);
        painter.scale(scale, scale);
        painter.fillRect(m_paper, Qt::white);
        painter.setPen(QPen(QColor(190, 190, 190), 0));
        painter.drawRect(m_paper);
        painter.setClipRect(m_paper);
        if (m_printable.isValid()) {
            painter.setPen(QPen(QColor(155, 155, 155), 0, Qt::DashLine));
            painter.drawRect(m_printable);
        }
        drawRegistrationQr(painter, m_square, m_code);
    }

private:
    RegistrationQr m_code;
    QRectF m_paper;
    QRectF m_printable;
    QRectF m_square;
};

RegistrationQrPrintDialog::RegistrationQrPrintDialog(const RegistrationQr &code, QWidget *parent,
                                                     const QString &settingsPath)
    : QDialog(parent), m_printerChoice(new QComboBox), m_paper(new QComboBox),
      m_orientation(new QComboBox), m_size(new QDoubleSpinBox), m_left(new QDoubleSpinBox),
      m_top(new QDoubleSpinBox), m_copies(new QSpinBox), m_feedback(new QLabel),
      m_preview(new RegistrationQrPaperPreview(code)),
      m_settingsPath(settingsPath.isEmpty() ? AppSettingsFile::path() : settingsPath)
{
    setWindowTitle(QStringLiteral("打印登记二维码"));
    auto *root = new QVBoxLayout(this);
    auto *body = new QHBoxLayout;
    body->setSpacing(16);
    root->addLayout(body, 1);
    body->addWidget(m_preview, 1);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setVerticalSpacing(8);
    body->addLayout(form);

    m_printerChoice->addItems(QPrinterInfo::availablePrinterNames());
    m_printerChoice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_printerChoice->setMinimumContentsLength(20);
    const QJsonObject settings = AppSettingsFile::read(m_settingsPath)
                                     .value(QStringLiteral("registration_qr_print")).toObject();
    m_paperKey = settings.value(QStringLiteral("paper")).toString();
    const int savedPrinter = m_printerChoice->findText(settings.value(QStringLiteral("printer")).toString());
    const int defaultPrinter = savedPrinter >= 0 ? savedPrinter
        : m_printerChoice->findText(QPrinterInfo::defaultPrinterName());
    if (defaultPrinter >= 0) m_printerChoice->setCurrentIndex(defaultPrinter);
    if (m_printerChoice->count() == 0) {
        m_printerChoice->addItem(QStringLiteral("未检测到打印机"));
        m_printerChoice->setEnabled(false);
    }
    m_orientation->addItem(QStringLiteral("纵向"), QPageLayout::Portrait);
    m_orientation->addItem(QStringLiteral("横向"), QPageLayout::Landscape);
    m_orientation->setCurrentIndex(settings.value(QStringLiteral("landscape")).toBool() ? 1 : 0);
    for (auto *spin : {m_size, m_left, m_top}) {
        spin->setDecimals(1);
        spin->setSuffix(QStringLiteral(" mm"));
        spin->setRange(0, 10000);
    }
    m_size->setMinimum(10);
    m_size->setValue(settings.value(QStringLiteral("size")).toDouble(50));
    m_left->setValue(settings.value(QStringLiteral("left")).toDouble(15));
    m_top->setValue(settings.value(QStringLiteral("top")).toDouble(15));
    m_copies->setRange(1, 99);
    m_copies->setValue(settings.value(QStringLiteral("copies")).toInt(1));
    form->addRow(QStringLiteral("打印机"), m_printerChoice);
    form->addRow(QStringLiteral("纸张"), m_paper);
    form->addRow(QStringLiteral("方向"), m_orientation);
    form->addRow(QStringLiteral("二维码边长"), m_size);
    form->addRow(QStringLiteral("距纸张左侧"), m_left);
    form->addRow(QStringLiteral("距纸张顶部"), m_top);
    form->addRow(QStringLiteral("份数"), m_copies);
    m_feedback->setWordWrap(true);
    UiKit::setTone(m_feedback, QStringLiteral("warn"));
    form->addRow(m_feedback);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    m_printButton = buttons->addButton(QStringLiteral("打印"), QDialogButtonBox::ActionRole);
    UiKit::setButtonVariant(m_printButton, QStringLiteral("primary"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    m_printButton->setAutoDefault(false);
    root->addWidget(buttons);
    UiKit::polishDialog(this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_printButton, &QPushButton::clicked, this, &RegistrationQrPrintDialog::print);
    connect(m_printerChoice, &QComboBox::currentIndexChanged, this, &RegistrationQrPrintDialog::updatePaperChoices);
    for (auto *combo : {m_paper, m_orientation})
        connect(combo, &QComboBox::currentIndexChanged, this, &RegistrationQrPrintDialog::updatePreview);
    for (auto *spin : {m_size, m_left, m_top})
        connect(spin, &QDoubleSpinBox::valueChanged, this, &RegistrationQrPrintDialog::updatePreview);
    updatePaperChoices();

    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(450);
    connect(&m_saveTimer, &QTimer::timeout, this, &RegistrationQrPrintDialog::saveSettings);
    const auto scheduleSave = [this] { m_saveTimer.start(); };
    for (auto *combo : {m_printerChoice, m_paper, m_orientation})
        connect(combo, &QComboBox::currentIndexChanged, this, scheduleSave);
    for (auto *spin : {m_size, m_left, m_top})
        connect(spin, &QDoubleSpinBox::valueChanged, this, scheduleSave);
    connect(m_copies, &QSpinBox::valueChanged, this, scheduleSave);
}

void RegistrationQrPrintDialog::updatePaperChoices()
{
    const QSignalBlocker blocker(m_paper);
    const QString currentKey = m_paper->count() ? m_paper->currentData().value<QPageSize>().key() : m_paperKey;
    const auto info = QPrinterInfo::printerInfo(m_printerChoice->currentText());
    if (!info.isNull()) m_printer.setPrinterName(info.printerName());
    auto sizes = info.supportedPageSizes();
    const QPageSize defaultPaper = info.defaultPageSize().isValid() ? info.defaultPageSize() : QPageSize(QPageSize::A4);
    if (sizes.isEmpty()) sizes = {defaultPaper};
    m_paper->clear();
    int preferred = -1;
    int fallback = 0;
    for (const auto &page : sizes) {
        const int index = m_paper->count();
        m_paper->addItem(page.name(), QVariant::fromValue(page));
        if (page.key() == currentKey) preferred = index;
        if (page.key() == defaultPaper.key()) fallback = index;
    }
    m_paper->setCurrentIndex(preferred >= 0 ? preferred : fallback);
    updatePreview();
}

void RegistrationQrPrintDialog::saveSettings()
{
    QJsonObject settings = AppSettingsFile::read(m_settingsPath).value(QStringLiteral("registration_qr_print")).toObject();
    if (m_printerChoice->isEnabled()) {
        settings.insert(QStringLiteral("printer"), m_printerChoice->currentText());
        settings.insert(QStringLiteral("paper"), m_paper->currentData().value<QPageSize>().key());
    }
    settings.insert(QStringLiteral("landscape"), m_orientation->currentData().toInt() == QPageLayout::Landscape);
    settings.insert(QStringLiteral("size"), m_size->value());
    settings.insert(QStringLiteral("left"), m_left->value());
    settings.insert(QStringLiteral("top"), m_top->value());
    settings.insert(QStringLiteral("copies"), m_copies->value());
    if (!AppSettingsFile::update(m_settingsPath, {{QStringLiteral("registration_qr_print"), settings}}))
        emit operationStatus(QStringLiteral("二维码打印设置保存失败"));
}

void RegistrationQrPrintDialog::done(int result)
{
    if (m_saveTimer.isActive()) {
        m_saveTimer.stop();
        saveSettings();
    }
    QDialog::done(result);
}

QRectF RegistrationQrPrintDialog::qrArea() const
{
    const qreal side = m_size->value();
    return {m_left->value(), m_top->value(), side, side};
}

void RegistrationQrPrintDialog::updatePreview()
{
    const QPageSize paper = m_paper->currentData().value<QPageSize>();
    const auto orientation = QPageLayout::Orientation(m_orientation->currentData().toInt());
    QPageLayout requested(paper, orientation, {}, QPageLayout::Millimeter);
    requested.setMode(QPageLayout::FullPageMode);
    const bool validPrinter = m_printerChoice->isEnabled() && m_printer.isValid();
    m_pageAccepted = validPrinter && m_printer.setPageLayout(requested);
    m_printer.setFullPage(true);
    const QRectF printable = m_pageAccepted ? BadgePrintGeometry::printableArea(m_printer) : QRectF();
    m_preview->setPage(requested.fullRect(QPageLayout::Millimeter), printable, qrArea());
    const bool fits = m_pageAccepted && printable.adjusted(-0.01, -0.01, 0.01, 0.01).contains(qrArea());
    m_printButton->setEnabled(fits);
    m_feedback->setText(!validPrinter ? QStringLiteral("未检测到可用的打印机")
        : !m_pageAccepted ? QStringLiteral("打印机不支持当前纸张设置")
        : !fits ? QStringLiteral("二维码超出虚线范围，请调整大小或位置。") : QString());
    m_feedback->setVisible(!m_feedback->text().isEmpty());
}

void RegistrationQrPrintDialog::print()
{
    updatePreview();
    if (!m_printButton->isEnabled()) return;
    m_printer.setDocName(QStringLiteral("网页登记二维码"));
    m_printer.setCopyCount(1);
    QPainter painter;
    bool ok = painter.begin(&m_printer);
    if (ok) {
        const QRectF area = BadgePrintGeometry::deviceRect(qrArea().topLeft(), qrArea().size(), m_printer.resolution());
        for (int copy = 0; copy < m_copies->value(); ++copy) {
            if (copy > 0 && !m_printer.newPage()) { ok = false; break; }
            drawRegistrationQr(painter, area, m_preview->code());
        }
        ok = painter.end() && ok;
    }
    if (!ok || m_printer.printerState() == QPrinter::Error || m_printer.printerState() == QPrinter::Aborted) {
        m_feedback->setText(QStringLiteral("二维码打印失败，请检查打印机状态。"));
        m_feedback->show();
        emit operationStatus(QStringLiteral("二维码打印失败"));
        return;
    }
    emit operationStatus(QStringLiteral("登记二维码已发送到打印机"));
    accept();
}
