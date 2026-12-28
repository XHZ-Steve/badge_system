#include "mainwindow.h"
#include "studentfilter.h"
#include "combofilter.h"
#include "badgetaglineedit.h"

#include <QComboBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QFutureWatcher>
#include <QSignalBlocker>
#include <QtConcurrent>
#include <algorithm>

// ========== TAB2 胸卡制作 ==========
void MainWindow::prepareFiltersForEditedStudent(const Student &student)
{
    auto clearToAll = [](QComboBox *combo) {
        if (!combo) return;
        combo->blockSignals(true);
        const int allIndex = combo->findData(QString());
        combo->setCurrentIndex(allIndex >= 0 ? allIndex : -1);
        if (allIndex < 0) combo->clearEditText();
        combo->blockSignals(false);
    };

    // 人员管理：只清除实际排斥修改后学生的条件，保留其余筛选。
    const QString personKeyword = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    if (!StudentFilter::studentMatchesKeyword(student, personKeyword) && m_searchEdit) {
        m_searchEdit->blockSignals(true);
        m_searchEdit->clear();
        m_searchEdit->blockSignals(false);
    }
    const QString personBoarding = comboFilterValue(m_boardingCombo, QStringLiteral("全部"));
    if (!personBoarding.isEmpty() && personBoarding != student.boarding) clearToAll(m_boardingCombo);
    const QString personGender = comboFilterValue(m_genderCombo, QStringLiteral("全部"));
    if (!personGender.isEmpty() && personGender != student.gender) clearToAll(m_genderCombo);
    const QString personDept = comboFilterValue(m_deptCombo, QStringLiteral("全部"));
    if (!personDept.isEmpty() && personDept != student.department) clearToAll(m_deptCombo);

    // 胸卡制作：从最具体的姓名/关键字向班级、专业部检查，仅清除失配层级。
    QStringList departments = comboTags(m_badgeDeptCombo);
    QStringList classes = comboTags(m_badgeClassCombo);
    QStringList nameTags = comboTags(m_badgeNameCombo);
    QString name = comboFilterValue(m_badgeNameCombo, QString());
    const QString badgeKeyword = m_badgeSearchEdit ? m_badgeSearchEdit->text().trimmed() : QString();
    const QString boarding = m_boardingFilter();

    if (!nameTags.isEmpty() && !StudentFilter::matchesAnyTag(student.name, nameTags)) {
        if (auto *tags = comboTagEdit(m_badgeNameCombo)) tags->clearTags(false);
        nameTags.clear();
    }
    if (!name.isEmpty() && !StudentFilter::matchesTerm(student.name, name)) {
        name.clear();
        m_badgeNameCombo->blockSignals(true);
        m_badgeNameCombo->setCurrentIndex(-1);
        m_badgeNameCombo->clearEditText();
        m_badgeNameCombo->blockSignals(false);
    }
    if (!StudentFilter::studentMatchesKeyword(student, badgeKeyword) && m_badgeSearchEdit) {
        m_badgeSearchEdit->blockSignals(true);
        m_badgeSearchEdit->clear();
        m_badgeSearchEdit->blockSignals(false);
    }
    if (!boarding.isEmpty() && boarding != student.boarding) {
        m_chkDay->blockSignals(true);
        m_chkBoard->blockSignals(true);
        m_chkDay->setChecked(false);
        m_chkBoard->setChecked(false);
        m_chkDay->blockSignals(false);
        m_chkBoard->blockSignals(false);
    }
    if (!StudentFilter::matchesAnyTag(student.className, classes)) {
        if (auto *tags = comboTagEdit(m_badgeClassCombo)) tags->clearTags(false);
        classes.clear();
    }
    if (!StudentFilter::matchesAnyTag(student.department, departments)) {
        if (auto *tags = comboTagEdit(m_badgeDeptCombo)) tags->clearTags(false);
        departments.clear();
    }

    const QVector<Student> all = m_db.getAll();
    auto uniqueSorted = [](QStringList values) {
        values.removeAll(QString());
        values.removeDuplicates();
        values.sort(Qt::CaseInsensitive);
        return values;
    };
    QStringList departmentCandidates;
    QStringList classCandidates;
    QStringList nameCandidates;
    for (const Student &candidate : all) {
        departmentCandidates << candidate.department;
        if (StudentFilter::matchesAnyTag(candidate.department, departments))
            classCandidates << candidate.className;
        if (StudentFilter::matchesAnyTag(candidate.department, departments)
            && StudentFilter::matchesAnyTag(candidate.className, classes)
            && (m_boardingFilter().isEmpty() || candidate.boarding == m_boardingFilter()))
            nameCandidates << candidate.name;
    }
    departmentCandidates = uniqueSorted(departmentCandidates);
    classCandidates = uniqueSorted(classCandidates);
    nameCandidates = uniqueSorted(nameCandidates);

    auto refill = [](QComboBox *combo, const QStringList &values, const QString &selected = QString()) {
        combo->blockSignals(true);
        combo->clear();
        for (const QString &value : values) combo->addItem(value, value);
        const int index = selected.isEmpty() ? -1 : combo->findData(selected);
        combo->setCurrentIndex(index);
        if (index < 0) combo->clearEditText();
        combo->blockSignals(false);
    };
    refill(m_badgeDeptCombo, departmentCandidates);
    refill(m_badgeClassCombo, classCandidates);
    refill(m_badgeNameCombo, nameCandidates, name);
}

void MainWindow::refreshFilters()
{
    // “全部”仅作为输入框提示；下拉列表只展示数据库中的真实候选。
    if (auto *tags = comboTagEdit(m_badgeDeptCombo)) tags->clearTags(false);
    m_badgeDeptCombo->blockSignals(true);
    m_badgeDeptCombo->clear();
    for (const QString &d : m_db.distinctDepartments())
        m_badgeDeptCombo->addItem(d, d);
    m_badgeDeptCombo->setCurrentIndex(-1);
    m_badgeDeptCombo->clearEditText();
    m_badgeDeptCombo->blockSignals(false);

    if (auto *tags = comboTagEdit(m_badgeClassCombo)) tags->clearTags(false);
    m_badgeClassCombo->blockSignals(true);
    m_badgeClassCombo->clear();
    for (const QString &c : m_db.distinctClasses()) m_badgeClassCombo->addItem(c, c);
    m_badgeClassCombo->setCurrentIndex(-1);
    m_badgeClassCombo->clearEditText();
    m_badgeClassCombo->blockSignals(false);

    if (auto *tags = comboTagEdit(m_badgeNameCombo)) tags->clearTags(false);
    m_badgeNameCombo->blockSignals(true);
    m_badgeNameCombo->clear();
    for (const QString &n : m_db.distinctNames()) m_badgeNameCombo->addItem(n, n);
    m_badgeNameCombo->setCurrentIndex(-1);
    m_badgeNameCombo->clearEditText();
    m_badgeNameCombo->blockSignals(false);
    refreshBadgeList();
}

QString MainWindow::m_boardingFilter() const
{
    bool d = m_chkDay->isChecked();
    bool b = m_chkBoard->isChecked();
    if (d && !b) return QStringLiteral("走读");
    if (!d && b) return QStringLiteral("住宿");
    return QString();
}

// 专业部变化：刷新当前范围内可选班级与姓名。DISTINCT 查询有索引，直接执行更稳定。
void MainWindow::onBadgeDeptChanged()
{
    const QStringList departments = comboTags(m_badgeDeptCombo);
    QStringList classes;
    if (departments.isEmpty()) {
        classes = m_db.distinctClasses();
    } else {
        for (const Student &student : m_db.getAll())
            if (StudentFilter::matchesAnyTag(student.department, departments) && !classes.contains(student.className))
                classes.append(student.className);
        classes.sort(Qt::CaseInsensitive);
    }
    m_badgeClassCombo->blockSignals(true);
    m_badgeClassCombo->clear();
    for (const QString &c : classes) m_badgeClassCombo->addItem(c, c);
    m_badgeClassCombo->setCurrentIndex(-1);
    m_badgeClassCombo->clearEditText();
    m_badgeClassCombo->blockSignals(false);
    onBadgeClassChanged();
}

// 班级或住宿类型变化：姓名下拉始终包含当前筛选范围内的全部真实候选。
void MainWindow::onBadgeClassChanged()
{
    const QStringList departments = comboTags(m_badgeDeptCombo);
    const QStringList classes = comboTags(m_badgeClassCombo);
    const QString boarding = m_boardingFilter();
    QStringList names;
    for (const Student &student : m_db.getAll()) {
        if (!StudentFilter::matchesAnyTag(student.department, departments)) continue;
        if (!StudentFilter::matchesAnyTag(student.className, classes)) continue;
        if (!boarding.isEmpty() && student.boarding != boarding) continue;
        if (!names.contains(student.name)) names.append(student.name);
    }
    names.sort(Qt::CaseInsensitive);
    if (auto *tags = comboTagEdit(m_badgeNameCombo)) tags->clearTags(false);
    m_badgeNameCombo->blockSignals(true);
    m_badgeNameCombo->clear();
    for (const QString &n : names) m_badgeNameCombo->addItem(n, n);
    m_badgeNameCombo->setCurrentIndex(-1);
    m_badgeNameCombo->clearEditText();
    m_badgeNameCombo->blockSignals(false);
    onBadgeNameChanged();
}

void MainWindow::onBadgeBoardingChanged() { onBadgeClassChanged(); }

void MainWindow::onBadgeNameChanged() { refreshBadgeList(); }

void MainWindow::selectRecognizedBadge(const Student &student)
{
    m_badgeSearchTimer.stop();
    m_pendingBadgeNames.clear();
    prepareFiltersForEditedStudent(student);
    const QSignalBlocker blocker(m_badgeNameCombo);
    m_badgeNameCombo->setCurrentIndex(m_badgeNameCombo->findData(student.name));
    m_pendingPhotoBadgeId = student.id;
    refreshBadgeList();
}

// 胸卡制作页列表刷新: 后台线程查询(SQLite 独立连接), 完成后回到主线程重建表格,
// 避免大数据量下界面卡死; generation 计数器丢弃过期结果(用户快速输入时)
void MainWindow::refreshBadgeList()
{
    const QStringList departments = comboTags(m_badgeDeptCombo);
    const QStringList classes = comboTags(m_badgeClassCombo);
    QStringList names = comboTags(m_badgeNameCombo);
    const QString typedName = comboFilterValue(m_badgeNameCombo, QString());
    if (!typedName.isEmpty() && !names.contains(typedName))
        names.append(typedName);
    QString boarding = m_boardingFilter();
    QString kw = m_badgeSearchEdit ? m_badgeSearchEdit->text().trimmed() : QString();
    const bool useAdvancedKw = StudentFilter::containsAdvancedFilter(kw);

    const int gen = ++m_searchGeneration;
    const QString dbPath = m_dbPath;
    const int photoId = m_pendingPhotoBadgeId;
    auto *watcher = new QFutureWatcher<QVector<Student>>(this);
    connect(watcher, &QFutureWatcher<QVector<Student>>::finished, this,
            [this, watcher, gen]() {
                QVector<Student> list = watcher->result();
                watcher->deleteLater();
                if (gen != m_searchGeneration) return; // 已过期, 丢弃
                applyBadgeList(list);
            });
    watcher->setFuture(QtConcurrent::run([dbPath, departments, classes, names, boarding, kw, useAdvancedKw, photoId]() {
        if (photoId > 0) {
            const auto rows = DbManager::queryBackground(dbPath, QString(), QString(), QString(), QString(), QString());
            const auto match = std::find_if(rows.cbegin(), rows.cend(),
                                            [photoId](const Student &student) { return student.id == photoId; });
            return match == rows.cend() ? QVector<Student>{} : QVector<Student>{*match};
        }
        const QString sqlKw = useAdvancedKw ? QString() : kw;
        QVector<Student> rows = DbManager::queryBackground(dbPath, QString(), QString(), boarding, sqlKw, QString());
        if (departments.isEmpty() && classes.isEmpty() && names.isEmpty() && !useAdvancedKw) return rows;
        QVector<Student> filtered;
        filtered.reserve(rows.size());
        for (const Student &student : rows) {
            if (!StudentFilter::matchesAnyTag(student.department, departments)) continue;
            if (!StudentFilter::matchesAnyTag(student.className, classes)) continue;
            if (!StudentFilter::matchesAnyTag(student.name, names)) continue;
            if (useAdvancedKw && !StudentFilter::studentMatchesKeyword(student, kw)) continue;
            filtered.append(student);
        }
        return filtered;
    }));
}

// 胸卡制作页关键字搜索: 停止输入 200ms 后刷新
void MainWindow::onBadgeSearchChanged()
{
    m_badgeSearchTimer.start();
}

// 人员管理页关键字实时搜索: 停止输入 250ms 后刷新
void MainWindow::onPersonSearchChanged()
{
    m_personSearchTimer.start();
}

// 根据数据库中的额外字段动态更新胸卡搜索框提示
void MainWindow::updateSearchHint()
{
    if (!m_badgeSearchEdit) return;
    QStringList f = m_db.extraFields();
    QString tip = QStringLiteral("空格=且，逗号(, / ，)=或，支持正则表达式（如: ^张|李）");
    if (!f.isEmpty()) {
        tip += QStringLiteral("\n额外字段: %1").arg(f.join(QStringLiteral("、")));
        m_badgeSearchEdit->setPlaceholderText(
            QStringLiteral("空格=且，逗号=或，支持正则 · %1").arg(f.join(QStringLiteral("/"))));
    } else {
        m_badgeSearchEdit->setPlaceholderText(
            QStringLiteral("空格=且，逗号=或，支持正则"));
    }
    m_badgeSearchEdit->setToolTip(tip);
}
