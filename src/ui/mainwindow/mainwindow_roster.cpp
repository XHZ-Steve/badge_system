#include "mainwindow.h"
#include "xlsxreader.h"
#include "photoimporter.h"
#include "rosterimporter.h"
#include "rosterstaging.h"
#include "faceruntime.h"
#include "tablestatusdelegate.h"
#include "uikit.h"

#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixmap>
#include <QProcess>
#include <QRadioButton>
#include <QSplitter>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#ifdef Q_OS_WIN
#include <windows.h>
#include <shobjidl.h>
#endif
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QUrl>
#include <QtConcurrentRun>

namespace {

QString rosterDefaultDirectory()
{
    const QString besideExe = QDir(QCoreApplication::applicationDirPath())
                                  .filePath(QStringLiteral("resources/花名册"));
    if (QDir(besideExe).exists()) return besideExe;
    const QString source = QDir(QCoreApplication::applicationDirPath())
                               .filePath(QStringLiteral("../resources/花名册"));
    return QDir(source).exists() ? QDir(source).absolutePath()
                                 : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

QString formalIdentity(const Student &student)
{
    QString cohort = student.cohort.trimmed();
    cohort.remove(QRegularExpression(QStringLiteral("[届级年]$")));
    QString className = student.className.trimmed();
    if (!cohort.isEmpty() && className.startsWith(cohort)) className.remove(0, cohort.size());
    return cohort + QChar(0x1f) + className
           + QChar(0x1f) + student.name.trimmed();
}

struct PhotoReviewOverride
{
    // 0 = skip (default), 1 = replace conflictStudent, 2 = add as new, 100+i = link ambiguousTargets[i]
    int action = 0;
    bool hasManualGender = false;
    QString manualGender;
};

QMap<QString, PhotoFaceAnalysis> runAnalyzePhotos(
    QWidget *parent,
    const QString &dbPath,
    const QVector<ScannedPhoto> &scanned,
    bool *runtimeUsed,
    bool *genderAvailable,
    QString *genderMethod,
    QString *errorMessage)
{
    QMap<QString, PhotoFaceAnalysis> resultsMap;
    if (runtimeUsed) *runtimeUsed = false;
    if (genderAvailable) *genderAvailable = false;
    if (genderMethod) *genderMethod = QStringLiteral("none");
    if (errorMessage) errorMessage->clear();

    const FaceRuntime runtime = faceRuntime();
    if (scanned.isEmpty()) return resultsMap;
    if (!QFileInfo(dbPath).isFile()) {
        if (errorMessage) *errorMessage = QStringLiteral("未找到人员数据库");
        return resultsMap;
    }
    if (!runtime.ready()) {
        if (errorMessage) *errorMessage = QStringLiteral("未检测到人脸识别组件或模型文件");
        return resultsMap;
    }

    QJsonArray photoArray;
    for (const ScannedPhoto &p : scanned) {
        photoArray.append(QJsonObject{
            {QStringLiteral("path"), p.photoPath},
            {QStringLiteral("name"), p.name}
        });
    }

    QProgressDialog progress(QStringLiteral("正在准备人脸索引…"), QStringLiteral("跳过检测"),
                             0, qMax(1, scanned.size()), parent);
    progress.setWindowTitle(QStringLiteral("人脸查重与性别识别"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    progress.show();

    QProcess process;
    QEventLoop loop;
    QByteArray stdoutBuf;
    QByteArray stderrBuf;
    bool gotDone = false;
    bool finishedNormally = false;
    bool cancelled = false;
    bool failedToStart = false;
    QString scriptError;

    auto parseStdout = [&](const QByteArray &chunk) {
        stdoutBuf += chunk;
        qsizetype newline = -1;
        while ((newline = stdoutBuf.indexOf('\n')) >= 0) {
            const QByteArray line = stdoutBuf.left(newline).trimmed();
            stdoutBuf.remove(0, newline + 1);
            if (line.isEmpty()) continue;
            const QJsonObject obj = QJsonDocument::fromJson(line).object();
            const QString phase = obj.value(QStringLiteral("phase")).toString();
            if (phase == QStringLiteral("index")) {
                const int done = obj.value(QStringLiteral("progress")).toInt();
                const int total = obj.value(QStringLiteral("total")).toInt();
                progress.setRange(0, qMax(1, total));
                progress.setValue(done);
                progress.setLabelText(QStringLiteral("正在更新人脸与图片索引 %1 / %2…").arg(done).arg(total));
            } else if (phase == QStringLiteral("analyze")) {
                const int done = obj.value(QStringLiteral("progress")).toInt();
                const int total = obj.value(QStringLiteral("total")).toInt();
                progress.setRange(0, qMax(1, total));
                progress.setValue(done);
                progress.setLabelText(QStringLiteral("正在查重与性别识别 %1 / %2…").arg(done).arg(total));
            } else if (obj.value(QStringLiteral("done")).toBool()) {
                gotDone = true;
                if (genderAvailable)
                    *genderAvailable = obj.value(QStringLiteral("gender_available")).toBool();
                if (genderMethod)
                    *genderMethod = obj.value(QStringLiteral("gender_method")).toString();
                const QJsonArray results = obj.value(QStringLiteral("results")).toArray();
                for (const QJsonValue &val : results) {
                    const QJsonObject r = val.toObject();
                    PhotoFaceAnalysis item;
                    item.photoPath = QDir::cleanPath(r.value(QStringLiteral("path")).toString());
                    item.status = r.value(QStringLiteral("status")).toString();
                    item.error = r.value(QStringLiteral("error")).toString();
                    item.sameImage = r.value(QStringLiteral("same_image")).toBool();
                    const QJsonObject sameStu = r.value(QStringLiteral("same_image_student")).toObject();
                    if (!sameStu.isEmpty()) {
                        item.sameImageStudentId = sameStu.value(QStringLiteral("id")).toInt();
                        item.sameImageStudentName = sameStu.value(QStringLiteral("name")).toString();
                        item.sameImageStudentClass = sameStu.value(QStringLiteral("class_name")).toString();
                        item.sameImageStudentDept = sameStu.value(QStringLiteral("department")).toString();
                        item.sameImagePhotoPath = sameStu.value(QStringLiteral("photo_path")).toString();
                    }
                    item.similarFace = r.value(QStringLiteral("similar_face")).toBool()
                                       || r.value(QStringLiteral("duplicate")).toBool();
                    item.similarity = r.value(QStringLiteral("similarity")).toDouble();
                    const QJsonObject matched = r.value(QStringLiteral("matched_student")).toObject();
                    if (!matched.isEmpty()) {
                        item.matchedStudentId = matched.value(QStringLiteral("id")).toInt();
                        item.matchedStudentName = matched.value(QStringLiteral("name")).toString();
                        item.matchedStudentClass = matched.value(QStringLiteral("class_name")).toString();
                        item.matchedStudentDept = matched.value(QStringLiteral("department")).toString();
                        item.matchedPhotoPath = matched.value(QStringLiteral("photo_path")).toString();
                    }
                    item.batchDuplicateOf = r.value(QStringLiteral("batch_duplicate_of")).toString();
                    item.batchDuplicateReason = r.value(QStringLiteral("batch_duplicate_reason")).toString();
                    item.batchSimilarity = r.value(QStringLiteral("batch_similarity")).toDouble();
                    item.predictedGender = r.value(QStringLiteral("predicted_gender")).toString();
                    item.genderConfidence = r.value(QStringLiteral("gender_confidence")).toDouble();
                    resultsMap.insert(item.photoPath, item);
                }
            } else if (obj.contains(QStringLiteral("error"))) {
                scriptError = obj.value(QStringLiteral("error")).toString();
            }
        }
    };

    QObject::connect(&progress, &QProgressDialog::canceled, &loop, [&]() {
        if (gotDone || finishedNormally) return;
        cancelled = true;
        if (process.state() != QProcess::NotRunning) process.kill();
        loop.quit();
    });
    QObject::connect(&process, &QProcess::errorOccurred, &loop, [&](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart) {
            failedToStart = true;
            loop.quit();
        }
    });
    QObject::connect(&process, &QProcess::readyReadStandardOutput, &loop, [&]() {
        parseStdout(process.readAllStandardOutput());
    });
    QObject::connect(&process, &QProcess::readyReadStandardError, &loop, [&]() {
        stderrBuf += process.readAllStandardError();
    });
    QObject::connect(&process, &QProcess::finished, &loop, [&]() {
        parseStdout(process.readAllStandardOutput());
        stderrBuf += process.readAllStandardError();
        finishedNormally = true;
        loop.quit();
    });

    process.start(runtime.python, runtime.arguments(dbPath, QStringLiteral("analyze-photos")));
    if (process.waitForStarted(10000)) {
        const QJsonObject payload{{QStringLiteral("photos"), photoArray},
                                  {QStringLiteral("predict_gender"), true}};
        process.write(QJsonDocument(payload).toJson(QJsonDocument::Compact));
        process.closeWriteChannel();
        loop.exec();
    } else {
        failedToStart = true;
    }
    if (process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished(500);
    }
    // Disconnect BEFORE hiding/closing so QProgressDialog never emits a spurious canceled().
    finishedNormally = true;
    progress.disconnect();
    progress.hide();

    if (cancelled) {
        if (errorMessage) *errorMessage = QStringLiteral("用户已跳过人脸查重与性别识别");
        return resultsMap;
    }
    if (failedToStart || !gotDone) {
        if (errorMessage) {
            if (!scriptError.isEmpty()) {
                *errorMessage = scriptError;
            } else if (!stderrBuf.trimmed().isEmpty()) {
                const QString errText = QString::fromUtf8(stderrBuf.trimmed()).left(180);
                *errorMessage = QStringLiteral("识别组件异常：%1").arg(errText);
            } else {
                *errorMessage = QStringLiteral("人脸识别组件未能完成分析");
            }
        }
        return resultsMap;
    }
    if (runtimeUsed) *runtimeUsed = true;
    return resultsMap;
}

struct PhotoImportExecution
{
    QMap<int, QString> formalPhotoPaths;
    QMap<int, QString> formalBoarding;
    QMap<int, Student> stagedUpdates;
    QVector<Student> newFormalStudents;
    int skippedCount = 0;
};

bool choosePhotoImportMode(QWidget *parent, PhotoImportMode *outMode)
{
    static PhotoImportMode s_lastMode = PhotoImportMode::MatchAndAppend;
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("导入人员照片"));
    dlg.resize(480, 260);
    auto *root = new QVBoxLayout(&dlg);
    root->setContentsMargins(16, 16, 16, 14);
    root->setSpacing(10);

    auto *title = new QLabel(QStringLiteral("选择本次照片导入模式："), &dlg);
    root->addWidget(title);

    auto *group = new QButtonGroup(&dlg);
    auto addOption = [&](const QString &label, const QString &desc, PhotoImportMode mode) {
        auto *radio = new QRadioButton(label, &dlg);
        radio->setChecked(s_lastMode == mode);
        group->addButton(radio, static_cast<int>(mode));
        root->addWidget(radio);
        auto *hint = new QLabel(desc, &dlg);
        hint->setContentsMargins(24, 0, 0, 4);
        UiKit::setTone(hint, QStringLiteral("muted"));
        root->addWidget(hint);
    };

    addOption(QStringLiteral("匹配并追加（推荐）"),
              QStringLiteral("为已有人员关联照片，同时查重并新增缺失人员"),
              PhotoImportMode::MatchAndAppend);
    addOption(QStringLiteral("仅匹配已有人员"),
              QStringLiteral("只为库中已有人员关联照片，不新增人员"),
              PhotoImportMode::MatchOnly);
    addOption(QStringLiteral("仅追加缺失人员"),
              QStringLiteral("仅查重并导入缺失的新人员，不改动已有人员"),
              PhotoImportMode::AppendOnly);

    root->addStretch();
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dlg);
    auto *okBtn = new QPushButton(QStringLiteral("选择图片文件夹…"), &dlg);
    UiKit::setButtonVariant(okBtn, QStringLiteral("primary"));
    root->addWidget(UiKit::makeDialogFooter(okBtn, cancelBtn));
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    UiKit::polishDialog(&dlg);

    if (dlg.exec() != QDialog::Accepted) return false;
    const auto chosen = static_cast<PhotoImportMode>(group->checkedId());
    s_lastMode = chosen;
    if (outMode) *outMode = chosen;
    return true;
}

bool showUnifiedPhotoImportDialog(
    QWidget *parent,
    const QVector<Student> &allStudents,
    const QVector<ScannedPhoto> &scanned,
    const QMap<QString, PhotoFaceAnalysis> &analyses,
    const QVector<StagedRosterStudent> &stagedStudents,
    PhotoImportMode initialMode,
    bool faceAnalysisAvailable,
    bool genderAvailable,
    const QString &genderMethod,
    const QString &runtimeWarning,
    PhotoImportExecution *outExec)
{
    if (scanned.isEmpty()) return false;

    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("导入人员照片"));
    dialog.resize(1160, 680);
    auto *root = new QVBoxLayout(&dialog);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    auto *summaryLabel = new QLabel(&dialog);
    summaryLabel->setWordWrap(true);
    root->addWidget(summaryLabel);

    auto *modeRow = new QHBoxLayout;
    modeRow->setSpacing(10);
    auto *importModeLabel = new QLabel(QStringLiteral("导入模式："), &dialog);
    auto *importModeCombo = new QComboBox(&dialog);
    importModeCombo->addItem(QStringLiteral("匹配并追加"), static_cast<int>(PhotoImportMode::MatchAndAppend));
    importModeCombo->addItem(QStringLiteral("仅匹配已有人员"), static_cast<int>(PhotoImportMode::MatchOnly));
    importModeCombo->addItem(QStringLiteral("仅追加缺失人员"), static_cast<int>(PhotoImportMode::AppendOnly));
    const int initModeIdx = importModeCombo->findData(static_cast<int>(initialMode));
    importModeCombo->setCurrentIndex(initModeIdx >= 0 ? initModeIdx : 0);

    auto *genderHost = new QWidget(&dialog);
    auto *genderRow = new QHBoxLayout(genderHost);
    genderRow->setContentsMargins(12, 0, 0, 0);
    genderRow->setSpacing(12);
    auto *modeLabel = new QLabel(QStringLiteral("性别处理："), genderHost);
    auto *autoGenderRadio = new QRadioButton(QStringLiteral("自动识别性别推测导入"), genderHost);
    auto *ignoreGenderRadio = new QRadioButton(QStringLiteral("忽略性别直接导入（留空）"), genderHost);
    auto *modeGroup = new QButtonGroup(&dialog);
    modeGroup->addButton(autoGenderRadio);
    modeGroup->addButton(ignoreGenderRadio);
    if (genderAvailable && faceAnalysisAvailable) {
        const QString methodDesc = genderMethod == QStringLiteral("onnx")
            ? QStringLiteral("使用本地 ONNX 模型自动推测性别（可在右侧或双击性别列修正）")
            : QStringLiteral("使用已有人员人脸特征推测性别（可在右侧或双击性别列修正）");
        autoGenderRadio->setToolTip(methodDesc);
        autoGenderRadio->setChecked(true);
    } else {
        autoGenderRadio->setEnabled(false);
        autoGenderRadio->setToolTip(QStringLiteral("当前未检测到可用的性别识别模型或人脸样本"));
        ignoreGenderRadio->setChecked(true);
    }
    genderRow->addWidget(modeLabel);
    genderRow->addWidget(autoGenderRadio);
    genderRow->addWidget(ignoreGenderRadio);

    modeRow->addWidget(importModeLabel);
    modeRow->addWidget(importModeCombo);
    modeRow->addWidget(genderHost);
    modeRow->addStretch();
    root->addLayout(modeRow);

    auto *splitter = new QSplitter(Qt::Horizontal, &dialog);
    splitter->setHandleWidth(5);
    splitter->setChildrenCollapsible(false);

    auto *tabs = new QTabWidget(splitter);

    auto *linkTable = new QTableWidget(0, 8, tabs);
    linkTable->setHorizontalHeaderLabels({
        QStringLiteral("勾选"), QStringLiteral("归属"), QStringLiteral("届数"),
        QStringLiteral("专业部"), QStringLiteral("班级"), QStringLiteral("姓名"),
        QStringLiteral("走读/住宿"), QStringLiteral("照片")
    });
    linkTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    linkTable->setSelectionMode(QAbstractItemView::SingleSelection);
    linkTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    UiKit::configureTable(linkTable, {
        {0, 42, 0, 42}, {1, 60, 7}, {2, 46, 5}, {3, 94, 11}, {4, 96, 12},
        {5, 70, 8}, {6, 70, 8}, {7, 150, 18}
    });

    auto *addTable = new QTableWidget(0, 8, tabs);
    addTable->setHorizontalHeaderLabels({
        QStringLiteral("勾选"), QStringLiteral("届数"), QStringLiteral("专业部"),
        QStringLiteral("班级"), QStringLiteral("姓名"), QStringLiteral("导入性别"),
        QStringLiteral("走读/住宿"), QStringLiteral("照片")
    });
    addTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    addTable->setSelectionMode(QAbstractItemView::SingleSelection);
    addTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    UiKit::configureTable(addTable, {
        {0, 42, 0, 42}, {1, 46, 5}, {2, 94, 11}, {3, 96, 12},
        {4, 70, 8}, {5, 86, 10}, {6, 70, 8}, {7, 150, 18}
    });

    auto makeReviewTable = [&]() {
        auto *tbl = new QTableWidget(0, 9, tabs);
        tbl->setHorizontalHeaderLabels({
            QStringLiteral("勾选"), QStringLiteral("处理动作"), QStringLiteral("届数"),
            QStringLiteral("班级"), QStringLiteral("姓名"), QStringLiteral("性别"),
            QStringLiteral("走读/住宿"), QStringLiteral("原因"), QStringLiteral("照片")
        });
        tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
        tbl->setSelectionMode(QAbstractItemView::SingleSelection);
        tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
        UiKit::configureTable(tbl, {
            {0, 42, 0, 42}, {1, 104, 12}, {2, 44, 5}, {3, 86, 10},
            {4, 66, 8}, {5, 62, 7}, {6, 68, 8}, {7, 208, 25}, {8, 116, 14}
        });
        return tbl;
    };

    auto *sameImgTable = makeReviewTable();
    auto *simFaceTable = makeReviewTable();
    auto *reviewTable = makeReviewTable();

    tabs->addTab(linkTable, QStringLiteral("关联已有人员"));
    tabs->addTab(addTable, QStringLiteral("新增人员"));
    tabs->addTab(sameImgTable, QStringLiteral("相同图片"));
    tabs->addTab(simFaceTable, QStringLiteral("相似人脸"));
    tabs->addTab(reviewTable, QStringLiteral("其他待审核"));

    auto *previewPanel = new QWidget(splitter);
    previewPanel->setMinimumWidth(240);
    previewPanel->setMaximumWidth(290);
    auto *previewLayout = new QVBoxLayout(previewPanel);
    previewLayout->setContentsMargins(8, 0, 0, 0);
    previewLayout->setSpacing(6);

    auto *newPhotoTitle = new QLabel(QStringLiteral("待导入照片"), previewPanel);
    UiKit::setTone(newPhotoTitle, QStringLiteral("muted"));
    auto *newPhotoLabel = new QLabel(previewPanel);
    newPhotoLabel->setAlignment(Qt::AlignCenter);
    newPhotoLabel->setFixedHeight(192);
    newPhotoLabel->setText(QStringLiteral("选择一行预览"));
    UiKit::setRole(newPhotoLabel, QStringLiteral("card"));

    auto *detailLabel = new QLabel(previewPanel);
    detailLabel->setWordWrap(true);

    auto *overrideGenderRow = new QHBoxLayout;
    auto *overrideGenderLabel = new QLabel(QStringLiteral("性别修正："), previewPanel);
    auto *overrideGenderCombo = new QComboBox(previewPanel);
    overrideGenderCombo->addItem(QStringLiteral("留空"), QString());
    overrideGenderCombo->addItem(QStringLiteral("男"), QStringLiteral("男"));
    overrideGenderCombo->addItem(QStringLiteral("女"), QStringLiteral("女"));
    overrideGenderCombo->setEnabled(false);
    overrideGenderRow->addWidget(overrideGenderLabel);
    overrideGenderRow->addWidget(overrideGenderCombo, 1);

    auto *overrideActionTitle = new QLabel(QStringLiteral("处理动作："), previewPanel);
    auto *overrideActionCombo = new QComboBox(previewPanel);
    overrideActionCombo->setEnabled(false);
    overrideActionTitle->hide();
    overrideActionCombo->hide();

    auto *cmpPhotoTitle = new QLabel(previewPanel);
    UiKit::setTone(cmpPhotoTitle, QStringLiteral("warn"));
    cmpPhotoTitle->hide();
    auto *cmpPhotoLabel = new QLabel(previewPanel);
    cmpPhotoLabel->setAlignment(Qt::AlignCenter);
    cmpPhotoLabel->setFixedHeight(172);
    UiKit::setRole(cmpPhotoLabel, QStringLiteral("card"));
    cmpPhotoLabel->hide();

    previewLayout->addWidget(newPhotoTitle);
    previewLayout->addWidget(newPhotoLabel);
    previewLayout->addWidget(detailLabel);
    previewLayout->addLayout(overrideGenderRow);
    previewLayout->addWidget(overrideActionTitle);
    previewLayout->addWidget(overrideActionCombo);
    previewLayout->addSpacing(6);
    previewLayout->addWidget(cmpPhotoTitle);
    previewLayout->addWidget(cmpPhotoLabel);
    previewLayout->addStretch();

    splitter->addWidget(tabs);
    splitter->addWidget(previewPanel);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    root->addWidget(splitter, 1);

    auto *footer = new QHBoxLayout;
    auto *selectAllBtn = new QPushButton(QStringLiteral("全选当前页"), &dialog);
    auto *clearAllBtn = new QPushButton(QStringLiteral("取消全选当前页"), &dialog);
    auto *cancelBtn = new QPushButton(QStringLiteral("取消"), &dialog);
    auto *executeBtn = new QPushButton(&dialog);
    UiKit::setButtonVariant(executeBtn, QStringLiteral("primary"));
    footer->addWidget(selectAllBtn);
    footer->addWidget(clearAllBtn);
    footer->addStretch();
    footer->addWidget(cancelBtn);
    footer->addWidget(executeBtn);
    root->addLayout(footer);

    // State keyed by clean photo path so toggling mode/gender preserves user overrides.
    QVector<PhotoMatchDecision> decisions;
    QVector<int> linkIndices;
    QVector<int> addIndices;
    QVector<int> sameImgIndices;
    QVector<int> simFaceIndices;
    QVector<int> reviewIndices;
    QMap<QString, bool> checkedByPath;
    QMap<QString, PhotoReviewOverride> overrideByPath;
    bool populating = false;

    const QVector<QTableWidget *> reviewTables = {sameImgTable, simFaceTable, reviewTable};
    const bool dark = UiKit::isDarkPalette(parent);
    const QColor warnColor = dark ? QColor(QStringLiteral("#e5b567")) : QColor(QStringLiteral("#b45309"));
    const QColor errColor = dark ? QColor(QStringLiteral("#f48771")) : QColor(QStringLiteral("#c2410c"));

    auto currentImportMode = [&]() {
        return static_cast<PhotoImportMode>(importModeCombo->currentData().toInt());
    };

    auto indicesForTab = [&](int tab) -> QVector<int> * {
        switch (tab) {
        case 0: return &linkIndices;
        case 1: return &addIndices;
        case 2: return &sameImgIndices;
        case 3: return &simFaceIndices;
        case 4: return &reviewIndices;
        default: return nullptr;
        }
    };

    auto tableForTab = [&](int tab) -> QTableWidget * {
        switch (tab) {
        case 0: return linkTable;
        case 1: return addTable;
        case 2: return sameImgTable;
        case 3: return simFaceTable;
        case 4: return reviewTable;
        default: return nullptr;
        }
    };

    auto isReviewTab = [](int tab) { return tab >= 2 && tab <= 4; };

    auto hasCompleteNewInfo = [](const PhotoMatchDecision &d) {
        const ScannedPhoto &p = d.scanned;
        return !p.name.trimmed().isEmpty()
               && !p.cohort.trimmed().isEmpty()
               && !p.department.trimmed().isEmpty()
               && !p.className.trimmed().isEmpty()
               && (p.boarding == QStringLiteral("走读") || p.boarding == QStringLiteral("住宿"));
    };

    auto effectiveGender = [&](const PhotoMatchDecision &d) -> QString {
        const auto ovIt = overrideByPath.constFind(d.scanned.photoPath);
        if (ovIt != overrideByPath.cend() && ovIt->hasManualGender)
            return ovIt->manualGender;
        if (!d.scanned.genderHint.isEmpty()) return d.scanned.genderHint;
        if (autoGenderRadio->isChecked()) return d.analysis.predictedGender;
        return QString();
    };

    auto genderText = [&](const PhotoMatchDecision &d) -> QString {
        const QString g = effectiveGender(d);
        if (g.isEmpty()) return QStringLiteral("留空");
        const auto ovIt = overrideByPath.constFind(d.scanned.photoPath);
        const bool manual = (ovIt != overrideByPath.cend() && ovIt->hasManualGender);
        if (!manual && d.scanned.genderHint.isEmpty() && autoGenderRadio->isChecked()
            && !d.analysis.predictedGender.isEmpty() && d.analysis.genderConfidence > 0.0) {
            return QStringLiteral("%1 (%2%)")
                .arg(g)
                .arg(qRound(d.analysis.genderConfidence * 100.0));
        }
        return g;
    };

    auto actionLabelForOverride = [](const PhotoMatchDecision &d, int action) -> QString {
        if (action == 1 && d.conflictStudent.id != 0)
            return QStringLiteral("替换已有照片");
        if (action == 2)
            return QStringLiteral("新增人员");
        if (action >= 100) {
            const int idx = action - 100;
            if (idx >= 0 && idx < d.ambiguousTargets.size())
                return QStringLiteral("关联 %1").arg(d.ambiguousTargets.at(idx).name);
        }
        return QStringLiteral("跳过");
    };

    auto decisionForCurrentRow = [&]() -> int {
        const int tab = tabs->currentIndex();
        QTableWidget *tbl = tableForTab(tab);
        QVector<int> *idxList = indicesForTab(tab);
        if (!tbl || !idxList) return -1;
        const int r = tbl->currentRow();
        return (r >= 0 && r < idxList->size()) ? idxList->at(r) : -1;
    };

    auto updateCounts = [&]() {
        const PhotoImportMode mode = currentImportMode();
        int linkSelected = 0;
        int addSelected = 0;
        for (int idx : std::as_const(linkIndices)) {
            if (checkedByPath.value(decisions.at(idx).scanned.photoPath, false)) ++linkSelected;
        }
        for (int idx : std::as_const(addIndices)) {
            if (checkedByPath.value(decisions.at(idx).scanned.photoPath, false)) ++addSelected;
        }
        for (const QVector<int> *list : {&sameImgIndices, &simFaceIndices, &reviewIndices}) {
            for (int idx : *list) {
                const PhotoMatchDecision &d = decisions.at(idx);
                if (!checkedByPath.value(d.scanned.photoPath, false)) continue;
                const int action = overrideByPath.value(d.scanned.photoPath).action;
                if (action == 1 || action >= 100) ++linkSelected;
                else if (action == 2) ++addSelected;
            }
        }
        tabs->setTabText(0, QStringLiteral("关联已有人员 (%1)").arg(linkIndices.size()));
        tabs->setTabText(1, QStringLiteral("新增人员 (%1)").arg(addIndices.size()));
        tabs->setTabText(2, QStringLiteral("相同图片 (%1)").arg(sameImgIndices.size()));
        tabs->setTabText(3, QStringLiteral("相似人脸 (%1)").arg(simFaceIndices.size()));
        tabs->setTabText(4, QStringLiteral("其他待审核 (%1)").arg(reviewIndices.size()));

        QStringList parts;
        parts << QStringLiteral("共扫描 %1 张").arg(scanned.size());
        if (mode != PhotoImportMode::AppendOnly)
            parts << QStringLiteral("关联已有 %1").arg(linkIndices.size());
        if (mode != PhotoImportMode::MatchOnly)
            parts << QStringLiteral("自动新增 %1").arg(addIndices.size());
        parts << QStringLiteral("相同图片 %1").arg(sameImgIndices.size());
        parts << QStringLiteral("相似人脸 %1").arg(simFaceIndices.size());
        parts << QStringLiteral("其他待审核 %1").arg(reviewIndices.size());
        QString summary = parts.join(QStringLiteral(" · "));
        if (!faceAnalysisAvailable) {
            const QString reason = runtimeWarning.isEmpty()
                ? QStringLiteral("未检测到人脸识别组件，未执行查重与性别识别")
                : runtimeWarning;
            summary += QStringLiteral("\n提示：%1").arg(reason);
            UiKit::setTone(summaryLabel, QStringLiteral("warn"));
        } else {
            UiKit::setTone(summaryLabel, QString());
        }
        summaryLabel->setText(summary);
        executeBtn->setText(QStringLiteral("执行导入（关联 %1 · 新增 %2）").arg(linkSelected).arg(addSelected));
        executeBtn->setEnabled(linkSelected + addSelected > 0);
    };

    auto updatePreview = [&]() {
        const int idx = decisionForCurrentRow();
        const int tab = tabs->currentIndex();
        if (idx < 0 || idx >= decisions.size()) {
            newPhotoLabel->setPixmap(QPixmap());
            newPhotoLabel->setText(QStringLiteral("选择一行预览"));
            detailLabel->clear();
            overrideGenderCombo->setEnabled(false);
            overrideActionTitle->hide();
            overrideActionCombo->hide();
            cmpPhotoTitle->hide();
            cmpPhotoLabel->hide();
            return;
        }
        const PhotoMatchDecision &d = decisions.at(idx);
        QPixmap pix(d.scanned.photoPath);
        if (!pix.isNull()) {
            newPhotoLabel->setPixmap(pix.scaled(newPhotoLabel->size() - QSize(12, 12),
                                                Qt::KeepAspectRatio, Qt::SmoothTransformation));
        } else {
            newPhotoLabel->setPixmap(QPixmap());
            newPhotoLabel->setText(QStringLiteral("无法预览图片"));
        }
        QStringList meta;
        meta << (d.scanned.name.isEmpty() ? QStringLiteral("未识别姓名") : d.scanned.name);
        if (!d.candidateStudent.className.isEmpty()) meta << d.candidateStudent.className;
        else if (!d.scanned.className.isEmpty()) meta << d.scanned.className;
        if (!d.candidateStudent.boarding.isEmpty()) meta << d.candidateStudent.boarding;
        else if (!d.scanned.boarding.isEmpty()) meta << d.scanned.boarding;
        detailLabel->setText(meta.join(QStringLiteral(" · ")));

        const bool allowGender = (tab == 1 || isReviewTab(tab));
        {
            QSignalBlocker blocker(overrideGenderCombo);
            overrideGenderCombo->setEnabled(allowGender);
            overrideGenderLabel->setEnabled(allowGender);
            const int gIdx = overrideGenderCombo->findData(effectiveGender(d));
            overrideGenderCombo->setCurrentIndex(gIdx >= 0 ? gIdx : 0);
        }

        if (isReviewTab(tab)) {
            QSignalBlocker blocker(overrideActionCombo);
            overrideActionCombo->clear();
            overrideActionCombo->addItem(QStringLiteral("跳过（默认）"), 0);
            if (d.conflictStudent.id != 0) {
                const QString verb = d.conflictStudent.photoPath.trimmed().isEmpty()
                    ? QStringLiteral("关联到库中人员：%1 %2")
                    : QStringLiteral("替换为库中照片：%1 %2");
                overrideActionCombo->addItem(
                    verb.arg(d.conflictStudent.className, d.conflictStudent.name), 1);
            }
            for (int i = 0; i < d.ambiguousTargets.size(); ++i) {
                const Student &t = d.ambiguousTargets.at(i);
                overrideActionCombo->addItem(
                    QStringLiteral("关联到：%1 %2 (%3)")
                        .arg(t.className, t.name, t.department),
                    100 + i);
            }
            if (hasCompleteNewInfo(d)) {
                overrideActionCombo->addItem(QStringLiteral("作为新增人员导入"), 2);
            }
            const int curAction = overrideByPath.value(d.scanned.photoPath).action;
            const int aIdx = overrideActionCombo->findData(curAction);
            overrideActionCombo->setCurrentIndex(aIdx >= 0 ? aIdx : 0);
            overrideActionCombo->setEnabled(overrideActionCombo->count() > 1);
            overrideActionTitle->show();
            overrideActionCombo->show();
        } else {
            overrideActionTitle->hide();
            overrideActionCombo->hide();
        }

        QString cmpTitle;
        QString cmpPath;
        if (d.conflictStudent.id != 0 && !d.conflictStudent.photoPath.trimmed().isEmpty()) {
            cmpTitle = QStringLiteral("库中已有：%1 %2")
                           .arg(d.conflictStudent.className, d.conflictStudent.name);
            cmpPath = d.conflictStudent.photoPath;
        } else if (!d.analysis.batchDuplicateOf.isEmpty()) {
            cmpTitle = QStringLiteral("批次中已有：%1")
                           .arg(QFileInfo(d.analysis.batchDuplicateOf).fileName());
            cmpPath = d.analysis.batchDuplicateOf;
        }
        if (!cmpPath.isEmpty()) {
            cmpPhotoTitle->setText(cmpTitle);
            QPixmap cmpPix(cmpPath);
            if (!cmpPix.isNull()) {
                cmpPhotoLabel->setPixmap(cmpPix.scaled(cmpPhotoLabel->size() - QSize(12, 12),
                                                       Qt::KeepAspectRatio, Qt::SmoothTransformation));
            } else {
                cmpPhotoLabel->setPixmap(QPixmap());
                cmpPhotoLabel->setText(QStringLiteral("无法读取已有照片"));
            }
            cmpPhotoTitle->show();
            cmpPhotoLabel->show();
        } else {
            cmpPhotoTitle->hide();
            cmpPhotoLabel->hide();
        }
    };

    auto populateReviewTable = [&](QTableWidget *tbl, const QVector<int> &idxList) {
        tbl->setRowCount(idxList.size());
        for (int r = 0; r < idxList.size(); ++r) {
            const PhotoMatchDecision &d = decisions.at(idxList.at(r));
            const int action = overrideByPath.value(d.scanned.photoPath).action;
            auto *chk = new QTableWidgetItem;
            chk->setCheckState((action != 0 && checkedByPath.value(d.scanned.photoPath))
                                   ? Qt::Checked : Qt::Unchecked);
            chk->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            tbl->setItem(r, 0, chk);
            tbl->setItem(r, 1, new QTableWidgetItem(actionLabelForOverride(d, action)));
            tbl->setItem(r, 2, new QTableWidgetItem(d.scanned.cohort));
            tbl->setItem(r, 3, new QTableWidgetItem(d.scanned.className));
            tbl->setItem(r, 4, new QTableWidgetItem(d.scanned.name));
            tbl->setItem(r, 5, new QTableWidgetItem(genderText(d)));
            tbl->setItem(r, 6, new QTableWidgetItem(d.scanned.boarding));
            auto *reasonItem = new QTableWidgetItem(d.reasonText);
            reasonItem->setToolTip(d.reasonText);
            const bool isSevere = d.reason == PhotoReviewReason::SameImageNameMismatch
                                  || d.reason == PhotoReviewReason::SimilarFaceNameMismatch
                                  || d.reason == PhotoReviewReason::ExistingPhotoFaceMismatch;
            reasonItem->setForeground(isSevere ? errColor : warnColor);
            tbl->setItem(r, 7, reasonItem);
            auto *photoItem = new QTableWidgetItem(d.scanned.fileName);
            photoItem->setToolTip(d.scanned.photoPath);
            tbl->setItem(r, 8, photoItem);
        }
    };

    auto selectBestVisibleTab = [&]() {
        const QVector<int> order = {0, 1, 2, 3, 4};
        for (int tab : order) {
            if (tabs->isTabVisible(tab) && indicesForTab(tab)->size() > 0) {
                tabs->setCurrentIndex(tab);
                return;
            }
        }
        for (int tab : order) {
            if (tabs->isTabVisible(tab)) {
                tabs->setCurrentIndex(tab);
                return;
            }
        }
    };

    auto rebuildTables = [&](bool resetChecks) {
        populating = true;
        const PhotoImportMode mode = currentImportMode();
        genderHost->setVisible(mode != PhotoImportMode::MatchOnly);
        tabs->setTabVisible(0, mode != PhotoImportMode::AppendOnly);
        tabs->setTabVisible(1, mode != PhotoImportMode::MatchOnly);

        decisions = classifyPhotoImports(
            allStudents, scanned, analyses, faceAnalysisAvailable,
            autoGenderRadio->isChecked(), mode);
        linkIndices.clear();
        addIndices.clear();
        sameImgIndices.clear();
        simFaceIndices.clear();
        reviewIndices.clear();
        for (int i = 0; i < decisions.size(); ++i) {
            const PhotoMatchDecision &d = decisions.at(i);
            const QString &key = d.scanned.photoPath;
            if (resetChecks || !checkedByPath.contains(key))
                checkedByPath.insert(key, d.autoSelected);
            switch (d.category) {
            case PhotoMatchCategory::LinkExisting: linkIndices.append(i); break;
            case PhotoMatchCategory::AddNew: addIndices.append(i); break;
            case PhotoMatchCategory::SameImage: sameImgIndices.append(i); break;
            case PhotoMatchCategory::SimilarFace: simFaceIndices.append(i); break;
            case PhotoMatchCategory::PendingReview: reviewIndices.append(i); break;
            }
        }

        // LinkExisting table
        linkTable->setRowCount(linkIndices.size());
        for (int r = 0; r < linkIndices.size(); ++r) {
            const PhotoMatchDecision &d = decisions.at(linkIndices.at(r));
            const Student &s = d.candidateStudent;
            auto *chk = new QTableWidgetItem;
            chk->setCheckState(checkedByPath.value(d.scanned.photoPath) ? Qt::Checked : Qt::Unchecked);
            chk->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            linkTable->setItem(r, 0, chk);
            linkTable->setItem(r, 1, new QTableWidgetItem(
                d.targetStudentId < 0 ? QStringLiteral("暂存库") : QStringLiteral("正式库")));
            linkTable->setItem(r, 2, new QTableWidgetItem(s.cohort));
            linkTable->setItem(r, 3, new QTableWidgetItem(s.department));
            linkTable->setItem(r, 4, new QTableWidgetItem(s.className));
            linkTable->setItem(r, 5, new QTableWidgetItem(s.name));
            linkTable->setItem(r, 6, new QTableWidgetItem(s.boarding));
            auto *photoItem = new QTableWidgetItem(d.scanned.fileName);
            photoItem->setToolTip(d.scanned.photoPath);
            linkTable->setItem(r, 7, photoItem);
        }

        // AddNew table
        addTable->setRowCount(addIndices.size());
        for (int r = 0; r < addIndices.size(); ++r) {
            const PhotoMatchDecision &d = decisions.at(addIndices.at(r));
            const Student &s = d.candidateStudent;
            auto *chk = new QTableWidgetItem;
            chk->setCheckState(checkedByPath.value(d.scanned.photoPath) ? Qt::Checked : Qt::Unchecked);
            chk->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            addTable->setItem(r, 0, chk);
            addTable->setItem(r, 1, new QTableWidgetItem(s.cohort));
            addTable->setItem(r, 2, new QTableWidgetItem(s.department));
            addTable->setItem(r, 3, new QTableWidgetItem(s.className));
            addTable->setItem(r, 4, new QTableWidgetItem(s.name));
            auto *gItem = new QTableWidgetItem(genderText(d));
            gItem->setToolTip(QStringLiteral("双击或右侧下拉可修正"));
            addTable->setItem(r, 5, gItem);
            addTable->setItem(r, 6, new QTableWidgetItem(s.boarding));
            auto *photoItem = new QTableWidgetItem(d.scanned.fileName);
            photoItem->setToolTip(d.scanned.photoPath);
            addTable->setItem(r, 7, photoItem);
        }

        // Dedicated review lists
        populateReviewTable(sameImgTable, sameImgIndices);
        populateReviewTable(simFaceTable, simFaceIndices);
        populateReviewTable(reviewTable, reviewIndices);

        populating = false;
        if (!tabs->isTabVisible(tabs->currentIndex()))
            selectBestVisibleTab();
        updateCounts();
        updatePreview();
    };

    auto handleCheckChanged = [&](QTableWidget *tbl, const QVector<int> &idxList, QTableWidgetItem *item) {
        if (populating || !item || item->column() != 0) return;
        const int r = item->row();
        if (r < 0 || r >= idxList.size()) return;
        const PhotoMatchDecision &d = decisions.at(idxList.at(r));
        const bool isChecked = item->checkState() == Qt::Checked;
        const bool isReview = reviewTables.contains(tbl);
        if (isReview && isChecked) {
            auto &ov = overrideByPath[d.scanned.photoPath];
            if (ov.action == 0) {
                if (d.conflictStudent.id != 0) ov.action = 1;
                else if (!d.ambiguousTargets.isEmpty()) ov.action = 100;
                else if (hasCompleteNewInfo(d)) ov.action = 2;
                else {
                    QSignalBlocker blocker(tbl);
                    item->setCheckState(Qt::Unchecked);
                    return;
                }
                if (auto *actItem = tbl->item(r, 1))
                    actItem->setText(actionLabelForOverride(d, ov.action));
            }
        }
        checkedByPath[d.scanned.photoPath] = isChecked;
        updateCounts();
        if (isReview && tbl->currentRow() == r)
            updatePreview();
    };

    QObject::connect(linkTable, &QTableWidget::itemChanged, &dialog,
                     [&](QTableWidgetItem *item) { handleCheckChanged(linkTable, linkIndices, item); });
    QObject::connect(addTable, &QTableWidget::itemChanged, &dialog,
                     [&](QTableWidgetItem *item) { handleCheckChanged(addTable, addIndices, item); });
    QObject::connect(sameImgTable, &QTableWidget::itemChanged, &dialog,
                     [&](QTableWidgetItem *item) { handleCheckChanged(sameImgTable, sameImgIndices, item); });
    QObject::connect(simFaceTable, &QTableWidget::itemChanged, &dialog,
                     [&](QTableWidgetItem *item) { handleCheckChanged(simFaceTable, simFaceIndices, item); });
    QObject::connect(reviewTable, &QTableWidget::itemChanged, &dialog,
                     [&](QTableWidgetItem *item) { handleCheckChanged(reviewTable, reviewIndices, item); });

    QObject::connect(tabs, &QTabWidget::currentChanged, &dialog, [&](int) { updatePreview(); });
    for (QTableWidget *tbl : {linkTable, addTable, sameImgTable, simFaceTable, reviewTable}) {
        QObject::connect(tbl, &QTableWidget::currentCellChanged, &dialog,
                         [&](int, int, int, int) { updatePreview(); });
    }

    QObject::connect(importModeCombo, QOverload<int>::of(&QComboBox::activated), &dialog, [&]() {
        // Switching mode resets auto-selection checks cleanly for newly visible items.
        rebuildTables(true);
    });
    QObject::connect(autoGenderRadio, &QRadioButton::toggled, &dialog, [&]() {
        rebuildTables(false);
    });

    auto applyManualGender = [&](int idx, const QString &gender) {
        const PhotoMatchDecision &d = decisions.at(idx);
        auto &ov = overrideByPath[d.scanned.photoPath];
        ov.hasManualGender = true;
        ov.manualGender = gender;
        const int tab = tabs->currentIndex();
        QTableWidget *tbl = tableForTab(tab);
        QVector<int> *idxList = indicesForTab(tab);
        if (!tbl || !idxList) return;
        const int r = tbl->currentRow();
        if (r >= 0 && r < idxList->size() && idxList->at(r) == idx) {
            if (auto *item = tbl->item(r, 5)) item->setText(genderText(d));
        }
    };

    QObject::connect(addTable, &QTableWidget::cellDoubleClicked, &dialog, [&](int row, int col) {
        if (col != 5 || row < 0 || row >= addIndices.size()) return;
        const PhotoMatchDecision &d = decisions.at(addIndices.at(row));
        const QString cur = effectiveGender(d);
        const QString next = cur.isEmpty() ? QStringLiteral("男")
                           : (cur == QStringLiteral("男") ? QStringLiteral("女") : QString());
        applyManualGender(addIndices.at(row), next);
        updatePreview();
    });

    QObject::connect(overrideGenderCombo, QOverload<int>::of(&QComboBox::activated), &dialog, [&](int) {
        const int idx = decisionForCurrentRow();
        if (idx < 0 || idx >= decisions.size()) return;
        applyManualGender(idx, overrideGenderCombo->currentData().toString());
    });

    QObject::connect(overrideActionCombo, QOverload<int>::of(&QComboBox::activated), &dialog, [&](int) {
        const int tab = tabs->currentIndex();
        if (!isReviewTab(tab)) return;
        QTableWidget *tbl = tableForTab(tab);
        QVector<int> *idxList = indicesForTab(tab);
        if (!tbl || !idxList) return;
        const int r = tbl->currentRow();
        if (r < 0 || r >= idxList->size()) return;
        const PhotoMatchDecision &d = decisions.at(idxList->at(r));
        const int action = overrideActionCombo->currentData().toInt();
        overrideByPath[d.scanned.photoPath].action = action;
        const bool shouldCheck = (action != 0);
        checkedByPath[d.scanned.photoPath] = shouldCheck;
        {
            QSignalBlocker blocker(tbl);
            if (auto *chk = tbl->item(r, 0))
                chk->setCheckState(shouldCheck ? Qt::Checked : Qt::Unchecked);
            if (auto *actItem = tbl->item(r, 1))
                actItem->setText(actionLabelForOverride(d, action));
        }
        updateCounts();
    });

    auto setCurrentTabChecked = [&](bool state) {
        const int tab = tabs->currentIndex();
        QTableWidget *tbl = tableForTab(tab);
        QVector<int> *idxList = indicesForTab(tab);
        if (!tbl || !idxList) return;
        populating = true;
        for (int r = 0; r < idxList->size(); ++r) {
            const PhotoMatchDecision &d = decisions.at(idxList->at(r));
            if (isReviewTab(tab) && state) {
                auto &ov = overrideByPath[d.scanned.photoPath];
                if (ov.action == 0) {
                    if (d.conflictStudent.id != 0) ov.action = 1;
                    else if (!d.ambiguousTargets.isEmpty()) ov.action = 100;
                    else if (hasCompleteNewInfo(d)) ov.action = 2;
                    else continue;
                }
                if (auto *actItem = tbl->item(r, 1))
                    actItem->setText(actionLabelForOverride(d, ov.action));
            }
            checkedByPath[d.scanned.photoPath] = state;
            if (auto *chk = tbl->item(r, 0))
                chk->setCheckState(state ? Qt::Checked : Qt::Unchecked);
        }
        populating = false;
        updateCounts();
        updatePreview();
    };

    QObject::connect(selectAllBtn, &QPushButton::clicked, &dialog, [&]() { setCurrentTabChecked(true); });
    QObject::connect(clearAllBtn, &QPushButton::clicked, &dialog, [&]() { setCurrentTabChecked(false); });
    QObject::connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(executeBtn, &QPushButton::clicked, &dialog, &QDialog::accept);

    UiKit::polishDialog(&dialog);
    rebuildTables(true);
    selectBestVisibleTab();
    for (QTableWidget *tbl : {linkTable, addTable, sameImgTable, simFaceTable, reviewTable}) {
        if (tbl->rowCount() > 0) tbl->selectRow(0);
    }
    updatePreview();

    if (dialog.exec() != QDialog::Accepted) return false;

    auto applyLinkTarget = [&](int targetId, const QString &photoPath, const QString &boardingHint) {
        if (targetId > 0) {
            outExec->formalPhotoPaths.insert(targetId, photoPath);
            if (!boardingHint.isEmpty()) outExec->formalBoarding.insert(targetId, boardingHint);
        } else if (targetId < 0) {
            const int stagingId = -targetId;
            for (const StagedRosterStudent &item : stagedStudents) {
                if (item.id != stagingId) continue;
                Student updated = item.student;
                if (boardingHint == QStringLiteral("住宿") || boardingHint == QStringLiteral("走读"))
                    updated.boarding = boardingHint;
                updated.photoPath = photoPath;
                outExec->stagedUpdates.insert(stagingId, updated);
                break;
            }
        }
    };

    for (int idx : std::as_const(linkIndices)) {
        const PhotoMatchDecision &d = decisions.at(idx);
        if (!checkedByPath.value(d.scanned.photoPath, false)) {
            ++outExec->skippedCount;
            continue;
        }
        applyLinkTarget(d.targetStudentId, d.scanned.photoPath, d.scanned.boarding);
    }
    for (int idx : std::as_const(addIndices)) {
        const PhotoMatchDecision &d = decisions.at(idx);
        if (!checkedByPath.value(d.scanned.photoPath, false)) {
            ++outExec->skippedCount;
            continue;
        }
        Student s = d.candidateStudent;
        s.gender = effectiveGender(d);
        outExec->newFormalStudents.append(s);
    }
    for (const QVector<int> *list : {&sameImgIndices, &simFaceIndices, &reviewIndices}) {
        for (int idx : *list) {
            const PhotoMatchDecision &d = decisions.at(idx);
            const int action = overrideByPath.value(d.scanned.photoPath).action;
            if (!checkedByPath.value(d.scanned.photoPath, false) || action == 0) {
                ++outExec->skippedCount;
                continue;
            }
            if (action == 1 && d.conflictStudent.id != 0) {
                applyLinkTarget(d.conflictStudent.id, d.scanned.photoPath, d.scanned.boarding);
            } else if (action == 2 && hasCompleteNewInfo(d)) {
                Student s;
                s.cohort = d.scanned.cohort;
                s.department = d.scanned.department;
                s.className = d.scanned.className;
                s.name = d.scanned.name;
                s.boarding = d.scanned.boarding;
                s.gender = effectiveGender(d);
                s.photoPath = d.scanned.photoPath;
                outExec->newFormalStudents.append(s);
            } else if (action >= 100) {
                const int targetIdx = action - 100;
                if (targetIdx >= 0 && targetIdx < d.ambiguousTargets.size()) {
                    applyLinkTarget(d.ambiguousTargets.at(targetIdx).id,
                                    d.scanned.photoPath, d.scanned.boarding);
                } else {
                    ++outExec->skippedCount;
                }
            } else {
                ++outExec->skippedCount;
            }
        }
    }
    return true;
}

} // namespace

void MainWindow::onImportRoster()
{
    RosterStaging staging;
    const QString stagingPath = QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db"));
    if (!staging.open(stagingPath)) {
        QMessageBox::critical(this, QStringLiteral("花名册暂存库"),
                              QStringLiteral("无法打开暂存数据库：%1").arg(staging.lastError()));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("花名册暂存区"));
    dialog.resize(980, 620);
    auto *layout = new QVBoxLayout(&dialog);
    auto *summary = new QLabel(&dialog);
    summary->setWordWrap(true);
    layout->addWidget(summary);
    auto *stagingTabs = new QTabWidget(&dialog);
    auto createStagingTable = [&]() {
        auto *table = new QTableWidget(stagingTabs);
        table->setColumnCount(10);
        table->setHorizontalHeaderLabels({QStringLiteral("届数"), QStringLiteral("专业部"),
                                          QStringLiteral("班级"), QStringLiteral("姓名"),
                                          QStringLiteral("性别"), QStringLiteral("走读/住宿"),
                                          QStringLiteral("照片"), QStringLiteral("花名册来源"),
                                          QStringLiteral("补全来源"), QStringLiteral("更新时间")});
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        UiKit::configureTable(table, {
            {0, 48, 5}, {1, 86, 10}, {2, 90, 11}, {3, 66, 8}, {4, 44, 5},
            {5, 66, 8}, {6, 92, 11}, {7, 92, 11}, {8, 92, 11}, {9, 108, 12}
        });
        return table;
    };
    auto *pendingTable = createStagingTable();
    auto *readyTable = createStagingTable();
    stagingTabs->addTab(pendingTable, QStringLiteral("待补全"));
    stagingTabs->addTab(readyTable, QStringLiteral("待分发"));
    layout->addWidget(stagingTabs, 1);
    auto *workflowButtons = new QHBoxLayout;
    auto *buttons = new QHBoxLayout;
    auto *importButton = new QPushButton(QStringLiteral("导入花名册…"), &dialog);
    auto *matchTableButton = new QPushButton(QStringLiteral("导入人员表格…"), &dialog);
    auto *matchPhotosButton = new QPushButton(QStringLiteral("导入人员照片…"), &dialog);
    auto *deleteButton = new QPushButton(QStringLiteral("删除选中"), &dialog);
    auto *distributeButton = new QPushButton(QStringLiteral("将选中人员加入正式库"), &dialog);
    auto *distributeAllButton = new QPushButton(QStringLiteral("分发全部就绪人员"), &dialog);
    auto *closeButton = new QPushButton(QStringLiteral("关闭"), &dialog);
    UiKit::setButtonVariant(deleteButton, QStringLiteral("danger"));
    UiKit::setButtonVariant(distributeAllButton, QStringLiteral("primary"));
    workflowButtons->addWidget(importButton);
    workflowButtons->addWidget(matchTableButton);
    workflowButtons->addWidget(matchPhotosButton);
    workflowButtons->addStretch();
    buttons->addWidget(deleteButton);
    buttons->addStretch();
    buttons->addWidget(distributeButton);
    buttons->addWidget(distributeAllButton);
    buttons->addWidget(closeButton);
    layout->addLayout(workflowButtons);
    layout->addLayout(buttons);
    UiKit::polishDialog(&dialog);

    auto reload = [&]() {
        const QVector<StagedRosterStudent> items = staging.all();
        QVector<StagedRosterStudent> pending;
        QVector<StagedRosterStudent> ready;
        for (const auto &item : items) (item.isReady() ? ready : pending).append(item);
        auto populate = [](QTableWidget *table, const QVector<StagedRosterStudent> &rows) {
            table->setRowCount(rows.size());
            for (int row = 0; row < rows.size(); ++row) {
                const auto &item = rows.at(row);
                const QString photo = item.student.photoPath.isEmpty()
                                          ? QStringLiteral("未关联")
                                          : QFileInfo(item.student.photoPath).fileName();
                const QString updated = item.matchedAt.isEmpty() ? item.importedAt : item.matchedAt;
                const QStringList values = {item.student.cohort, item.student.department,
                                            item.student.className, item.student.name,
                                            item.student.gender, item.student.boarding, photo,
                                            item.sourceFile, item.matchedSource, updated};
                for (int column = 0; column < values.size(); ++column) {
                    auto *cellItem = new QTableWidgetItem(values.at(column));
                    if (column == 0) cellItem->setData(Qt::UserRole, item.id);
                    if (column == 6 && !item.student.photoPath.isEmpty())
                        cellItem->setToolTip(item.student.photoPath);
                    table->setItem(row, column, cellItem);
                }
            }
        };
        populate(pendingTable, pending);
        populate(readyTable, ready);
        stagingTabs->setTabText(0, QStringLiteral("待补全 %1").arg(pending.size()));
        stagingTabs->setTabText(1, QStringLiteral("待分发 %1").arg(ready.size()));
        summary->setText(QStringLiteral("暂存 %1 / 待补全 %2 / 待分发 %3")
                             .arg(items.size()).arg(pending.size()).arg(ready.size()));
        distributeButton->setEnabled(!ready.isEmpty());
        distributeAllButton->setEnabled(!ready.isEmpty());
    };
    reload();

    // 不在隐藏的 exec() 模态窗口后面继续打开文件选择器。Windows 会继续把隐藏窗口
    // 当作模态输入接收者，导致文件选择器/结果框关闭后整个进程看似“无法聚焦”。
    std::function<void()> deferredMatchingImport;
    connect(matchTableButton, &QPushButton::clicked, &dialog,
            [&]() {
                deferredMatchingImport = [this]() { onImport(); };
                dialog.accept();
            });
    connect(matchPhotosButton, &QPushButton::clicked, &dialog,
            [&]() {
                deferredMatchingImport = [this]() { onImportPhotos(); };
                dialog.accept();
            });

    connect(importButton, &QPushButton::clicked, &dialog, [&]() {
        const QStringList files = QFileDialog::getOpenFileNames(
            &dialog, QStringLiteral("选择花名册（可多选）"), rosterDefaultDirectory(),
            QStringLiteral("Excel 花名册 (*.xlsx *.xls)"));
        if (files.isEmpty()) return;
        struct ParsedRosterFile {
            QString path;
            QVector<Student> students;
        };
        QVector<ParsedRosterFile> parsedFiles;
        QStringList failures;
        QProgressDialog parsingProgress(QStringLiteral("正在解析花名册…"), QStringLiteral("取消"),
                                        0, files.size(), &dialog);
        parsingProgress.setWindowTitle(QStringLiteral("导入花名册"));
        parsingProgress.setWindowModality(Qt::WindowModal);
        parsingProgress.setMinimumDuration(0);
        for (int fileIndex = 0; fileIndex < files.size(); ++fileIndex) {
            const QString file = files.at(fileIndex);
            parsingProgress.setLabelText(QStringLiteral("正在解析 %1\n%2 / %3")
                                             .arg(QFileInfo(file).fileName())
                                             .arg(fileIndex + 1).arg(files.size()));
            parsingProgress.setValue(fileIndex);
            QApplication::processEvents();
            if (parsingProgress.wasCanceled()) break;
            QString error;
            const QVector<XlsxSheet> sheets = XlsxReader::readAllSheets(file, &error);
            const RosterImportResult parsed = parseRosterSheets(sheets, QFileInfo(file).fileName());
            if (!parsed.error.isEmpty()) {
                failures.append(QStringLiteral("%1：%2").arg(QFileInfo(file).fileName(), parsed.error));
                continue;
            }
            parsedFiles.append({file, parsed.students});
        }
        parsingProgress.setValue(files.size());
        if (parsedFiles.isEmpty()) {
            QMessageBox::warning(&dialog, QStringLiteral("花名册导入失败"),
                                 failures.isEmpty() ? QStringLiteral("没有读取到可导入的人员。")
                                                    : failures.join(QLatin1Char('\n')));
            return;
        }

        // 先展示解析结果，再由用户按“届数 → 班级”选择本次导入范围。
        QMap<QString, QMap<QString, int>> groupCounts;
        QMap<QString, QString> groupLabels;
        for (const ParsedRosterFile &parsedFile : std::as_const(parsedFiles)) {
            for (const Student &student : parsedFile.students) {
                const QString key = student.cohort + QChar(0x1f) + student.department
                                    + QChar(0x1f) + student.className;
                ++groupCounts[student.cohort][key];
                groupLabels[key] = student.className + QStringLiteral(" · ") + student.department;
            }
        }
        QDialog selector(&dialog);
        selector.setWindowTitle(QStringLiteral("选择导入的届数与班级"));
        selector.resize(620, 620);
        auto *selectorLayout = new QVBoxLayout(&selector);
        auto *tree = new QTreeWidget(&selector);
        tree->setHeaderLabels({QStringLiteral("届数 / 班级"), QStringLiteral("人数")});
        tree->setRootIsDecorated(true);
        tree->setAlternatingRowColors(true);
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        for (auto cohortIt = groupCounts.cbegin(); cohortIt != groupCounts.cend(); ++cohortIt) {
            auto *cohortItem = new QTreeWidgetItem(tree);
            cohortItem->setText(0, cohortIt.key() + QStringLiteral("届"));
            cohortItem->setFlags(cohortItem->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
            cohortItem->setCheckState(0, Qt::Checked);
            int cohortCount = 0;
            for (auto classIt = cohortIt.value().cbegin(); classIt != cohortIt.value().cend(); ++classIt) {
                auto *classItem = new QTreeWidgetItem(cohortItem);
                classItem->setText(0, groupLabels.value(classIt.key()));
                classItem->setText(1, QString::number(classIt.value()));
                classItem->setData(0, Qt::UserRole, classIt.key());
                classItem->setFlags(classItem->flags() | Qt::ItemIsUserCheckable);
                classItem->setCheckState(0, Qt::Checked);
                cohortCount += classIt.value();
            }
            cohortItem->setText(1, QString::number(cohortCount));
            cohortItem->setExpanded(true);
        }
        selectorLayout->addWidget(tree, 1);
        auto *selectorActions = new QHBoxLayout;
        auto *selectAllButton = new QPushButton(QStringLiteral("全选"), &selector);
        auto *clearAllButton = new QPushButton(QStringLiteral("清空"), &selector);
        selectorActions->addWidget(selectAllButton);
        selectorActions->addWidget(clearAllButton);
        selectorActions->addStretch();
        auto *selectorButtons = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &selector);
        selectorButtons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("导入选中班级"));
        selectorButtons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
        selectorActions->addWidget(selectorButtons);
        selectorLayout->addLayout(selectorActions);
        UiKit::polishDialog(&selector);
        auto setAllChecked = [tree](Qt::CheckState state) {
            QSignalBlocker blocker(tree);
            for (int i = 0; i < tree->topLevelItemCount(); ++i) {
                QTreeWidgetItem *cohortItem = tree->topLevelItem(i);
                cohortItem->setCheckState(0, state);
                for (int j = 0; j < cohortItem->childCount(); ++j)
                    cohortItem->child(j)->setCheckState(0, state);
            }
        };
        connect(selectAllButton, &QPushButton::clicked, &selector,
                [setAllChecked]() { setAllChecked(Qt::Checked); });
        connect(clearAllButton, &QPushButton::clicked, &selector,
                [setAllChecked]() { setAllChecked(Qt::Unchecked); });
        connect(selectorButtons, &QDialogButtonBox::accepted, &selector, &QDialog::accept);
        connect(selectorButtons, &QDialogButtonBox::rejected, &selector, &QDialog::reject);
        if (selector.exec() != QDialog::Accepted) return;

        QSet<QString> selectedGroups;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            const QTreeWidgetItem *cohortItem = tree->topLevelItem(i);
            for (int j = 0; j < cohortItem->childCount(); ++j) {
                const QTreeWidgetItem *classItem = cohortItem->child(j);
                if (classItem->checkState(0) == Qt::Checked)
                    selectedGroups.insert(classItem->data(0, Qt::UserRole).toString());
            }
        }
        if (selectedGroups.isEmpty()) {
            QMessageBox::information(&dialog, QStringLiteral("未导入"),
                                     QStringLiteral("没有选择任何届数或班级，本次未写入暂存库。"));
            return;
        }

        int imported = 0;
        int workbooks = 0;
        QProgressDialog writingProgress(QStringLiteral("正在写入选中人员…"), QStringLiteral("取消"),
                                        0, parsedFiles.size(), &dialog);
        writingProgress.setWindowTitle(QStringLiteral("导入花名册"));
        writingProgress.setWindowModality(Qt::WindowModal);
        writingProgress.setMinimumDuration(0);
        for (int fileIndex = 0; fileIndex < parsedFiles.size(); ++fileIndex) {
            const ParsedRosterFile &parsedFile = parsedFiles.at(fileIndex);
            writingProgress.setLabelText(QStringLiteral("正在写入 %1\n%2 / %3")
                                             .arg(QFileInfo(parsedFile.path).fileName())
                                             .arg(fileIndex + 1).arg(parsedFiles.size()));
            writingProgress.setValue(fileIndex);
            QApplication::processEvents();
            if (writingProgress.wasCanceled()) break;
            QVector<Student> selectedStudents;
            for (const Student &student : parsedFile.students) {
                const QString key = student.cohort + QChar(0x1f) + student.department
                                    + QChar(0x1f) + student.className;
                if (selectedGroups.contains(key)) selectedStudents.append(student);
            }
            if (selectedStudents.isEmpty()) continue;
            const int count = staging.upsert(selectedStudents, parsedFile.path);
            if (count != selectedStudents.size()) {
                failures.append(QStringLiteral("%1：写入暂存库失败（%2）")
                                    .arg(QFileInfo(parsedFile.path).fileName(), staging.lastError()));
                continue;
            }
            imported += count;
            ++workbooks;
        }
        writingProgress.setValue(parsedFiles.size());
        reload();
        QString message = QStringLiteral("已从 %1 个花名册导入 %2 个选中班级，共暂存 %3 名学生。重复人员已更新，不会重复新增。")
                              .arg(workbooks).arg(selectedGroups.size()).arg(imported);
        if (!failures.isEmpty()) message += QStringLiteral("\n\n未导入：\n%1").arg(failures.join(QLatin1Char('\n')));
        QMessageBox::information(&dialog, QStringLiteral("花名册导入完成"), message);
        logOperation(QStringLiteral("花名册人员导入"),
                     QStringLiteral("工作簿=%1 暂存=%2 失败=%3")
                         .arg(workbooks).arg(imported).arg(failures.size()));
    });
    connect(deleteButton, &QPushButton::clicked, &dialog, [&]() {
        QVector<int> ids;
        QTableWidget *table = stagingTabs->currentIndex() == 1 ? readyTable : pendingTable;
        const QModelIndexList rows = table->selectionModel()->selectedRows();
        for (const QModelIndex &index : rows)
            ids.append(table->item(index.row(), 0)->data(Qt::UserRole).toInt());
        if (ids.isEmpty()) return;
        if (QMessageBox::question(&dialog, QStringLiteral("删除暂存人员"),
                                  QStringLiteral("确定从暂存库删除选中的 %1 人吗？").arg(ids.size()))
            != QMessageBox::Yes) return;
        if (!staging.removeIds(ids))
            QMessageBox::warning(&dialog, QStringLiteral("删除失败"), staging.lastError());
        reload();
    });
    auto distribute = [&](bool allReady) {
        QVector<int> requestedIds;
        if (allReady) {
            for (int row = 0; row < readyTable->rowCount(); ++row)
                requestedIds.append(readyTable->item(row, 0)->data(Qt::UserRole).toInt());
        } else {
            const QModelIndexList rows = readyTable->selectionModel()->selectedRows();
            for (const QModelIndex &index : rows)
                requestedIds.append(readyTable->item(index.row(), 0)->data(Qt::UserRole).toInt());
        }
        if (requestedIds.isEmpty()) {
            stagingTabs->setCurrentIndex(1);
            QMessageBox::information(&dialog, QStringLiteral("待分发"),
                                     QStringLiteral("请先在“待分发”中选择需要加入正式库的人员。"));
            return;
        }
        const QSet<int> requested(requestedIds.cbegin(), requestedIds.cend());
        QVector<Student> students;
        QVector<int> distributedIds;
        QSet<QString> existing;
        for (const Student &student : m_db.getAll()) existing.insert(formalIdentity(student));
        int duplicateCount = 0;
        for (const StagedRosterStudent &item : staging.all()) {
            if (!requested.contains(item.id) || !item.isReady()) continue;
            if (existing.contains(formalIdentity(item.student))) {
                ++duplicateCount;
                continue;
            }
            students.append(item.student);
            distributedIds.append(item.id);
            existing.insert(formalIdentity(item.student));
        }
        if (students.isEmpty()) {
            QMessageBox::information(&dialog, QStringLiteral("无需分发"),
                                     duplicateCount > 0
                                         ? QStringLiteral("选中人员均已存在于正式库，暂存记录已保留供你核对。")
                                         : QStringLiteral("没有可分发的完整人员。"));
            return;
        }
        if (QMessageBox::question(&dialog, QStringLiteral("确认加入正式库"),
                                  QStringLiteral("将 %1 名已补全人员加入正式数据库？\n\n成功后，这些人员会从待分发列表移除。")
                                      .arg(students.size())) != QMessageBox::Yes) return;
        const int inserted = m_db.batchInsert(students);
        if (inserted != students.size()) {
            QMessageBox::critical(&dialog, QStringLiteral("分发失败"), m_db.lastError());
            return;
        }
        if (!staging.removeIds(distributedIds)) {
            QMessageBox::warning(&dialog, QStringLiteral("暂存库清理失败"), staging.lastError());
            return;
        }
        onRefresh();
        refreshFilters();
        refreshBadgeList();
        reload();
        logOperation(QStringLiteral("分发花名册人员"), QStringLiteral("加入正式库=%1").arg(inserted));
        QString message = QStringLiteral("已将 %1 名人员加入正式库。" ).arg(inserted);
        if (duplicateCount > 0)
            message += QStringLiteral("\n另有 %1 名人员已存在于正式库，未重复加入。" ).arg(duplicateCount);
        QMessageBox::information(&dialog, QStringLiteral("分发完成"), message);
    };
    connect(distributeButton, &QPushButton::clicked, &dialog, [&]() { distribute(false); });
    connect(distributeAllButton, &QPushButton::clicked, &dialog, [&]() { distribute(true); });
    connect(closeButton, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
    if (deferredMatchingImport) {
        deferredMatchingImport();
        // 等导入流程及其消息框完全退出后再创建新的模态窗口，避免嵌套模态焦点链。
        QTimer::singleShot(0, this, [this] {
            raise();
            activateWindow();
            onImportRoster();
        });
    }
}

#ifdef Q_OS_WIN
static QStringList pickNativeFoldersWin(QWidget *parent, const QString &title,
                                        const QString &acceptLabel, const QString &initialDir,
                                        bool *ok = nullptr)
{
    if (ok) *ok = false;
    QStringList selected;
    const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool needUninit = SUCCEEDED(hrInit);

    IFileOpenDialog *dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dialog));
    if (SUCCEEDED(hr) && dialog) {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options))) {
            dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_ALLOWMULTISELECT
                               | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        dialog->SetTitle(reinterpret_cast<LPCWSTR>(title.utf16()));
        if (!acceptLabel.isEmpty())
            dialog->SetOkButtonLabel(reinterpret_cast<LPCWSTR>(acceptLabel.utf16()));
        if (!initialDir.isEmpty()) {
            const QString nativeDir = QDir::toNativeSeparators(initialDir);
            IShellItem *folderItem = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(
                    reinterpret_cast<LPCWSTR>(nativeDir.utf16()), nullptr, IID_PPV_ARGS(&folderItem)))
                && folderItem) {
                dialog->SetFolder(folderItem);
                folderItem->Release();
            }
        }
        HWND owner = parent ? reinterpret_cast<HWND>(parent->winId()) : nullptr;
        hr = dialog->Show(owner);
        if (SUCCEEDED(hr)) {
            IShellItemArray *results = nullptr;
            if (SUCCEEDED(dialog->GetResults(&results)) && results) {
                DWORD count = 0;
                results->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem *item = nullptr;
                    if (SUCCEEDED(results->GetItemAt(i, &item)) && item) {
                        PWSTR path = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                            selected.append(QDir::fromNativeSeparators(QString::fromWCharArray(path)));
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                }
                results->Release();
            }
            if (ok) *ok = true;
        } else if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            if (ok) *ok = true;
        }
        dialog->Release();
    }
    if (needUninit) CoUninitialize();
    return selected;
}
#endif

void MainWindow::onImportPhotos()
{
    PhotoImportMode mode = PhotoImportMode::MatchAndAppend;
    if (!choosePhotoImportMode(this, &mode)) return;

    const QString initialDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    QStringList rootDirectories;
#ifdef Q_OS_WIN
    bool nativeOk = false;
    rootDirectories = pickNativeFoldersWin(
        this,
        QStringLiteral("选择一个或多个学生图片文件夹"),
        QStringLiteral("导入所选文件夹"),
        initialDir,
        &nativeOk);
    if (!nativeOk) {
        const QString fallback = QFileDialog::getExistingDirectory(
            this, QStringLiteral("选择学生图片文件夹"), initialDir,
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
        if (!fallback.isEmpty()) rootDirectories.append(fallback);
    }
#else
    const QString picked = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择学生图片文件夹"), initialDir,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (!picked.isEmpty()) rootDirectories.append(picked);
#endif
    if (rootDirectories.isEmpty()) return;

    QVector<Student> allStudents = m_db.getAll();
    RosterStaging staging;
    QVector<StagedRosterStudent> stagedStudents;
    const bool stagingReady = staging.open(
        QDir(m_databaseDir).filePath(QStringLiteral("roster_staging.db")));
    if (stagingReady) stagedStudents = staging.all();

    QSet<QString> formalKeys;
    QSet<int> readyStagingIds;
    for (const Student &student : std::as_const(allStudents))
        formalKeys.insert(formalIdentity(student));
    for (const StagedRosterStudent &item : std::as_const(stagedStudents)) {
        if (formalKeys.contains(formalIdentity(item.student)))
            continue;
        // “待分发”人员只允许补充空照片路径，不改动其已核定的身份/性别/住宿信息。
        if (item.isReady()) {
            if (!item.student.photoPath.trimmed().isEmpty())
                continue;
            readyStagingIds.insert(item.id);
        }
        Student candidate = item.student;
        candidate.id = -item.id; // 负数 ID 只在本次匹配计划中代表暂存库记录。
        allStudents.append(candidate);
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString scanError;
    const QVector<ScannedPhoto> scanned = scanPhotosForImport(allStudents, rootDirectories, &scanError);
    QApplication::restoreOverrideCursor();
    if (!scanError.isEmpty() || scanned.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("导入人员照片失败"),
                             scanError.isEmpty() ? QStringLiteral("没有扫描到可用图片。") : scanError);
        return;
    }

    bool faceAnalysisAvailable = false;
    bool genderAvailable = false;
    QString genderMethod;
    QString runtimeWarning;
    const QMap<QString, PhotoFaceAnalysis> analyses = runAnalyzePhotos(
        this, m_dbPath, scanned,
        &faceAnalysisAvailable, &genderAvailable, &genderMethod, &runtimeWarning);

    PhotoImportExecution execPlan;
    if (!showUnifiedPhotoImportDialog(
            this, allStudents, scanned, analyses, stagedStudents, mode,
            faceAnalysisAvailable, genderAvailable, genderMethod, runtimeWarning, &execPlan)) {
        return;
    }

    if (!execPlan.formalPhotoPaths.isEmpty()
        && !m_db.updatePhotoData(execPlan.formalPhotoPaths, execPlan.formalBoarding)) {
        QMessageBox::critical(this, QStringLiteral("导入人员照片失败"),
                              QStringLiteral("写入数据库失败：%1").arg(m_db.lastError()));
        return;
    }
    if (stagingReady && !execPlan.stagedUpdates.isEmpty()) {
        QMap<int, Student> pendingUpdates;
        QMap<int, QString> readyPhotoOnly;
        for (auto it = execPlan.stagedUpdates.cbegin(); it != execPlan.stagedUpdates.cend(); ++it) {
            if (readyStagingIds.contains(it.key()))
                readyPhotoOnly.insert(it.key(), it.value().photoPath);
            else
                pendingUpdates.insert(it.key(), it.value());
        }
        const QString sourceLabel = rootDirectories.join(QStringLiteral("；"));
        if (!pendingUpdates.isEmpty() && !staging.updateStudents(pendingUpdates, sourceLabel)) {
            QMessageBox::critical(this, QStringLiteral("导入人员照片失败"),
                                  QStringLiteral("更新花名册暂存人员失败：%1").arg(staging.lastError()));
            return;
        }
        if (!readyPhotoOnly.isEmpty() && !staging.updatePhotoOnly(readyPhotoOnly, sourceLabel)) {
            QMessageBox::critical(this, QStringLiteral("导入人员照片失败"),
                                  QStringLiteral("为待分发人员补充照片失败：%1").arg(staging.lastError()));
            return;
        }
    }
    int insertedCount = 0;
    if (!execPlan.newFormalStudents.isEmpty()) {
        insertedCount = m_db.batchInsert(execPlan.newFormalStudents);
        if (insertedCount != execPlan.newFormalStudents.size()) {
            QMessageBox::critical(this, QStringLiteral("新增人员失败"),
                                  QStringLiteral("写入数据库失败：%1").arg(m_db.lastError()));
            return;
        }
    }

    if (!execPlan.formalPhotoPaths.isEmpty() || insertedCount > 0)
        scheduleFaceIndex();
    onRefresh();
    if (insertedCount > 0) refreshFilters();
    refreshBadgeList();

    const int linkedTotal = execPlan.formalPhotoPaths.size() + execPlan.stagedUpdates.size();
    const QString summary = QStringLiteral("关联已有 %1 人（暂存 %2）· 新增 %3 人 · 跳过 %4 张")
                                .arg(linkedTotal)
                                .arg(execPlan.stagedUpdates.size())
                                .arg(insertedCount)
                                .arg(execPlan.skippedCount);
    showTempStatus(summary);
    QMessageBox::information(this, QStringLiteral("导入人员照片完成"),
                             QStringLiteral("已扫描 %1 张图片。\n%2")
                                 .arg(scanned.size())
                                 .arg(summary));
    logOperation(QStringLiteral("导入人员照片"),
                 QStringLiteral("目录=%1 扫描=%2 关联正式=%3 关联暂存=%4 新增=%5 跳过=%6")
                     .arg(rootDirectories.join(QStringLiteral("；")))
                     .arg(scanned.size())
                     .arg(execPlan.formalPhotoPaths.size())
                     .arg(execPlan.stagedUpdates.size())
                     .arg(insertedCount)
                     .arg(execPlan.skippedCount));
}

void MainWindow::onExportPhotoPackage()
{
    const QString destination = QFileDialog::getExistingDirectory(
        this, QStringLiteral("选择图片包保存位置"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    if (destination.isEmpty()) return;

    const QVector<Student> students = m_db.getAll();
    auto *progress = new QProgressDialog(QStringLiteral("正在导出学生图片包…"), QString(), 0, 0, this);
    progress->setWindowTitle(QStringLiteral("导出标准图片包"));
    progress->setWindowModality(Qt::WindowModal);
    progress->setCancelButton(nullptr);
    progress->setWindowFlag(Qt::WindowCloseButtonHint, false);
    progress->setMinimumDuration(0);
    progress->show();
    auto *watcher = new QFutureWatcher<PhotoPackageResult>(this);
    connect(watcher, &QFutureWatcher<PhotoPackageResult>::finished, this, [this, watcher, progress] {
        const auto result = watcher->result();
        watcher->deleteLater();
        progress->close();
        progress->deleteLater();
        if (!result.error.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("导出图片包失败"), result.error);
            return;
        }
        const QString summary = QStringLiteral("已导出 %1 张照片，跳过 %2 张")
                                    .arg(result.exported).arg(result.skipped);
        logOperation(QStringLiteral("导出标准图片包"), summary + QStringLiteral("　") + result.directory);
        showTempStatus(summary);
        QMessageBox done(QMessageBox::Information, QStringLiteral("图片包已导出"),
                         summary + QStringLiteral("\n") + QDir::toNativeSeparators(result.directory),
                         QMessageBox::Close, this);
        auto *open = done.addButton(QStringLiteral("打开文件夹"), QMessageBox::ActionRole);
        done.exec();
        if (done.clickedButton() == open) QDesktopServices::openUrl(QUrl::fromLocalFile(result.directory));
    });
    watcher->setFuture(QtConcurrent::run([students, destination] {
        return exportPhotoPackage(students, destination);
    }));
}
