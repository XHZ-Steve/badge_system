#include "studentimport.h"
#include "xlsxreader.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <initializer_list>

namespace StudentImport {
namespace {

static bool isPureChinese(const QString &s)
{
    if (s.isEmpty()) return false;
    for (QChar ch : s) {
        // 中日韩统一表意文字 (常用汉字范围)
        ushort u = ch.unicode();
        bool cjk = (u >= 0x4E00 && u <= 0x9FFF) || (u >= 0x3400 && u <= 0x4DBF)
                   || (u >= 0xF900 && u <= 0xFAFF);
        if (!cjk) return false;
    }
    return true;
}

static bool parseStudentRow(const QStringList &row, Student &out)
{
    if (row.size() < 2) return false;
    QString cohort, dept, className, name, gender, boarding;

    auto isIdentified = [&](const QString &c) {
        return c == gender || c == boarding || c == cohort || c == dept || c == className || c == name;
    };

    // 第一遍: 识别确定性高的字段
    for (const QString &cell : row) {
        QString c = cell.trimmed();
        if (c.isEmpty()) continue;

        if (gender.isEmpty() && (c == QStringLiteral("男") || c == QStringLiteral("女"))) {
            gender = c; continue;
        }
        if (boarding.isEmpty() && (c == QStringLiteral("走读") || c == QStringLiteral("住宿"))) {
            boarding = c; continue;
        }
        // 届数: 2-4位纯数字 (1位数字通常是序号, 不作为届数)
        if (cohort.isEmpty() && c.length() >= 2 && c.length() <= 4) {
            bool pureNum = true;
            for (QChar ch : c) if (!ch.isDigit()) { pureNum = false; break; }
            if (pureNum) { cohort = c; continue; }
        }
        if (dept.isEmpty() && c.length() > 2 &&
            (c.contains(QStringLiteral("部")) || c.contains(QStringLiteral("专业")) || c.contains(QStringLiteral("系")) || c.contains(QStringLiteral("学院")))) {
            dept = c; continue;
        }
        // 班级: 含"班"字 (不限长度)
        if (className.isEmpty() && c.contains(QStringLiteral("班"))) {
            className = c; continue;
        }
    }

    // 第二遍: 识别班级(数字开头且含字母/中文, 如 "23计1")
    for (const QString &cell : row) {
        QString c = cell.trimmed();
        if (c.isEmpty() || isIdentified(c)) continue;
        if (className.isEmpty() && c.length() >= 2 &&
            c[0].isDigit() && c.contains(QRegularExpression(QStringLiteral("[A-Za-z\\u4e00-\\u9fa5]")))) {
            className = c; continue;
        }
    }

    // 第三遍: 找姓名 (纯中文 2-6字, 优先 2-4字常见姓名)
    for (int pass = 0; pass < 2 && name.isEmpty(); ++pass) {
        int minLen = 2;
        int maxLen = (pass == 0) ? 4 : 6;
        for (const QString &cell : row) {
            QString c = cell.trimmed();
            if (c.isEmpty() || isIdentified(c)) continue;
            if (name.isEmpty() && c.length() >= minLen && c.length() <= maxLen && isPureChinese(c)) {
                name = c; break;
            }
        }
    }

    // fallback: 姓名仍为空, 取剩余未识别中第一个非纯数字非"走读/住宿/男/女"的字段
    if (name.isEmpty()) {
        for (const QString &cell : row) {
            QString c = cell.trimmed();
            if (c.isEmpty() || isIdentified(c)) continue;
            // 排除纯数字 (可能是届数/序号)
            bool pureNum = !c.isEmpty();
            for (QChar ch : c) if (!ch.isDigit()) { pureNum = false; break; }
            if (pureNum) continue;
            name = c; break;
        }
    }

    // fallback: 班级仍为空
    if (className.isEmpty()) {
        for (const QString &cell : row) {
            QString c = cell.trimmed();
            if (c.isEmpty() || isIdentified(c) || c == name) continue;
            // 跳过纯中文 2-4 字(大概率是姓名)
            if (isPureChinese(c) && c.length() >= 2 && c.length() <= 4 && c != name) continue;
            bool pureNum = !c.isEmpty();
            for (QChar ch : c) if (!ch.isDigit()) { pureNum = false; break; }
            if (pureNum) continue;
            className = c; break;
        }
    }

    // fallback: 专业部仍为空
    if (dept.isEmpty()) {
        for (const QString &cell : row) {
            QString c = cell.trimmed();
            if (c.isEmpty() || isIdentified(c) || c == name || c == className) continue;
            dept = c; break;
        }
    }

    if (name.isEmpty()) return false;
    out.cohort = cohort;
    out.department = dept;
    out.className = className;
    out.name = name;
    out.gender = gender;
    out.boarding = boarding;
    return true;
}

// 按表头列名精确映射: 把第一行表头解析成 字段名->列索引 的映射, 后续数据行直接按列取值
static int matchHeaderCol(const QStringList &header, std::initializer_list<const wchar_t *> keywords)
{
    for (int i = 0; i < header.size(); ++i) {
        QString h = header[i].trimmed();
        if (h.isEmpty()) continue;
        for (const wchar_t *kw : keywords) {
            if (h.contains(QString::fromWCharArray(kw)))
                return i;
        }
    }
    return -1;
}

static HeaderMap buildHeaderMap(const QStringList &header)
{
    HeaderMap m;
    m.colCohort   = matchHeaderCol(header, {L"届数", L"年级", L"届"});
    m.colDept     = matchHeaderCol(header, {L"专业部", L"专业", L"部", L"院系", L"系", L"学院"});
    m.colClass    = matchHeaderCol(header, {L"班级", L"班"});
    m.colName     = matchHeaderCol(header, {L"姓名", L"名字", L"学生"});
    m.colGender   = matchHeaderCol(header, {L"性别"});
    m.colBoarding = matchHeaderCol(header, {L"走读", L"住宿", L"寄宿", L"住校", L"类型"});
    if (m.colName >= 0) m.valid = true; // 只要姓名列找到了就认为是标准表头

    // 收集未映射到标准字段的列 -> 动态额外字段(如 学号/电话/民族等), 可参与关键字搜索
    QSet<int> used = { m.colCohort, m.colDept, m.colClass, m.colName, m.colGender, m.colBoarding };
    for (int i = 0; i < header.size(); ++i) {
        if (used.contains(i)) continue;
        QString h = header[i].trimmed();
        if (h.isEmpty()) continue;
        m.extraCols.append(i);
        m.extraNames.append(h);
    }
    return m;
}

static bool parseStudentByHeader(const QStringList &row, const HeaderMap &hm, Student &out)
{
    auto cellAt = [&](int idx) -> QString {
        return (idx >= 0 && idx < row.size()) ? row[idx].trimmed() : QString();
    };
    QString name = cellAt(hm.colName);
    if (name.isEmpty()) return false;
    out.name = name;
    out.cohort = cellAt(hm.colCohort);
    out.department = cellAt(hm.colDept);
    out.className = cellAt(hm.colClass);
    out.gender = cellAt(hm.colGender);
    out.boarding = cellAt(hm.colBoarding);
    // 走读住宿列可能写成"走读/住宿"(一整列合并标题), 再精确判断单元格值
    if (!out.boarding.isEmpty()) {
        if (out.boarding.contains(QStringLiteral("走读")) && !out.boarding.contains(QStringLiteral("住宿")))
            out.boarding = QStringLiteral("走读");
        else if (out.boarding.contains(QStringLiteral("住宿")) && !out.boarding.contains(QStringLiteral("走读")))
            out.boarding = QStringLiteral("住宿");
    }
    if (!out.gender.isEmpty()) {
        if (out.gender.contains(QStringLiteral("男")) && !out.gender.contains(QStringLiteral("女")))
            out.gender = QStringLiteral("男");
        else if (out.gender.contains(QStringLiteral("女")))
            out.gender = QStringLiteral("女");
    }
    // 额外字段: 未映射到标准列的表头列, 按列名存入 extras
    for (int i = 0; i < hm.extraCols.size(); ++i) {
        QString v = cellAt(hm.extraCols[i]);
        if (!v.isEmpty())
            out.extras.insert(hm.extraNames[i], v);
    }
    return true;
}

// ========== CSV 解析 (纯文本零依赖, 兼容性 100%) ==========
// 解析一个带引号的 CSV 行, 支持 "" 转义双引号, 支持单元格内换行
static QStringList parseCsvLine(const QString &text, int &pos)
{
    QStringList out;
    QString field;
    bool inQuote = false;
    while (pos < text.size()) {
        QChar ch = text[pos];
        if (inQuote) {
            if (ch == L'"') {
                if (pos + 1 < text.size() && text[pos + 1] == L'"') {
                    // "" 转义为单个 "
                    field.append(L'"');
                    pos += 2;
                    continue;
                }
                inQuote = false;
                ++pos;
                continue;
            }
            field.append(ch);
            ++pos;
            continue;
        }
        // not in quote
        if (ch == L'"') {
            inQuote = true;
            ++pos;
            continue;
        }
        if (ch == L',') {
            out.append(field);
            field.clear();
            ++pos;
            continue;
        }
        if (ch == L'\r' || ch == L'\n') {
            break;
        }
        field.append(ch);
        ++pos;
    }
    out.append(field);
    // 跳到下一行开头
    while (pos < text.size() && (text[pos] == L'\r' || text[pos] == L'\n')) ++pos;
    return out;
}

static QVector<QStringList> readCsv(const QString &filePath)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QByteArray raw = f.readAll();
    f.close();
    QString text;
    // 自动检测编码: 带 BOM 用 BOM 指示, 否则尝试 UTF-8, 失败则 GBK
    if (raw.startsWith("\xEF\xBB\xBF")) {
        text = QString::fromUtf8(raw.constData() + 3, raw.size() - 3);
    } else if (raw.startsWith("\xFF\xFE")) {
        text = QString::fromUtf16(reinterpret_cast<const char16_t*>(raw.constData() + 2),
                                  (raw.size() - 2) / 2);
    } else {
        // 先按 UTF-8 解码
        text = QString::fromUtf8(raw);
        // 如果存在大量 replacement char, 当作 GBK (用系统本地 8 位代码页)
        int bad = 0;
        for (QChar c : text) if (c.unicode() == 0xFFFD) ++bad;
        if (bad > text.size() / 10) {
            text = QString::fromLocal8Bit(raw); // Windows 中文系统: GBK
        }
    }
    QVector<QStringList> rows;
    int pos = 0;
    while (pos < text.size()) {
        QStringList line = parseCsvLine(text, pos);
        // 裁剪末尾空列
        while (!line.isEmpty() && line.last().trimmed().isEmpty()) line.removeLast();
        if (!line.isEmpty()) rows.append(line);
    }
    return rows;
}

} // namespace

QVector<QStringList> readRows(const QString &filePath, QString *error)
{
    if (QFileInfo(filePath).suffix().compare(QStringLiteral("csv"), Qt::CaseInsensitive) == 0)
        return readCsv(filePath);
    return XlsxReader::read(filePath, error);
}

ParsedRows parseRows(const QVector<QStringList> &rows)
{
    ParsedRows result;
    if (!rows.isEmpty()) {
        result.header = buildHeaderMap(rows.first());
        if (result.header.valid) result.startRow = 1;
    }
    for (int i = result.startRow; i < rows.size(); ++i) {
        const QStringList &row = rows[i];
        if (row.isEmpty()) continue;
        Student student;
        bool parsed = false;
        if (result.header.valid)
            parsed = parseStudentByHeader(row, result.header, student);
        if (!parsed) parsed = parseStudentRow(row, student);
        if (parsed) result.students.append(student);
    }
    return result;
}

} // namespace StudentImport
