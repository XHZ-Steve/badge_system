#include "dbmanager.h"
#include "studentdialog.h"
#include "combofilter.h"
#include "uikit.h"

#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSqlQuery>

static QString inferredCohortFromClassName(const QString &className)
{
    const QRegularExpressionMatch match =
        QRegularExpression(QStringLiteral("^(\\d{2})")).match(className.trimmed());
    return match.hasMatch() ? match.captured(1) : QString();
}

// focusField: 打开后自动聚焦的字段(人员表列号: 1届数 2专业部 3班级 4姓名 5性别 6走读住宿 7照片; -1=不聚焦)
Student studentDialog(QWidget *parent, DbManager &db, const Student *src,
                      int focusField)
{
    Student s;
    if (src) s = *src;

    auto *dlg = new QDialog(parent);
    dlg->setWindowTitle(src ? QStringLiteral("编辑学生") : QStringLiteral("添加学生"));
    dlg->resize(440, 400);
    auto *fl = new QFormLayout(dlg);
    auto *eCohort = new QLineEdit(s.cohort);
    if (!src)
        eCohort->setPlaceholderText(QStringLiteral("自动识别"));

    // 专业部: 下拉（从已有专业部选，支持输入过滤候选）
    auto *eDept = new QComboBox;
    eDept->setMinimumWidth(220);
    enableComboFilter(eDept);
    for (const QString &d : db.distinctDepartments())
        eDept->addItem(d);
    if (!s.department.isEmpty()) {
        int idx = eDept->findText(s.department);
        if (idx >= 0) eDept->setCurrentIndex(idx);
        else eDept->setCurrentText(s.department);
    }

    // 班级: 下拉（从已有班级选，支持输入过滤候选）
    auto *eClass = new QComboBox;
    eClass->setMinimumWidth(220);
    enableComboFilter(eClass);
    // 初始: 显示所有班级 (按专业部筛选更友好, 先填全部, 专业部变化后再筛)
    for (const QString &c : db.distinctClasses())
        eClass->addItem(c);
    if (!s.className.isEmpty()) {
        int idx = eClass->findText(s.className);
        if (idx >= 0) eClass->setCurrentIndex(idx);
        else eClass->setCurrentText(s.className);
    }

    auto *deptHint = new QLabel;
    UiKit::setTone(deptHint, QStringLiteral("muted"));
    deptHint->hide();

    auto *eName = new QLineEdit(s.name);
    auto *eGender = new QComboBox;
    eGender->addItem(QStringLiteral("未填写"), QString());
    eGender->addItem(QStringLiteral("男"), QStringLiteral("男"));
    eGender->addItem(QStringLiteral("女"), QStringLiteral("女"));
    if (s.gender == QStringLiteral("男")) eGender->setCurrentIndex(1);
    else if (s.gender == QStringLiteral("女")) eGender->setCurrentIndex(2);
    else if (!src) eGender->setCurrentIndex(1);
    else eGender->setCurrentIndex(0);
    auto *eBoarding = new QComboBox;
    eBoarding->addItem(QStringLiteral("走读")); eBoarding->addItem(QStringLiteral("住宿"));
    if (s.boarding == QStringLiteral("住宿")) eBoarding->setCurrentIndex(1);
    auto *ePhoto = new QLineEdit(s.photoPath);
    ePhoto->setPlaceholderText(QStringLiteral("照片路径"));
    auto *btnPickPhoto = new QPushButton(QStringLiteral("选择照片…"));
    btnPickPhoto->setAutoDefault(false);
    auto *photoRow = new QWidget;
    auto *photoLayout = new QHBoxLayout(photoRow);
    photoLayout->setContentsMargins(0, 0, 0, 0);
    photoLayout->setSpacing(6);
    photoLayout->addWidget(ePhoto, 1);
    photoLayout->addWidget(btnPickPhoto);

    QObject::connect(btnPickPhoto, &QPushButton::clicked, dlg, [dlg, ePhoto, &db] {
        QString startDir;
        const QString current = ePhoto->text().trimmed();
        if (!current.isEmpty()) {
            const QFileInfo fi(current);
            if (fi.isDir()) startDir = fi.absoluteFilePath();
            else if (fi.dir().exists()) startDir = fi.absolutePath();
        }
        if (startDir.isEmpty()) {
            const QString dbFile = db.database().databaseName();
            if (!dbFile.isEmpty() && dbFile != QStringLiteral(":memory:")) {
                const QFileInfo dbInfo(dbFile);
                if (dbInfo.dir().exists()) startDir = dbInfo.absolutePath();
            }
        }
        const QString chosen = QFileDialog::getOpenFileName(
            dlg,
            QStringLiteral("选择学生照片"),
            startDir,
            QStringLiteral("图片文件 (*.jpg *.jpeg *.png *.bmp *.webp);;所有文件 (*.*)"));
        if (!chosen.isEmpty())
            ePhoto->setText(chosen);
    });

    fl->addRow(QStringLiteral("届数:"), eCohort);
    fl->addRow(QStringLiteral("专业部:"), eDept);
    fl->addRow(QStringLiteral("班级:"), eClass);
    fl->addRow(QString(), deptHint);
    fl->addRow(QStringLiteral("姓名:"), eName);
    fl->addRow(QStringLiteral("性别:"), eGender);
    fl->addRow(QStringLiteral("走读/住宿:"), eBoarding);
    fl->addRow(QStringLiteral("照片路径:"), photoRow);

    // 额外字段(导入表格中的自定义表头列)编辑区: 每个已有字段一行
    QStringList extraFieldNames;
    QVector<QLineEdit*> extraFieldEdits;
    QStringList efs = db.extraFields();
    QMap<QString, QString> srcExtras = src ? db.extrasOf(src->id) : QMap<QString, QString>();
    for (const QString &fn : efs) {
        auto *le = new QLineEdit(srcExtras.value(fn));
        fl->addRow(fn + QStringLiteral(":"), le);
        extraFieldNames.append(fn);
        extraFieldEdits.append(le);
    }

    // 专业部变化 → 只过滤属于该专业部的班级
    QObject::connect(eDept, &QComboBox::currentTextChanged, dlg, [&](const QString &newDept){
        QString curClass = eClass->currentText();
        eClass->blockSignals(true);
        eClass->clear();
        QStringList classes = db.distinctClasses(newDept.trimmed());
        // 加上全部班级, 但优先展示该专业部下的
        QSet<QString> seen;
        for (const QString &c : classes) { seen.insert(c); eClass->addItem(c); }
        for (const QString &c : db.distinctClasses())
            if (!seen.contains(c)) eClass->addItem(c);
        int idx = eClass->findText(curClass);
        if (idx >= 0) eClass->setCurrentIndex(idx);
        else if (!curClass.isEmpty()) eClass->setCurrentText(curClass);
        eClass->blockSignals(false);
    });

    // 班级变化 → 自动查询对应专业部并回填 (若唯一)
    QObject::connect(eClass, &QComboBox::currentTextChanged, dlg, [&](const QString &newClass){
        QString cls = newClass.trimmed();
        if (!src && eCohort->text().trimmed().isEmpty())
            eCohort->setText(inferredCohortFromClassName(cls));
        if (cls.isEmpty()) {
            deptHint->clear();
            UiKit::setTone(deptHint, QStringLiteral("muted"));
            deptHint->hide();
            return;
        }
        QSqlQuery q(db.database());
        q.prepare(QStringLiteral("SELECT DISTINCT department FROM students WHERE class_name=? AND department<>''"));
        q.addBindValue(cls);
        QStringList depts;
        if (q.exec()) while (q.next()) depts << q.value(0).toString();
        if (depts.size() == 1) {
            deptHint->setText(QStringLiteral("已自动匹配专业部: %1").arg(depts[0]));
            UiKit::setTone(deptHint, QStringLiteral("ok"));
            deptHint->hide();
            if (eDept->currentText().trimmed() != depts[0]) {
                int idx = eDept->findText(depts[0]);
                eDept->blockSignals(true);
                if (idx >= 0) eDept->setCurrentIndex(idx);
                else eDept->setCurrentText(depts[0]);
                eDept->blockSignals(false);
            }
        } else if (depts.size() > 1) {
            deptHint->setText(QStringLiteral("该班级对应多个专业部: %1").arg(depts.join(QStringLiteral("、"))));
            UiKit::setTone(deptHint, QStringLiteral("warn"));
            deptHint->show();
        } else {
            deptHint->setText(QStringLiteral("新班级: 请确认专业部填写正确"));
            UiKit::setTone(deptHint, QStringLiteral("accent"));
            deptHint->show();
        }
    });

    auto *ok = new QPushButton(QStringLiteral("确定"));
    auto *cancel = new QPushButton(QStringLiteral("取消"));
    fl->addRow(UiKit::makeDialogFooter(ok, cancel));
    UiKit::polishDialog(dlg);

    Student out;
    QObject::connect(ok, &QPushButton::clicked, dlg, [&]{
        if (eName->text().trimmed().isEmpty()) {
            QMessageBox::warning(dlg, QStringLiteral("提示"), QStringLiteral("姓名不能为空"));
            return;
        }
        out.cohort = eCohort->text().trimmed();
        out.department = eDept->currentText().trimmed();
        out.className = eClass->currentText().trimmed();
        // 新增人员允许省略届数：优先保留手填值，仅在空值时从班级开头提取两位数字。
        if (!src && out.cohort.isEmpty())
            out.cohort = inferredCohortFromClassName(out.className);
        // 保存前再做一次班级→专业部联动兜底, 确保关联正确
        if (!out.className.isEmpty() && out.department.isEmpty()) {
            QSqlQuery q(db.database());
            q.prepare(QStringLiteral("SELECT DISTINCT department FROM students WHERE class_name=? AND department<>''"));
            q.addBindValue(out.className);
            if (q.exec() && q.next()) out.department = q.value(0).toString();
        }
        out.name = eName->text().trimmed();
        out.gender = eGender->currentData().toString();
        out.boarding = eBoarding->currentText();
        out.photoPath = ePhoto->text().trimmed();
        // 额外字段: 非空值才保存
        for (int i = 0; i < extraFieldNames.size(); ++i) {
            QString v = extraFieldEdits[i]->text().trimmed();
            if (!v.isEmpty()) out.extras.insert(extraFieldNames[i], v);
        }
        dlg->accept();
    });
    QObject::connect(cancel, &QPushButton::clicked, dlg, &QDialog::reject);

    // 双击字段联动: 打开后自动聚焦到对应字段的可编辑控件并全选文本, 便于直接输入替换
    if (focusField >= 1 && focusField <= 7) {
        QWidget *fw = nullptr;
        switch (focusField) {
        case 1: fw = eCohort; break;
        case 2: fw = eDept; break;
        case 3: fw = eClass; break;
        case 4: fw = eName; break;
        case 5: fw = eGender; break;
        case 6: fw = eBoarding; break;
        case 7: fw = ePhoto; break;
        }
        if (fw) {
            fw->setFocus();
            if (auto *le = qobject_cast<QLineEdit*>(fw))
                le->selectAll();
            else if (auto *cb = qobject_cast<QComboBox*>(fw)) {
                if (cb->lineEdit()) cb->lineEdit()->selectAll();
            }
        }
    }

    if (dlg->exec() != QDialog::Accepted) { Student empty; empty.id = -1; return empty; }
    return out;
}
