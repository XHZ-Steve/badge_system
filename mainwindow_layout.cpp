#include "mainwindow.h"
#include "appsettingsfile.h"
#include "badgepreviewwidgets.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QVBoxLayout>

static QString layoutPresetsPath()
{
    QString docDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QDir(docDir).filePath(QStringLiteral("badge_system/layout_presets.json"));
}

QString MainWindow::readLastLayoutPreset() const
{
    return AppSettingsFile::read(AppSettingsFile::path()).value(QStringLiteral("last_layout_preset")).toString();
}

void MainWindow::writeLastLayoutPreset(const QString &name) const
{
    AppSettingsFile::update(AppSettingsFile::path(), {{QStringLiteral("last_layout_preset"), name}});
}

void MainWindow::restoreWorkingLayout()
{
    refreshLayoutPresets();
    const QJsonObject settings = AppSettingsFile::read(AppSettingsFile::path());
    const QSizeF legacySize(settings.value(QStringLiteral("last_card_width")).toDouble(),
                            settings.value(QStringLiteral("last_card_height")).toDouble());
    if (BadgeCardSize::isValid(legacySize)) {
        BadgeLayout layout = m_maker.layout();
        layout.cardSizeMm = legacySize;
        m_maker.setLayout(layout);
        syncCardSizeControls(legacySize, settings.value(QStringLiteral("last_card_custom")).toBool());
    }
    const int preset = m_layoutPresetCombo->findText(settings.value(QStringLiteral("last_layout_preset")).toString());
    if (preset >= 0) m_layoutPresetCombo->setCurrentIndex(preset);
    if (!applyLayoutSettings(settings.value(QStringLiteral("working_badge_layout")).toObject()) && preset >= 0)
        onLoadLayoutPreset();
    m_layoutSnapshot = currentLayoutSettings();

    m_layoutSaveTimer.setSingleShot(true);
    m_layoutSaveTimer.setInterval(450);
    connect(&m_layoutSaveTimer, &QTimer::timeout, this, &MainWindow::saveWorkingLayout);
}

void MainWindow::syncCardSizeControls(const QSizeF &size, bool custom)
{
    const QSignalBlocker presetBlock(m_cardSizeCombo), widthBlock(m_cardWidthEdit), heightBlock(m_cardHeightEdit);
    const int preset = custom ? -1 : m_cardSizeCombo->findData(size);
    m_cardSizeCombo->setCurrentIndex(preset >= 0 ? preset : m_cardSizeCombo->count() - 1);
    m_cardWidthEdit->setValue(size.width());
    m_cardHeightEdit->setValue(size.height());
    m_cardWidthEdit->setReadOnly(preset >= 0);
    m_cardHeightEdit->setReadOnly(preset >= 0);
    m_cardWidthEdit->setButtonSymbols(preset >= 0 ? QAbstractSpinBox::NoButtons : QAbstractSpinBox::UpDownArrows);
    m_cardHeightEdit->setButtonSymbols(m_cardWidthEdit->buttonSymbols());
}

void MainWindow::recordLayoutChange()
{
    const QJsonObject next = currentLayoutSettings();
    if (m_layoutSnapshot.isEmpty() || next == m_layoutSnapshot) return;
    constexpr int maxHistory = 100;
    if (m_layoutUndo.size() >= maxHistory) m_layoutUndo.removeFirst();
    m_layoutUndo.append(m_layoutSnapshot);
    m_layoutRedo.clear();
    m_layoutSnapshot = next;
    m_layoutSavePending = true;
    m_layoutSaveTimer.start();
}

void MainWindow::applyContextUndo(bool redo)
{
    if (!m_badgePreview || !m_badgePreview->hasFocus()) {
        if (redo) onRedoPersonnel();
        else onUndoPersonnel();
        return;
    }
    if (m_badgePreview->isDragging()) return;
    auto &from = redo ? m_layoutRedo : m_layoutUndo;
    auto &to = redo ? m_layoutUndo : m_layoutRedo;
    if (from.isEmpty()) {
        showTempStatus(redo ? QStringLiteral("没有可重做的画布变更") : QStringLiteral("没有可撤销的画布变更"));
        return;
    }

    const QJsonObject next = from.constLast();
    if (!applyLayoutSettings(next)) {
        showTempStatus(QStringLiteral("无法恢复画布版面"));
        return;
    }
    from.removeLast();
    to.append(m_layoutSnapshot);
    m_layoutSnapshot = currentLayoutSettings();
    m_layoutSavePending = true;
    m_layoutSaveTimer.start();
    showTempStatus(redo ? QStringLiteral("已重做画布变更") : QStringLiteral("已撤销画布变更"));
}

void MainWindow::saveWorkingLayout()
{
    if (!m_layoutSavePending || qEnvironmentVariableIsSet("BADGE_UI_PREVIEW_PATH")) return;
    m_layoutSavePending = !AppSettingsFile::update(AppSettingsFile::path(), {
        {QStringLiteral("working_badge_layout"), m_layoutSnapshot}
    });
    if (m_layoutSavePending)
        showTempStatus(QStringLiteral("胸卡版面自动保存失败"));
    else if (!m_statusResetTimer.isActive())
        showTempStatus(QStringLiteral("胸卡版面已自动保存"));
}

void MainWindow::refreshLayoutPresets()
{
    m_layoutPresetCombo->blockSignals(true);
    m_layoutPresetCombo->clear();
    QFile f(layoutPresetsPath());
    if (f.open(QIODevice::ReadOnly)) {
        QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();
        for (const QJsonValue &v : arr)
            m_layoutPresetCombo->addItem(v.toObject().value("name").toString());
    }
    m_layoutPresetCombo->blockSignals(false);
}

QJsonObject MainWindow::currentLayoutSettings(const QString &name) const
{
    const BadgeLayout &layout = m_maker.layout();
    QJsonObject obj;
    if (!name.isEmpty()) obj[QStringLiteral("name")] = name;
    obj[QStringLiteral("photoX")] = m_photoXEdit->value();
    obj[QStringLiteral("photoY")] = m_photoYEdit->value();
    obj[QStringLiteral("photoW")] = m_photoWEdit->value();
    obj[QStringLiteral("photoH")] = m_photoHEdit->value();
    obj[QStringLiteral("deptX")] = m_deptXEdit->value();
    obj[QStringLiteral("deptY")] = m_deptYEdit->value();
    obj[QStringLiteral("classX")] = m_classXEdit->value();
    obj[QStringLiteral("classY")] = m_classYEdit->value();
    obj[QStringLiteral("nameX")] = m_nameXEdit->value();
    obj[QStringLiteral("nameY")] = m_nameYEdit->value();
    obj[QStringLiteral("nameSize")] = m_nameSizeEdit->value();
    obj[QStringLiteral("deptSize")] = m_deptSizeEdit->value();
    obj[QStringLiteral("classSize")] = layout.classSize;
    obj[QStringLiteral("cardWidthMm")] = layout.cardSizeMm.width();
    obj[QStringLiteral("cardHeightMm")] = layout.cardSizeMm.height();
    obj[QStringLiteral("cardCustom")] = !m_cardSizeCombo->currentData().isValid();
    obj[QStringLiteral("canvasW")] = layout.canvasW;
    obj[QStringLiteral("canvasH")] = layout.canvasH;
    obj[QStringLiteral("genderY")] = layout.genderY;
    obj[QStringLiteral("cohortY")] = layout.cohortY;
    obj[QStringLiteral("centerX")] = layout.centerX;
    obj[QStringLiteral("fieldSize")] = layout.fieldSize;
    obj[QStringLiteral("showLabels")] = layout.showLabels;
    obj[QStringLiteral("fontFamily")] = layout.fontFamily;
    obj[QStringLiteral("textColor")] = layout.textColor.name(QColor::HexArgb);
    obj[QStringLiteral("bgColor")] = layout.bgColor.name(QColor::HexArgb);
    obj[QStringLiteral("bgMode")] = m_maker.bgMode();
    return obj;
}

bool MainWindow::applyLayoutSettings(const QJsonObject &obj, QString *error)
{
    const QStringList required = {QStringLiteral("photoX"), QStringLiteral("photoY"),
                                  QStringLiteral("photoW"), QStringLiteral("photoH"),
                                  QStringLiteral("deptX"), QStringLiteral("deptY"),
                                  QStringLiteral("classX"), QStringLiteral("classY"),
                                  QStringLiteral("nameX"), QStringLiteral("nameY"),
                                  QStringLiteral("nameSize"), QStringLiteral("deptSize")};
    for (const QString &key : required) {
        if (!obj.value(key).isDouble()) {
            if (error) *error = QStringLiteral("版面码缺少或损坏字段：%1").arg(key);
            return false;
        }
    }
    const BadgeLayout defaults;
    const int canvasW = obj.value(QStringLiteral("canvasW")).toInt(defaults.canvasW);
    const int canvasH = obj.value(QStringLiteral("canvasH")).toInt(defaults.canvasH);
    if (canvasW < 100 || canvasW > 10000 || canvasH < 100 || canvasH > 10000) {
        if (error) *error = QStringLiteral("版面码中的画布尺寸超出有效范围。");
        return false;
    }
    BadgeLayout layout = m_maker.layout();
    const QJsonValue width = obj.value(QStringLiteral("cardWidthMm"));
    const QJsonValue height = obj.value(QStringLiteral("cardHeightMm"));
    if (!width.isUndefined() || !height.isUndefined()) {
        const QSizeF cardSize(width.toDouble(), height.toDouble());
        if (!BadgeCardSize::isValid(cardSize)) {
            if (error) *error = QStringLiteral("版面码中的卡片尺寸超出有效范围。");
            return false;
        }
        syncCardSizeControls(cardSize, obj.value(QStringLiteral("cardCustom")).toBool());
        layout.cardSizeMm = QSizeF(m_cardWidthEdit->value(), m_cardHeightEdit->value());
    }

    auto spin = [&obj](QSpinBox *widget, const char *key) {
        QSignalBlocker blocker(widget);
        widget->setValue(obj.value(QLatin1String(key)).toInt());
    };
    spin(m_photoXEdit, "photoX"); spin(m_photoYEdit, "photoY");
    spin(m_photoWEdit, "photoW"); spin(m_photoHEdit, "photoH");
    spin(m_deptXEdit, "deptX"); spin(m_deptYEdit, "deptY");
    spin(m_classXEdit, "classX"); spin(m_classYEdit, "classY");
    spin(m_nameXEdit, "nameX"); spin(m_nameYEdit, "nameY");
    spin(m_nameSizeEdit, "nameSize"); spin(m_deptSizeEdit, "deptSize");

    layout.canvasW = canvasW; layout.canvasH = canvasH;
    {
        const QSignalBlocker blocker(m_classSizeEdit);
        m_classSizeEdit->setValue(obj.value(QStringLiteral("classSize")).toInt(m_deptSizeEdit->value()));
        layout.classSize = m_classSizeEdit->value();
    }
    layout.genderY = obj.value(QStringLiteral("genderY")).toInt(layout.genderY);
    layout.cohortY = obj.value(QStringLiteral("cohortY")).toInt(layout.cohortY);
    layout.centerX = obj.value(QStringLiteral("centerX")).toInt(layout.centerX);
    layout.fieldSize = obj.value(QStringLiteral("fieldSize")).toInt(layout.fieldSize);
    layout.showLabels = obj.value(QStringLiteral("showLabels")).toBool(layout.showLabels);
    layout.fontFamily = obj.value(QStringLiteral("fontFamily")).toString(layout.fontFamily);
    const QColor textColor(obj.value(QStringLiteral("textColor")).toString());
    const QColor bgColor(obj.value(QStringLiteral("bgColor")).toString());
    if (textColor.isValid()) layout.textColor = textColor;
    if (bgColor.isValid()) layout.bgColor = bgColor;
    m_maker.setLayout(layout);
    const int bgMode = obj.value(QStringLiteral("bgMode")).toInt(m_maker.bgMode());
    if (bgMode >= BadgeMaker::BgAuto && bgMode <= BadgeMaker::BgBoard) {
        m_maker.setBgMode(bgMode);
        if (m_bgModeCombo) {
            QSignalBlocker blocker(m_bgModeCombo);
            const int index = m_bgModeCombo->findData(bgMode);
            if (index >= 0) m_bgModeCombo->setCurrentIndex(index);
        }
    }
    onLayoutChanged();
    return true;
}

void MainWindow::onSaveLayoutPreset()
{
    bool ok = false;
    QString name = QInputDialog::getText(this, QStringLiteral("保存版面方案"),
        QStringLiteral("方案名称:"), QLineEdit::Normal,
        m_layoutPresetCombo->currentText().isEmpty()
            ? QStringLiteral("方案%1").arg(m_layoutPresetCombo->count() + 1)
            : m_layoutPresetCombo->currentText(),
        &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    name = name.trimmed();

    // 读取已有方案
    QJsonArray presets;
    QFile f(layoutPresetsPath());
    if (f.open(QIODevice::ReadOnly))
        presets = QJsonDocument::fromJson(f.readAll()).array();

    QJsonObject obj = currentLayoutSettings(name);

    // 替换同名或追加
    bool found = false;
    for (int i = 0; i < presets.size(); ++i) {
        if (presets[i].toObject().value("name").toString() == name) {
            presets[i] = obj; found = true; break;
        }
    }
    if (!found) presets.append(obj);

    QDir().mkpath(QFileInfo(layoutPresetsPath()).absolutePath());
    const QByteArray data = QJsonDocument(presets).toJson();
    QSaveFile output(layoutPresetsPath());
    if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size() || !output.commit()) {
        showTempStatus(QStringLiteral("版面方案保存失败"));
        return;
    }
    refreshLayoutPresets();
    m_layoutPresetCombo->setCurrentText(name);
    writeLastLayoutPreset(name);
    logOperation(QStringLiteral("保存版面方案"), name);
    showTempStatus(QStringLiteral("版面方案已保存"));
}

void MainWindow::onLoadLayoutPreset()
{
    QString name = m_layoutPresetCombo->currentText();
    if (name.isEmpty()) return;

    QFile f(layoutPresetsPath());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonArray presets = QJsonDocument::fromJson(f.readAll()).array();
    QJsonObject obj;
    for (const QJsonValue &v : presets) {
        if (v.toObject().value("name").toString() == name) { obj = v.toObject(); break; }
    }
    if (obj.isEmpty()) return;

    QString error;
    if (!applyLayoutSettings(obj, &error)) {
        QMessageBox::warning(this, QStringLiteral("加载版面方案失败"), error);
        return;
    }
    if (!m_layoutSnapshot.isEmpty()) {
        recordLayoutChange();
        writeLastLayoutPreset(name);
        logOperation(QStringLiteral("加载版面方案"), name);
        showTempStatus(QStringLiteral("已加载版面方案"));
    }
}

void MainWindow::onDeleteLayoutPreset()
{
    QString name = m_layoutPresetCombo->currentText();
    if (name.isEmpty()) return;
    if (QMessageBox::question(this, QStringLiteral("确认"), QStringLiteral("删除方案 \"%1\"?").arg(name)) != QMessageBox::Yes) return;

    QFile f(layoutPresetsPath());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonArray presets = QJsonDocument::fromJson(f.readAll()).array();
    QJsonArray newArr;
    for (const QJsonValue &v : presets)
        if (v.toObject().value("name").toString() != name) newArr.append(v);

    f.close();
    const QByteArray data = QJsonDocument(newArr).toJson();
    QSaveFile output(layoutPresetsPath());
    if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size() || !output.commit()) {
        showTempStatus(QStringLiteral("版面方案删除失败"));
        return;
    }
    refreshLayoutPresets();
    // 如果删掉的就是上次记住的方案, 清空记忆
    if (readLastLayoutPreset() == name) writeLastLayoutPreset(QString());
    logOperation(QStringLiteral("删除版面方案"), name);
    showTempStatus(QStringLiteral("版面方案已删除"));
}

void MainWindow::onExportLayoutCode()
{
    QJsonObject envelope;
    envelope[QStringLiteral("kind")] = QStringLiteral("badge-layout");
    envelope[QStringLiteral("version")] = 1;
    envelope[QStringLiteral("layout")] = currentLayoutSettings();
    const QByteArray payload = QJsonDocument(envelope).toJson(QJsonDocument::Compact);
    const QString code = QStringLiteral("BGL1.")
        + QString::fromLatin1(payload.toBase64(QByteArray::Base64UrlEncoding
                                               | QByteArray::OmitTrailingEquals));

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("导出版面码"));
    dialog.resize(620, 230);
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel(QStringLiteral(
        "复制下面的版面码，在另一台客户端点击“导入码”即可应用相同版面。码中不包含人员或照片数据。"),
        &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *codeEdit = new QPlainTextEdit(code, &dialog);
    codeEdit->setReadOnly(true);
    codeEdit->setMaximumBlockCount(1);
    codeEdit->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    layout->addWidget(codeEdit, 1);
    auto *buttons = new QDialogButtonBox(&dialog);
    auto *copyButton = buttons->addButton(QStringLiteral("复制版面码"), QDialogButtonBox::ActionRole);
    auto *closeButton = buttons->addButton(QStringLiteral("关闭"), QDialogButtonBox::AcceptRole);
    layout->addWidget(buttons);
    bool copied = false;
    connect(copyButton, &QPushButton::clicked, &dialog, [code, codeEdit, &copied]() {
        QApplication::clipboard()->setText(code);
        codeEdit->selectAll();
        copied = true;
    });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
    logOperation(QStringLiteral("导出版面码"),
                 QStringLiteral("版本=1 字符数=%1").arg(code.size()));
    if (copied) showTempStatus(QStringLiteral("版面码已复制"));
}

void MainWindow::onImportLayoutCode()
{
    bool ok = false;
    QString code = QInputDialog::getMultiLineText(
        this, QStringLiteral("导入版面码"),
        QStringLiteral("粘贴以 BGL1. 开头的版面码："), QString(), &ok);
    if (!ok) return;
    code = code.trimmed();
    code.remove(QRegularExpression(QStringLiteral("\\s+")));
    if (!code.startsWith(QStringLiteral("BGL1.")) || code.size() > 12000) {
        QMessageBox::warning(this, QStringLiteral("导入版面码失败"),
                             QStringLiteral("版面码格式不正确或长度异常。"));
        return;
    }
    const QByteArray encoded = code.mid(5).toLatin1();
    const QByteArray payload = QByteArray::fromBase64(encoded, QByteArray::Base64UrlEncoding);
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    const QJsonObject envelope = document.object();
    if (parseError.error != QJsonParseError::NoError
        || envelope.value(QStringLiteral("kind")).toString() != QStringLiteral("badge-layout")
        || envelope.value(QStringLiteral("version")).toInt() != 1
        || !envelope.value(QStringLiteral("layout")).isObject()) {
        QMessageBox::warning(this, QStringLiteral("导入版面码失败"),
                             QStringLiteral("无法解析该版面码，可能已损坏或版本不受支持。"));
        return;
    }
    QString error;
    if (!applyLayoutSettings(envelope.value(QStringLiteral("layout")).toObject(), &error)) {
        QMessageBox::warning(this, QStringLiteral("导入版面码失败"), error);
        return;
    }
    recordLayoutChange();
    logOperation(QStringLiteral("导入版面码"), QStringLiteral("版本=1"));
    showTempStatus(QStringLiteral("版面码已应用"));
}
