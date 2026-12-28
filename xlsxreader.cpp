#include "xlsxreader.h"
#include <QFile>
#include <QXmlStreamReader>
#include <QBuffer>
#include <QMap>
#include <QTextStream>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QFileInfo>
#include <QUuid>
#include <QProcess>
#include <zlib.h>
#include <QtEndian>
#include <algorithm>

namespace {

QVector<XlsxSheet> readLegacyXls(const QString &filePath, QString *error)
{
#ifdef Q_OS_WIN
    const QString connectionName = QStringLiteral("legacy_xls_%1")
                                       .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    QVector<XlsxSheet> result;
    QStringList diagnostics;
    {
        QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QODBC"), connectionName);
        database.setDatabaseName(QStringLiteral(
            "DRIVER={Microsoft Excel Driver (*.xls, *.xlsx, *.xlsm, *.xlsb)};DBQ=%1;"
            "ReadOnly=1;Extended Properties=\"Excel 8.0;HDR=NO;IMEX=1\";")
                                     .arg(QFileInfo(filePath).absoluteFilePath()));
        if (!database.open()) {
            if (error) *error = QStringLiteral("旧版 .xls 打开失败：%1").arg(database.lastError().text());
        } else {
            QStringList tables = database.tables();
            // Qt 的 QODBC 驱动在部分 Office/ACE 版本上能查询工作表却不返回
            // SQLTables 元数据；用同一 ODBC 驱动经 PowerShell 只补取表名。
            if (tables.isEmpty()) {
                QString source = QFileInfo(filePath).absoluteFilePath();
                source.replace(QLatin1Char('\''), QStringLiteral("''"));
                const QString script = QStringLiteral(
                    "[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false);"
                    "$p='%1';$cs='Driver={Microsoft Excel Driver (*.xls, *.xlsx, *.xlsm, *.xlsb)};DBQ='+$p+';ReadOnly=1;Extended Properties=\"Excel 8.0;HDR=NO;IMEX=1\";';"
                    "$cn=New-Object System.Data.Odbc.OdbcConnection($cs);try{$cn.Open();"
                    "foreach($r in $cn.GetSchema('Tables').Rows){[Console]::WriteLine($r['TABLE_NAME'])}}finally{$cn.Close()}")
                                           .arg(source);
                QProcess metadata;
                metadata.start(QStringLiteral("powershell.exe"),
                               {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                                QStringLiteral("-Command"), script});
                if (metadata.waitForStarted(10000) && metadata.waitForFinished(30000)
                    && metadata.exitCode() == 0) {
                    tables = QString::fromUtf8(metadata.readAllStandardOutput())
                                 .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                        Qt::SkipEmptyParts);
                } else {
                    diagnostics.append(QString::fromLocal8Bit(metadata.readAllStandardError()));
                }
            }
            diagnostics.append(QStringLiteral("tables=%1").arg(tables.join(QStringLiteral("|"))));
            for (QString tableName : tables) {
                QString queryName = tableName;
                if (queryName.startsWith(QLatin1Char('\'')) && queryName.endsWith(QLatin1Char('\'')))
                    queryName = queryName.mid(1, queryName.size() - 2);
                if (!queryName.endsWith(QLatin1Char('$'))) continue;
                QString escaped = queryName;
                escaped.replace(QStringLiteral("]"), QStringLiteral("]]"));
                QSqlQuery query(database);
                if (!query.exec(QStringLiteral("SELECT * FROM [%1]").arg(escaped))) {
                    diagnostics.append(QStringLiteral("%1: %2").arg(queryName, query.lastError().text()));
                    continue;
                }
                XlsxSheet sheet;
                sheet.name = queryName.left(queryName.size() - 1);
                const int columnCount = query.record().count();
                while (query.next()) {
                    QStringList row;
                    for (int column = 0; column < columnCount; ++column)
                        row.append(query.value(column).toString());
                    while (!row.isEmpty() && row.last().trimmed().isEmpty()) row.removeLast();
                    sheet.rows.append(row);
                }
                result.append(sheet);
            }
            database.close();
        }
    }
    QSqlDatabase::removeDatabase(connectionName);
    if (result.isEmpty() && error && error->isEmpty())
        *error = QStringLiteral("旧版 .xls 中没有可读取的工作表；请检查 Microsoft Excel ODBC 驱动。%1")
                     .arg(diagnostics.isEmpty() ? QString() : QStringLiteral("\n") + diagnostics.join(QLatin1Char('\n')));
    return result;
#else
    Q_UNUSED(filePath)
    if (error) *error = QStringLiteral("当前系统不支持直接读取旧版 .xls，请另存为 .xlsx。");
    return {};
#endif
}

} // namespace

QVector<XlsxReader::ZipEntry> XlsxReader::parseZip(const QByteArray &data, QString *err)
{
    QVector<ZipEntry> entries;
    const char *p = data.constData();
    qint64 size = data.size();
    if (size < 22) return entries;
    // 从末尾找 EOCD (0x06054b50)
    qint64 eocdPos = -1;
    for (qint64 i = size - 22; i >= qMax<qint64>(0, size - 65557); --i) {
        quint32 sig = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + i));
        if (sig == 0x06054b50) { eocdPos = i; break; }
    }
    if (eocdPos < 0) { if (err) *err = "zip: EOCD not found"; return entries; }
    quint16 numEntries = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(p + eocdPos + 10));
    quint32 centralDirSize = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + eocdPos + 12));
    quint32 centralDirOffset = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + eocdPos + 16));
    qint64 pos = centralDirOffset;
    for (quint16 i = 0; i < numEntries && pos + 46 <= size; ++i) {
        quint32 sig = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + pos));
        if (sig != 0x02014b50) break;
        ZipEntry e;
        quint16 nameLen = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(p + pos + 28));
        quint16 extraLen = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(p + pos + 30));
        quint16 commentLen = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(p + pos + 32));
        e.compression = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(p + pos + 10));
        e.crc = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + pos + 16));
        e.compressedSize = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + pos + 20));
        e.uncompressedSize = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + pos + 24));
        e.localHeaderOffset = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + pos + 42));
        e.name = QString::fromUtf8(p + pos + 46, nameLen);
        pos += 46 + nameLen + extraLen + commentLen;
        entries.append(e);
    }
    return entries;
}

QByteArray XlsxReader::extractEntry(const QByteArray &zip, const ZipEntry &e, QString *err)
{
    constexpr qint64 maxEntryBytes = 256LL * 1024 * 1024;
    if (e.uncompressedSize > maxEntryBytes) {
        if (err) *err = "zip: entry too large";
        return {};
    }
    const char *p = zip.constData();
    qint64 pos = e.localHeaderOffset;
    if (pos + 30 > zip.size()) { if (err) *err = "zip: bad local header"; return QByteArray(); }
    quint32 sig = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(p + pos));
    if (sig != 0x04034b50) { if (err) *err = "zip: bad local header sig"; return QByteArray(); }
    quint16 nameLen = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(p + pos + 26));
    quint16 extraLen = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(p + pos + 28));
    qint64 dataPos = pos + 30 + nameLen + extraLen;
    if (dataPos > zip.size()) { if (err) *err = "zip: bad entry offset"; return {}; }

    if (e.compression == 0) {
        qint64 sz = e.uncompressedSize;
        if (sz <= 0 || dataPos + sz > zip.size()) {
            // stored 模式 size 未知, 读至下一个 local header 或 EOF (不做太复杂的扫描, 直接用 e.uncompressedSize)
            if (sz <= 0) sz = zip.size() - dataPos;
            sz = qMin(sz, zip.size() - dataPos);
        }
        return zip.mid(dataPos, int(sz));
    }
    if (e.compression != 8) { if (err) *err = "zip: unsupported compression"; return QByteArray(); }

    // ===== 容错解压: 不受 compressedSize 限制, 从 dataPos 开始向后喂足够多数据, 让 zlib 自己找到流结束 =====
    qint64 feedLen = qMin<qint64>(qMax<qint64>(qint64(e.compressedSize) + 64, 256),
                                  zip.size() - dataPos);
    if (feedLen <= 0) feedLen = qMax<qint64>(0, zip.size() - dataPos);
    QByteArray feed = zip.mid(dataPos, int(feedLen));

    // 预期解压大小: 先用 e.uncompressedSize, 如果是 0 或太小就分块扩容 (每次 256KB)
    qint64 expectSize = qMax<qint64>(e.uncompressedSize, qint64(1) << 20); // 至少 1MB buffer
    QByteArray out;
    out.resize(int(expectSize));

    z_stream strm;
    memset(&strm, 0, sizeof(strm));
    if (inflateInit2(&strm, -MAX_WBITS) != Z_OK) {
        if (err) *err = "zlib: init fail";
        return QByteArray();
    }
    strm.next_in = reinterpret_cast<Bytef*>(feed.data());
    strm.avail_in = uInt(feed.size());
    strm.next_out = reinterpret_cast<Bytef*>(out.data());
    strm.avail_out = uInt(out.size());

    int rc = Z_OK;
    while (rc == Z_OK) {
        rc = inflate(&strm, Z_NO_FLUSH);
        if (rc == Z_STREAM_END) break;
        if (rc == Z_BUF_ERROR && strm.avail_in == 0) {
            // 输入耗尽: 追加更多字节
            qint64 alreadyFed = feed.size();
            qint64 need = qMin<qint64>(qint64(1) << 20, zip.size() - (dataPos + alreadyFed));
            if (need <= 0) break;
            QByteArray more = zip.mid(dataPos + alreadyFed, int(need));
            if (more.isEmpty()) break;
            // 复制到新的连续 buffer (因为旧 buffer 可能 detach)
            QByteArray newFeed;
            newFeed.reserve(feed.size() + more.size());
            newFeed.append(feed);
            newFeed.append(more);
            feed = newFeed;
            strm.next_in = reinterpret_cast<Bytef*>(feed.data() + alreadyFed);
            strm.avail_in = uInt(more.size());
            rc = Z_OK;
            continue;
        }
        if (rc == Z_BUF_ERROR && strm.avail_out == 0) {
            // 输出满了: 扩容 2x
            qint64 used = strm.total_out;
            qint64 newCap = qMin(maxEntryBytes,
                                    qMax<qint64>(out.size() * 2,
                                                 out.size() + (qint64(1) << 20)));
            if (newCap <= out.size()) break;
            out.resize(int(newCap));
            strm.next_out = reinterpret_cast<Bytef*>(out.data() + used);
            strm.avail_out = uInt(newCap - used);
            rc = Z_OK;
            continue;
        }
        if (rc != Z_OK) break;
    }
    if (rc == Z_STREAM_END) {
        inflateEnd(&strm);
        out.resize(int(strm.total_out));
        return out;
    }
    // ===== 标准方式失败, 再次尝试: Z_FINISH + 严格 compressedSize =====
    inflateEnd(&strm);
    QByteArray compressed = zip.mid(dataPos, e.compressedSize);
    memset(&strm, 0, sizeof(strm));
    if (inflateInit2(&strm, -MAX_WBITS) != Z_OK) { if (err) *err = "zlib: init2 fail"; return QByteArray(); }
    strm.next_in = reinterpret_cast<Bytef*>(compressed.data());
    strm.avail_in = uInt(compressed.size());
    QByteArray out2(qMax<qint64>(e.uncompressedSize, 4096), 0);
    strm.next_out = reinterpret_cast<Bytef*>(out2.data());
    strm.avail_out = uInt(out2.size());
    rc = inflate(&strm, Z_FINISH);
    inflateEnd(&strm);
    if (rc != Z_STREAM_END) {
        if (err) {
            *err = QStringLiteral("zlib: inflate fail (rc=%1 name=%2 cSize=%3 uSize=%4)")
                       .arg(rc).arg(e.name).arg(e.compressedSize).arg(e.uncompressedSize);
        }
        return QByteArray();
    }
    out2.resize(int(strm.total_out));
    return out2;
}

static QString stripRich(const QString &s)
{
    QString out;
    out.reserve(s.size());
    bool inTag = false;
    for (QChar c : s) {
        if (c == '<') { inTag = true; continue; }
        if (c == '>') { inTag = false; continue; }
        if (!inTag) out.append(c);
    }
    return out;
}

QStringList XlsxReader::parseSharedStrings(const QByteArray &xml)
{
    QStringList out;
    QXmlStreamReader r(xml);
    while (!r.atEnd() && !r.hasError()) {
        r.readNext();
        if (r.isStartElement() && r.name() == "si") {
            QString value;
            // 直接读到对应的 </si> 就退出, 不用 depth 计数
            // (因为 <si> 内部可能有 <phoneticPr/> 等自闭合标签,
            //  depth 计数在自闭合标签上会出错: StartElement++ 但 EndElement-- 不匹配)
            while (!r.atEnd() && !r.hasError()) {
                r.readNext();
                if (r.isEndElement() && r.name() == "si") break;
                if (r.isStartElement()) {
                    if (r.name() == "t") {
                        value.append(r.readElementText());
                    } else if (r.name() == "is") {
                        value.append(stripRich(r.readElementText()));
                    }
                    // 其他子元素 (phoneticPr/rPr/r 等) 忽略, 继续读
                }
            }
            out.append(value);
        }
    }
    return out;
}

QVector<QStringList> XlsxReader::parseSheet(const QByteArray &xml, const QStringList &shared,
                                           QString *err)
{
    constexpr int maxRows = 1'048'576;
    constexpr int maxColumns = 16'384;
    QVector<QStringList> rows;
    rows.append(QStringList()); // 占位, row=1 开始
    QXmlStreamReader r(xml);
    QString curT;
    QString curCellRef;

    // <row> 的 r 属性（行号）可能也缺失；维护 lastRi 作为回退
    int lastRi = 0;
    while (!r.atEnd() && !r.hasError()) {
        r.readNext();
        if (r.isStartElement() && r.name() == "row") {
            // 解析 <row r="12"> 的行号
            qint64 rowR = 0;
            QString rowRStr = r.attributes().value("r").toString();
            for (QChar ch : rowRStr) {
                ushort u = ch.unicode();
                if (u >= '0' && u <= '9') rowR = rowR * 10 + int(u - '0');
                if (rowR > maxRows) {
                    if (err) *err = QStringLiteral("工作表行号超出 Excel 范围");
                    return {};
                }
            }
            if (rowR <= 0) rowR = lastRi + 1; // row 行号缺失: 递增
            if (rowR > maxRows) {
                if (err) *err = QStringLiteral("工作表行数超出 Excel 范围");
                return {};
            }
            lastRi = rowR;

            int lastCiInRow = 0; // 当前行的列号增量 (用于 cell 无 r 属性的 OOXML 标准写法)

            // 直接读到 </row> 退出, 不用 depth 计数 (避免自闭合标签导致 depth 错误)
            while (!r.atEnd() && !r.hasError()) {
                r.readNext();
                if (r.isEndElement() && r.name() == "row") break;
                if (r.isStartElement() && r.name() == "c") {
                    curT = r.attributes().value("t").toString();
                    curCellRef = r.attributes().value("r").toString();
                    QString val;
                    // 读到 </c> 退出
                    while (!r.atEnd() && !r.hasError()) {
                        r.readNext();
                        if (r.isEndElement() && r.name() == "c") break;
                        if (r.isStartElement()) {
                            if (r.name() == "v") {
                                val = r.readElementText();
                            } else if (r.name() == "is") {
                                val = stripRich(r.readElementText());
                            }
                        }
                    }
                    // ===== 解析 cell 坐标 (r 属性缺失时按行内 lastCi 递增) =====
                    qint64 ci = 0;
                    qint64 ri = 0;
                    if (!curCellRef.isEmpty()) {
                        bool inLetter = true;
                        for (QChar ch : curCellRef) {
                            ushort u = ch.unicode();
                            if (inLetter) {
                                if (u >= 'A' && u <= 'Z') {
                                    ci = ci * 26 + int(u - 'A' + 1);
                                    if (ci > maxColumns) {
                                        if (err) *err = QStringLiteral("单元格列号超出 Excel 范围");
                                        return {};
                                    }
                                    continue;
                                } else if (u >= 'a' && u <= 'z') {
                                    ci = ci * 26 + int(u - 'a' + 1);
                                    if (ci > maxColumns) {
                                        if (err) *err = QStringLiteral("单元格列号超出 Excel 范围");
                                        return {};
                                    }
                                    continue;
                                }
                                inLetter = false;
                            }
                            if (u >= '0' && u <= '9') ri = ri * 10 + int(u - '0');
                            if (ci > maxColumns || ri > maxRows) {
                                if (err) *err = QStringLiteral("单元格坐标超出 Excel 范围");
                                return {};
                            }
                        }
                    }
                    // cell 无 r 属性 / 解析失败: 按 OOXML row-major 规则: 同一行内紧接上一列+1; 行号继承 row 的 r
                    if (ci == 0) ci = lastCiInRow + 1;
                    if (ri == 0) ri = rowR;
                    if (ci <= 0 || ri <= 0) continue;
                    if (ci > maxColumns || ri > maxRows) {
                        if (err) *err = QStringLiteral("单元格坐标超出 Excel 范围");
                        return {};
                    }
                    lastCiInRow = ci;
                    while (rows.size() <= ri) rows.append(QStringList());
                    QStringList &rowList = rows[ri - 1];
                    while (rowList.size() < ci) rowList.append(QString());
                    QString resolved;
                    if (curT == "s") {
                        bool ok = false;
                        int idx = val.toInt(&ok);
                        if (ok && idx >= 0 && idx < shared.size())
                            resolved = shared[idx];
                    } else if (curT == "inlineStr" || curT == "str") {
                        resolved = val;
                    } else if (curT == "b") {
                        resolved = (val == "1") ? QStringLiteral("TRUE") : QStringLiteral("FALSE");
                    } else {
                        resolved = val;
                    }
                    rowList[ci - 1] = resolved;
                }
            }
        }
    }
    return rows;
}

QVector<QStringList> XlsxReader::read(const QString &filePath, QString *err)
{
    const QVector<XlsxSheet> sheets = readAllSheets(filePath, err);
    return sheets.isEmpty() ? QVector<QStringList>() : sheets.first().rows;
}

QVector<XlsxSheet> XlsxReader::readAllSheets(const QString &filePath, QString *err)
{
    if (err) err->clear();
    if (QFileInfo(filePath).suffix().compare(QStringLiteral("xls"), Qt::CaseInsensitive) == 0)
        return readLegacyXls(filePath, err);
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) { if (err) *err = f.errorString(); return {}; }
    if (f.size() > 128LL * 1024 * 1024) {
        if (err) *err = QStringLiteral("Excel 文件超过 128 MB，无法安全读取。");
        return {};
    }
    QByteArray data = f.readAll();
    f.close();
    QString zipErr;
    auto entries = parseZip(data, &zipErr);
    QMap<QString, const ZipEntry*> m;
    for (const auto &e : entries) m.insert(e.name, &e);

    // ===== 构建 ZIP 条目摘要 (用于异常诊断) =====
    auto entrySummary = [&]() -> QString {
        QStringList parts;
        parts << QStringLiteral("ZIP条目(%1):").arg(entries.size());
        static const char* interesting[] = {
            "[Content_Types].xml", "_rels/.rels",
            "xl/workbook.xml", "xl/_rels/workbook.xml.rels",
            "xl/sharedStrings.xml", "xl/styles.xml",
            "xl/worksheets/sheet1.xml", "xl/worksheets/sheet2.xml", nullptr
        };
        for (int k = 0; interesting[k]; ++k) {
            QString key = QString::fromLatin1(interesting[k]);
            auto it = m.find(key);
            if (it == m.end()) continue;
            const ZipEntry *e = *it;
            parts << QStringLiteral("  %1: compr=%2 cSize=%3 uSize=%4 off=%5")
                        .arg(key).arg(e->compression).arg(e->compressedSize).arg(e->uncompressedSize).arg(e->localHeaderOffset);
        }
        return parts.join(QStringLiteral("\n"));
    };

    QStringList shared;
    int sharedCount = 0;
    int sharedBytes = 0;
    QString sharedExtractErr;
    if (m.contains("xl/sharedStrings.xml")) {
        QByteArray ba = extractEntry(data, *m["xl/sharedStrings.xml"], &sharedExtractErr);
        sharedBytes = ba.size();
        shared = parseSharedStrings(ba);
        sharedCount = shared.size();
    }

    // 工作表显示名按 workbook.xml 中的顺序保存。样例文件的 sheetN.xml 与此顺序一致。
    QStringList sheetNames;
    if (m.contains(QStringLiteral("xl/workbook.xml"))) {
        QString workbookError;
        const QByteArray workbookXml = extractEntry(data, *m[QStringLiteral("xl/workbook.xml")], &workbookError);
        QXmlStreamReader workbookReader(workbookXml);
        while (!workbookReader.atEnd()) {
            workbookReader.readNext();
            if (workbookReader.isStartElement() && workbookReader.name() == QStringLiteral("sheet"))
                sheetNames.append(workbookReader.attributes().value(QStringLiteral("name")).toString());
        }
    }

    QVector<QPair<int, QString>> sheetEntries;
    static const QRegularExpression sheetPattern(QStringLiteral("^xl/worksheets/sheet([0-9]+)\\.xml$"));
    for (auto it = m.cbegin(); it != m.cend(); ++it) {
        const QString &name = it.key();
        const auto match = sheetPattern.match(name);
        if (match.hasMatch()) sheetEntries.append({match.captured(1).toInt(), name});
    }
    std::sort(sheetEntries.begin(), sheetEntries.end(), [](const auto &left, const auto &right) {
        return left.first < right.first;
    });
    if (sheetEntries.isEmpty()) {
        if (err) {
            QString msg = QStringLiteral("未找到工作表文件 (xl/worksheets/sheet*.xml)。ZIP条目数=%1").arg(entries.size());
            if (!zipErr.isEmpty()) msg += QStringLiteral("；ZIP错误: %1").arg(zipErr);
            if (!entries.isEmpty()) msg += QStringLiteral("\n%1").arg(entrySummary());
            *err = msg;
        }
        return {};
    }
    QVector<XlsxSheet> result;
    QStringList diagnostics;
    for (int sheetIndex = 0; sheetIndex < sheetEntries.size(); ++sheetIndex) {
        const QString sheetEntry = sheetEntries.at(sheetIndex).second;
        QString extraErr;
        const QByteArray sheetXml = extractEntry(data, *m[sheetEntry], &extraErr);
        if (sheetXml.isEmpty() && !extraErr.isEmpty()) {
            diagnostics.append(QStringLiteral("%1 解压失败: %2").arg(sheetEntry, extraErr));
            continue;
        }
        QString sheetError;
        auto rows = parseSheet(sheetXml, shared, &sheetError);
        if (!sheetError.isEmpty()) {
            if (err) *err = QStringLiteral("%1：%2").arg(sheetEntry, sheetError);
            return {};
        }
        while (!rows.isEmpty() && rows.first().isEmpty()) rows.removeFirst();
        for (auto &row : rows)
            while (!row.isEmpty() && row.last().trimmed().isEmpty()) row.removeLast();
        XlsxSheet sheet;
        sheet.name = sheetIndex < sheetNames.size() && !sheetNames.at(sheetIndex).trimmed().isEmpty()
                         ? sheetNames.at(sheetIndex).trimmed()
                         : QStringLiteral("工作表%1").arg(sheetIndex + 1);
        sheet.rows = rows;
        result.append(sheet);
    }

    // ========== 诊断: 列数异常 或 解压大小可疑 (只有几十字节说明 shared/sheet 没解压出来) ==========
    int maxCols = 0;
    int totalRows = 0;
    for (const auto &sheet : result) for (const auto &row : sheet.rows) {
        maxCols = qMax(maxCols, row.size());
        ++totalRows;
    }
    bool suspiciousSmall = (m.contains("xl/sharedStrings.xml") && sharedBytes < 100);
    if ((totalRows >= 20 && maxCols <= 2) || suspiciousSmall || !diagnostics.isEmpty()) {
        QString diag;
        QTextStream ts(&diag);
        ts << QStringLiteral("【xlsx 结构诊断】\n");
        ts << QStringLiteral("工作表=%1 总行数=%2 最大列数=%3\n").arg(result.size()).arg(totalRows).arg(maxCols);
        ts << QStringLiteral("sharedStrings.xml: 条目=%1  解压后=%2 字节  (若<100字节则共享字符串解压极可能失败)\n")
              .arg(sharedCount).arg(sharedBytes);
        if (!sharedExtractErr.isEmpty()) ts << QStringLiteral("  sharedStrings 解压错误: %1\n").arg(sharedExtractErr);
        if (!diagnostics.isEmpty()) ts << diagnostics.join(QLatin1Char('\n')) << QLatin1Char('\n');
        if (!zipErr.isEmpty()) ts << QStringLiteral("  ZIP 通用错误: %1\n").arg(zipErr);
        ts << entrySummary() << QStringLiteral("\n");

        // 如果列<3 且 row 数据量足够大, 把前 2 行原始内容也打出来 (帮助判断 cell 全空还是只有A列)
        if (maxCols <= 2 && !result.isEmpty() && result.first().rows.size() >= 3) {
            ts << QStringLiteral("\n原始单元格 (前3行):\n");
            const auto &firstRows = result.first().rows;
            for (int i = 0; i < 3 && i < firstRows.size(); ++i) {
                ts << QStringLiteral("  行%1 (%2列): ").arg(i+1).arg(firstRows[i].size());
                for (int j = 0; j < qMin(8, firstRows[i].size()); ++j) {
                    QString v = firstRows[i][j];
                    if (v.isEmpty()) v = QStringLiteral("(空)");
                    else if (v.size() > 12) v = v.left(12) + QStringLiteral("…");
                    ts << QStringLiteral("[%1]%2 ").arg(j).arg(v);
                }
                ts << QStringLiteral("\n");
            }
        }
        if (err) {
            if (!err->isEmpty()) *err += QStringLiteral("\n\n");
            *err += diag;
        }
    }
    return result;
}
