#include "mainwindow.h"

#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTextStream>
#include <QVBoxLayout>

#include <cstring>
#include <zlib.h>

// ========== XLSX 模板生成 ==========
namespace {
    // Raw deflate 压缩 (ZIP 使用 raw deflate, 无 zlib 头尾)
    QByteArray deflateRaw(const QByteArray &data)
    {
        z_stream strm;
        memset(&strm, 0, sizeof(strm));
        if (deflateInit2(&strm, Z_DEFAULT_COMPRESSION, Z_DEFLATED,
                         -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
            return QByteArray();
        strm.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data.constData()));
        strm.avail_in = data.size();
        QByteArray out;
        out.reserve(data.size() + 1024);
        char buf[16384];
        int rc = Z_OK;
        do {
            strm.next_out = reinterpret_cast<Bytef*>(buf);
            strm.avail_out = sizeof(buf);
            rc = deflate(&strm, Z_FINISH);
            out.append(buf, sizeof(buf) - strm.avail_out);
        } while (rc == Z_OK);
        deflateEnd(&strm);
        if (rc != Z_STREAM_END) return QByteArray();
        return out;
    }

    QString xmlEscape(const QString &s)
    {
        QString out;
        out.reserve(s.size());
        for (QChar c : s) {
            switch (c.unicode()) {
            case '<': out += QStringLiteral("&lt;"); break;
            case '>': out += QStringLiteral("&gt;"); break;
            case '&': out += QStringLiteral("&amp;"); break;
            case '"': out += QStringLiteral("&quot;"); break;
            default: out += c;
            }
        }
        return out;
    }

    inline void putLE16(QByteArray &ba, quint16 v)
    { ba.append(char(v & 0xFF)); ba.append(char((v >> 8) & 0xFF)); }
    inline void putLE32(QByteArray &ba, quint32 v)
    { ba.append(char(v & 0xFF)); ba.append(char((v >> 8) & 0xFF));
      ba.append(char((v >> 16) & 0xFF)); ba.append(char((v >> 24) & 0xFF)); }

    struct ZipEntry {
        QString name;
        QByteArray data;
    };

    QByteArray buildZip(const QVector<ZipEntry> &entries)
    {
        QByteArray zip;
        QByteArray centralDir;
        for (const auto &e : entries) {
            QByteArray comp = deflateRaw(e.data);
            bool useDeflate = !comp.isEmpty() && comp.size() < e.data.size();
            QByteArray fileData = useDeflate ? comp : e.data;
            quint16 compMethod = useDeflate ? 8 : 0;
            quint32 crc = crc32(0L, Z_NULL, 0);
            crc = crc32(crc, reinterpret_cast<const Bytef*>(e.data.constData()), e.data.size());
            QByteArray nameUtf8 = e.name.toUtf8();
            quint16 nameLen = quint16(nameUtf8.size());

            qint64 localOffset = zip.size();
            putLE32(zip, 0x04034b50);
            putLE16(zip, 20);
            putLE16(zip, 0);
            putLE16(zip, compMethod);
            putLE16(zip, 0);
            putLE16(zip, 0);
            putLE32(zip, crc);
            putLE32(zip, quint32(fileData.size()));
            putLE32(zip, quint32(e.data.size()));
            putLE16(zip, nameLen);
            putLE16(zip, 0);
            zip.append(nameUtf8);
            zip.append(fileData);

            putLE32(centralDir, 0x02014b50);
            putLE16(centralDir, 20);
            putLE16(centralDir, 20);
            putLE16(centralDir, 0);
            putLE16(centralDir, compMethod);
            putLE16(centralDir, 0);
            putLE16(centralDir, 0);
            putLE32(centralDir, crc);
            putLE32(centralDir, quint32(fileData.size()));
            putLE32(centralDir, quint32(e.data.size()));
            putLE16(centralDir, nameLen);
            putLE16(centralDir, 0);
            putLE16(centralDir, 0);
            putLE16(centralDir, 0);
            putLE16(centralDir, 0);
            putLE32(centralDir, 0);
            putLE32(centralDir, quint32(localOffset));
            centralDir.append(nameUtf8);
        }

        qint64 centralDirOffset = zip.size();
        quint16 numEntries = quint16(entries.size());
        zip.append(centralDir);
        putLE32(zip, 0x06054b50);
        putLE16(zip, 0);
        putLE16(zip, 0);
        putLE16(zip, numEntries);
        putLE16(zip, numEntries);
        putLE32(zip, quint32(centralDir.size()));
        putLE32(zip, quint32(centralDirOffset));
        putLE16(zip, 0);
        return zip;
    }

    QString colLetter(int col)
    {
        QString s;
        while (col > 0) {
            int rem = (col - 1) % 26;
            s.prepend(QChar('A' + rem));
            col = (col - 1) / 26;
        }
        return s;
    }

    QByteArray buildXlsx(const QVector<QStringList> &rows)
    {
        QString sheetXml = QStringLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
            "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
            "<sheetData>");
        for (int r = 0; r < rows.size(); ++r) {
            sheetXml += QStringLiteral("<row r=\"%1\">").arg(r + 1);
            const QStringList &row = rows[r];
            for (int c = 0; c < row.size(); ++c) {
                QString ref = colLetter(c + 1) + QString::number(r + 1);
                sheetXml += QStringLiteral("<c r=\"%1\" t=\"inlineStr\"><is><t").arg(ref);
                if (row[c].isEmpty() || row[c].startsWith(' ') || row[c].endsWith(' '))
                    sheetXml += QStringLiteral(" xml:space=\"preserve\"");
                sheetXml += QStringLiteral(">%1</t></is></c>").arg(xmlEscape(row[c]));
            }
            sheetXml += QStringLiteral("</row>");
        }
        sheetXml += QStringLiteral("</sheetData></worksheet>");

        QVector<ZipEntry> entries;
        auto addEntry = [&](const QString &name, const QString &content) {
            ZipEntry e;
            e.name = name;
            e.data = content.toUtf8();
            entries.append(e);
        };

        addEntry(QStringLiteral("[Content_Types].xml"),
                 QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                                "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
                                "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
                                "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
                                "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
                                "</Types>"));
        addEntry(QStringLiteral("_rels/.rels"),
                 QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                                "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
                                "</Relationships>"));
        addEntry(QStringLiteral("xl/workbook.xml"),
                 QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                "<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
                                "xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
                                "<sheets><sheet name=\"Sheet1\" sheetId=\"1\" r:id=\"rId1\"/></sheets>"
                                "</workbook>"));
        addEntry(QStringLiteral("xl/_rels/workbook.xml.rels"),
                 QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
                                "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                                "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
                                "</Relationships>"));
        addEntry(QStringLiteral("xl/worksheets/sheet1.xml"), sheetXml);

        return buildZip(entries);
    }
}

void MainWindow::onGenerateTemplate()
{
    const QStringList headers = {
        QStringLiteral("届数"), QStringLiteral("专业部"), QStringLiteral("班级"),
        QStringLiteral("姓名"), QStringLiteral("性别"), QStringLiteral("走读/住宿")
    };
    const QVector<QStringList> sampleRows = {
        headers,
        {QStringLiteral("24"), QStringLiteral("信息技术部"), QStringLiteral("24计算机1班"), QStringLiteral("张三"), QStringLiteral("男"), QStringLiteral("住宿")},
        {QStringLiteral("23"), QStringLiteral("现代服务部"), QStringLiteral("23商贸班"), QStringLiteral("李四"), QStringLiteral("女"), QStringLiteral("走读")},
        {QStringLiteral("25"), QStringLiteral("机电工程部"), QStringLiteral("25机电班"), QStringLiteral("王五"), QStringLiteral("男"), QStringLiteral("住宿")}
    };

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("生成导入模板"));
    auto *vl = new QVBoxLayout(&dlg);
    vl->addWidget(new QLabel(QStringLiteral("选择模板文件格式（已内置 3 条示例行）："), &dlg));
    auto *btnXlsx = new QPushButton(QStringLiteral("Excel 模板 (.xlsx，推荐)"), &dlg);
    auto *btnCsv = new QPushButton(QStringLiteral("CSV 模板 (.csv)"), &dlg);
    auto *btnCancel = new QPushButton(QStringLiteral("取消"), &dlg);
    btnXlsx->setProperty("variant", QStringLiteral("primary"));
    auto *row = new QHBoxLayout;
    row->addWidget(btnXlsx);
    row->addWidget(btnCsv);
    row->addWidget(btnCancel);
    vl->addLayout(row);
    QObject::connect(btnCancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    int choice = 0;
    QObject::connect(btnXlsx, &QPushButton::clicked, &dlg, [&] { choice = 2; dlg.accept(); });
    QObject::connect(btnCsv, &QPushButton::clicked, &dlg, [&] { choice = 1; dlg.accept(); });
    if (dlg.exec() != QDialog::Accepted || choice == 0) return;

    const QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    const QString f = (choice == 1)
        ? QFileDialog::getSaveFileName(this, QStringLiteral("保存 CSV 模板"),
                                       desktop + QStringLiteral("/人员信息模板.csv"),
                                       QStringLiteral("CSV 文本 (*.csv)"))
        : QFileDialog::getSaveFileName(this, QStringLiteral("保存 Excel 模板"),
                                       desktop + QStringLiteral("/人员信息模板.xlsx"),
                                       QStringLiteral("Excel 文件 (*.xlsx)"));
    if (f.isEmpty()) return;

    bool ok = false;
    QString errMsg;
    if (choice == 1) {
        QString csv;
        for (const QStringList &line : sampleRows)
            csv += line.join(QLatin1Char(',')) + QStringLiteral("\r\n");
        QFile out(f);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(QByteArray::fromHex("efbbbf") + csv.toUtf8());
            out.close();
            ok = true;
        } else {
            errMsg = out.errorString();
        }
    } else {
        const QByteArray xlsxData = buildXlsx(sampleRows);
        if (!xlsxData.isEmpty()) {
            QFile out(f);
            if (out.open(QIODevice::WriteOnly)) {
                out.write(xlsxData);
                out.close();
                ok = true;
            } else {
                errMsg = out.errorString();
            }
        } else {
            errMsg = QStringLiteral("构建 xlsx 失败");
        }
    }

    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("生成失败"), errMsg);
        return;
    }
    logOperation(QStringLiteral("生成表格模板"),
                 QStringLiteral("文件=%1 格式=%2")
                     .arg(QFileInfo(f).fileName(), choice == 1 ? QStringLiteral("CSV") : QStringLiteral("XLSX")));
    showTempStatus(QStringLiteral("模板已保存：%1").arg(QFileInfo(f).fileName()));
    QMessageBox::information(this, QStringLiteral("模板已生成"),
                             QStringLiteral("已保存到：\n%1\n填写后通过「文件 → 导入人员表格」即可导入。").arg(f));
}

void MainWindow::onExportExcel()
{
    if (!m_table || m_table->rowCount() == 0) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("当前人员列表为空，没有可导出的数据。"));
        return;
    }

    QString defaultName = QStringLiteral("人员名单_%1.xlsx")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出当前人员列表"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)).filePath(defaultName),
        QStringLiteral("Excel 文件 (*.xlsx)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(QStringLiteral(".xlsx"), Qt::CaseInsensitive)) path += QStringLiteral(".xlsx");

    QVector<QStringList> rows;
    rows.reserve(m_table->rowCount() + 1);
    rows.append({QStringLiteral("届数"), QStringLiteral("专业部"), QStringLiteral("班级"),
                 QStringLiteral("姓名"), QStringLiteral("性别"), QStringLiteral("走读/住宿"),
                 QStringLiteral("照片路径")});
    for (int row = 0; row < m_table->rowCount(); ++row) {
        QStringList values;
        for (int column = 1; column <= 7; ++column)
            values.append(m_table->item(row, column) ? m_table->item(row, column)->text() : QString());
        rows.append(values);
    }

    const QByteArray data = buildXlsx(rows);
    QFile file(path);
    if (data.isEmpty() || !file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
        QMessageBox::warning(this, QStringLiteral("导出失败"),
                             QStringLiteral("无法写入 Excel 文件，请检查目标文件是否被占用。"));
        return;
    }
    file.close();
    logOperation(QStringLiteral("导出Excel"),
                 QStringLiteral("%1 人 → %2").arg(m_table->rowCount()).arg(path));
    QMessageBox::information(this, QStringLiteral("导出完成"),
                             QStringLiteral("已导出当前列表中的 %1 人：\n%2")
                                 .arg(m_table->rowCount()).arg(path));
}
