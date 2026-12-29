#include "tableimport.h"
#include "accesscontrolimport.h"
#include "rosterimporter.h"
#include "studentimport.h"

#include <QFileInfo>
#include <QRegularExpression>

namespace TableImport {
namespace {

QString normalizedCohort(QString value)
{
    value = value.trimmed();
    value.remove(QRegularExpression(QStringLiteral("[届级年]$")));
    static const QRegularExpression fourDigit(QStringLiteral("^20([0-9]{2})$"));
    const auto match = fourDigit.match(value);
    return match.hasMatch() ? match.captured(1) : value;
}

QString stripCohortPrefix(QString className, const QString &cohort)
{
    className = className.trimmed();
    const QString normCohort = normalizedCohort(cohort);
    if (!normCohort.isEmpty() && className.startsWith(normCohort))
        className.remove(0, normCohort.size());
    return className.trimmed();
}

QString leadingCohortFromClass(const QString &className)
{
    static const QRegularExpression pattern(QStringLiteral("^([0-9]{2})"));
    const auto match = pattern.match(className.trimmed());
    return match.hasMatch() ? match.captured(1) : QString();
}

QString personnelNumberOf(const Student &student)
{
    return student.extras.value(QStringLiteral("人员编号")).trimmed();
}

QString identityKey(const Student &student)
{
    const QString cohort = normalizedCohort(student.cohort);
    const QString cls = stripCohortPrefix(student.className, cohort);
    return cohort + QChar(0x1f) + cls + QChar(0x1f) + student.name.trimmed();
}

QString dedupeKey(const Student &student)
{
    const QString num = personnelNumberOf(student);
    if (!num.isEmpty())
        return QStringLiteral("#NO:") + num;
    return QStringLiteral("#ID:") + identityKey(student);
}

bool sheetsHaveBoardingColumn(const QVector<XlsxSheet> &sheets)
{
    for (const XlsxSheet &sheet : sheets) {
        const int scanRows = qMin(sheet.rows.size(), 5);
        for (int r = 0; r < scanRows; ++r) {
            for (const QString &cell : sheet.rows.at(r)) {
                if (cell.contains(QStringLiteral("走读")) || cell.contains(QStringLiteral("住宿"))
                    || cell.contains(QStringLiteral("寄宿")) || cell.contains(QStringLiteral("住校"))) {
                    return true;
                }
            }
        }
    }
    return false;
}

QVector<XlsxSheet> filteredSheets(const LoadedWorkbook &wb, const QSet<int> &selected)
{
    if (selected.isEmpty()) return wb.sheets;
    QVector<XlsxSheet> out;
    for (int i = 0; i < wb.sheets.size(); ++i) {
        if (selected.contains(i)) out.append(wb.sheets.at(i));
    }
    return out;
}

} // namespace

QString formatDisplayName(TableFormat format)
{
    switch (format) {
    case TableFormat::AccessControl: return QStringLiteral("门禁人员数据");
    case TableFormat::Roster: return QStringLiteral("多表花名册");
    case TableFormat::StandardTable: return QStringLiteral("通用人员表格");
    case TableFormat::Auto:
    default: return QStringLiteral("自动识别");
    }
}

LoadedWorkbook loadWorkbook(const QString &filePath)
{
    LoadedWorkbook wb;
    wb.filePath = filePath;
    const QFileInfo fi(filePath);
    wb.fileName = fi.fileName();
    if (!fi.isFile()) {
        wb.error = QStringLiteral("文件不存在：%1").arg(wb.fileName);
        return wb;
    }

    const QString ext = fi.suffix().toLower();
    if (ext == QStringLiteral("csv")) {
        QString err;
        const QVector<QStringList> rows = StudentImport::readRows(filePath, &err);
        if (rows.isEmpty()) {
            wb.error = err.isEmpty() ? QStringLiteral("CSV 文件为空或无法读取。") : err;
            return wb;
        }
        wb.sheets.append({fi.completeBaseName(), rows});
    } else {
        QString err;
        wb.sheets = XlsxReader::readAllSheets(filePath, &err);
        if (wb.sheets.isEmpty()) {
            wb.error = err.isEmpty() ? QStringLiteral("表格为空或无法解析。") : err;
            return wb;
        }
    }

    // 1) Access Control export (works for both .xlsx and .csv)
    for (const XlsxSheet &sheet : std::as_const(wb.sheets)) {
        const AccessControlImportResult ac = parseAccessControlRows(sheet.rows);
        if (ac.error.isEmpty() && (!ac.students.isEmpty() || ac.sourceRows > 0)) {
            wb.detectedFormat = TableFormat::AccessControl;
            return wb;
        }
    }

    // 2) Multi-sheet school roster (no boarding column)
    if (wb.sheets.size() >= 1 && !sheetsHaveBoardingColumn(wb.sheets)) {
        const RosterImportResult roster = parseRosterSheets(wb.sheets, wb.fileName);
        if (roster.error.isEmpty() && !roster.students.isEmpty()) {
            wb.detectedFormat = TableFormat::Roster;
            return wb;
        }
    }

    // 3) Generic personnel table
    wb.detectedFormat = TableFormat::StandardTable;
    return wb;
}

ParsedTable parseWorkbook(const LoadedWorkbook &wb,
                          TableFormat format,
                          const QSet<int> &selectedSheetIndices)
{
    ParsedTable result;
    const TableFormat effective = (format == TableFormat::Auto) ? wb.detectedFormat : format;
    result.format = effective;

    const QVector<XlsxSheet> sheets = filteredSheets(wb, selectedSheetIndices);
    if (sheets.isEmpty()) {
        result.error = QStringLiteral("未选择任何工作表。");
        return result;
    }

    if (effective == TableFormat::AccessControl) {
        QString lastError;
        bool anyMatched = false;
        for (const XlsxSheet &sheet : sheets) {
            const AccessControlImportResult ac = parseAccessControlRows(sheet.rows);
            if (!ac.error.isEmpty()) {
                lastError = ac.error;
                continue;
            }
            anyMatched = true;
            result.sourceRows += ac.sourceRows;
            result.skippedNonStudents += ac.skippedNonStudents;
            result.skippedInvalid += ac.skippedInvalidStudents;
            result.students.append(ac.students);
        }
        if (!anyMatched) {
            result.error = lastError.isEmpty()
                ? QStringLiteral("未识别到门禁数据表头（需包含人员编号、组织名称、人员名称、性别）。")
                : lastError;
        } else if (result.students.isEmpty()) {
            result.error = QStringLiteral("已检查 %1 行，排除非学生 %2 行，有效学生 0 人。")
                               .arg(result.sourceRows)
                               .arg(result.skippedNonStudents);
        }
        for (const Student &s : std::as_const(result.students)) {
            for (auto it = s.extras.cbegin(); it != s.extras.cend(); ++it) {
                if (!result.extraFields.contains(it.key()))
                    result.extraFields.append(it.key());
            }
        }
        return result;
    }

    if (effective == TableFormat::Roster) {
        const RosterImportResult roster = parseRosterSheets(sheets, wb.fileName);
        result.students = roster.students;
        result.sourceRows = roster.students.size() + roster.skippedRows;
        result.skippedInvalid = roster.skippedRows;
        result.error = roster.error;
        return result;
    }

    // StandardTable
    for (const XlsxSheet &sheet : sheets) {
        if (sheet.rows.isEmpty()) continue;
        const StudentImport::ParsedRows parsed = StudentImport::parseRows(sheet.rows);
        result.sourceRows += qMax(0, sheet.rows.size() - parsed.startRow);
        result.skippedInvalid += qMax(0, sheet.rows.size() - parsed.startRow - parsed.students.size());
        for (const QString &extraName : parsed.header.extraNames) {
            if (!result.extraFields.contains(extraName))
                result.extraFields.append(extraName);
        }
        for (Student s : parsed.students) {
            if (s.cohort.trimmed().isEmpty())
                s.cohort = leadingCohortFromClass(s.className);
            result.students.append(s);
        }
    }
    if (result.students.isEmpty())
        result.error = QStringLiteral("未识别到任何有效人员记录。");
    return result;
}

ImportPlan planImport(const QVector<Student> &incoming,
                      const QVector<Student> &existingFormal,
                      const QMap<int, QMap<QString, QString>> &existingExtras,
                      DuplicateStrategy strategy,
                      const RosterStaging *staging,
                      bool reconcileStaging,
                      bool stagingOnly)
{
    ImportPlan plan;

    // 1) Dedupe inside incoming batch
    QVector<Student> deduped;
    deduped.reserve(incoming.size());
    QSet<QString> seenIncoming;
    for (const Student &s : incoming) {
        const QString key = dedupeKey(s);
        if (seenIncoming.contains(key)) {
            ++plan.inFileDuplicateCount;
            ++plan.skipCount;
            PlannedRow pr;
            pr.action = RowAction::SkipDuplicate;
            pr.student = s;
            pr.detail = QStringLiteral("文件内重复");
            plan.rows.append(pr);
            continue;
        }
        seenIncoming.insert(key);
        deduped.append(s);
    }

    // 2) Optional roster staging reconciliation
    QVector<Student> formalCandidates = deduped;
    if (reconcileStaging && staging) {
        plan.stagingReconciliation = staging->reconcile(deduped);
        for (const Student &matched : std::as_const(plan.stagingReconciliation.matchedStudents)) {
            PlannedRow pr;
            pr.action = RowAction::StageResolve;
            pr.student = matched;
            pr.detail = QStringLiteral("补全暂存区 → 待分发");
            plan.rows.append(pr);
        }
        formalCandidates = stagingOnly ? QVector<Student>{}
                                       : plan.stagingReconciliation.unmatchedStudents;
    }

    // 3) Index existing formal DB students
    QMap<int, Student> existingById;
    QMap<QString, int> idByNumber;
    QMap<QString, int> idByIdentity;
    QMap<QString, QVector<int>> idsByClassName;
    for (Student s : existingFormal) {
        s.extras = existingExtras.value(s.id, s.extras);
        existingById.insert(s.id, s);
        const QString num = personnelNumberOf(s);
        if (!num.isEmpty() && !idByNumber.contains(num))
            idByNumber.insert(num, s.id);
        const QString idKey = identityKey(s);
        if (!idByIdentity.contains(idKey))
            idByIdentity.insert(idKey, s.id);
        const QString cnKey = s.className.trimmed() + QChar(0x1f) + s.name.trimmed();
        idsByClassName[cnKey].append(s.id);
    }

    auto findExistingId = [&](const Student &s) -> int {
        const QString num = personnelNumberOf(s);
        if (!num.isEmpty()) {
            const int byNum = idByNumber.value(num, 0);
            if (byNum > 0) return byNum;
        }
        const int byId = idByIdentity.value(identityKey(s), 0);
        if (byId > 0) return byId;
        if (s.cohort.trimmed().isEmpty()) {
            const QString cnKey = s.className.trimmed() + QChar(0x1f) + s.name.trimmed();
            const QVector<int> matches = idsByClassName.value(cnKey);
            if (matches.size() == 1) return matches.first();
        }
        return 0;
    };

    for (const Student &s : std::as_const(formalCandidates)) {
        const int existingId = findExistingId(s);
        if (existingId <= 0) {
            PlannedRow pr;
            pr.action = RowAction::Insert;
            pr.student = s;
            pr.detail = QStringLiteral("新增");
            plan.rows.append(pr);
            plan.toInsert.append(s);
            ++plan.insertCount;
            continue;
        }

        const Student current = existingById.value(existingId);
        if (strategy == DuplicateStrategy::SkipExisting) {
            PlannedRow pr;
            pr.action = RowAction::SkipDuplicate;
            pr.student = s;
            pr.existingId = existingId;
            pr.detail = QStringLiteral("库中已有，已跳过");
            plan.rows.append(pr);
            ++plan.skipCount;
            continue;
        }

        Student merged = current;
        QStringList changes;
        auto mergeField = [&](QString Student::*field, const QString &label) {
            const QString curVal = (merged.*field).trimmed();
            const QString incVal = (s.*field).trimmed();
            if (incVal.isEmpty()) return;
            if (strategy == DuplicateStrategy::FillEmpty) {
                if (curVal.isEmpty()) {
                    merged.*field = incVal;
                    changes.append(label);
                }
            } else {
                if (curVal != incVal) {
                    merged.*field = incVal;
                    changes.append(curVal.isEmpty()
                                       ? label
                                       : QStringLiteral("%1(%2→%3)").arg(label, curVal, incVal));
                }
            }
        };

        mergeField(&Student::cohort, QStringLiteral("届数"));
        mergeField(&Student::department, QStringLiteral("专业部"));
        mergeField(&Student::className, QStringLiteral("班级"));
        mergeField(&Student::name, QStringLiteral("姓名"));
        mergeField(&Student::gender, QStringLiteral("性别"));
        mergeField(&Student::boarding, QStringLiteral("住宿"));
        // Never overwrite an existing non-empty photoPath with empty.
        if (merged.photoPath.trimmed().isEmpty() && !s.photoPath.trimmed().isEmpty()) {
            merged.photoPath = s.photoPath.trimmed();
            changes.append(QStringLiteral("照片"));
        }

        for (auto it = s.extras.cbegin(); it != s.extras.cend(); ++it) {
            const QString incVal = it.value().trimmed();
            if (incVal.isEmpty()) continue;
            const QString curVal = merged.extras.value(it.key()).trimmed();
            if (strategy == DuplicateStrategy::FillEmpty) {
                if (curVal.isEmpty()) {
                    merged.extras.insert(it.key(), incVal);
                    changes.append(it.key());
                }
            } else {
                if (curVal != incVal) {
                    merged.extras.insert(it.key(), incVal);
                    changes.append(it.key());
                }
            }
        }

        if (changes.isEmpty()) {
            PlannedRow pr;
            pr.action = RowAction::SkipDuplicate;
            pr.student = current;
            pr.existingId = existingId;
            pr.detail = strategy == DuplicateStrategy::FillEmpty
                ? QStringLiteral("信息已完整，无需补全")
                : QStringLiteral("内容相同，无需更新");
            plan.rows.append(pr);
            ++plan.skipCount;
        } else {
            PlannedRow pr;
            pr.action = RowAction::Update;
            pr.student = merged;
            pr.existingId = existingId;
            pr.detail = (strategy == DuplicateStrategy::FillEmpty
                             ? QStringLiteral("补全：")
                             : QStringLiteral("更新："))
                        + changes.join(QStringLiteral("、"));
            plan.rows.append(pr);
            plan.toUpdate.append(merged);
            // Update local snapshot so later duplicate keys see merged state.
            existingById.insert(existingId, merged);
            ++plan.updateCount;
        }
    }

    return plan;
}

} // namespace TableImport
