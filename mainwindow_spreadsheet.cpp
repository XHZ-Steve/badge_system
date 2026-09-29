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
    QStringList headers = {
        QStringLiteral("届数"), QStringLiteral("专业部"), QStringLiteral("班级"),
        QStringLiteral("姓名"), QStringLiteral("性别"), QStringLiteral("走读/住宿")
    };

    // 弹出选择: xlsx 或 csv (CSV 兼容性最好, 推荐)
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("选择模板格式"));
    auto *vl = new QVBoxLayout(&dlg);
    vl->addWidget(new QLabel(QStringLiteral(
        "推荐选择【CSV】格式 (兼容性 100%):\n"
        " • 在任何 Excel/WPS/记事本 中都能正常打开编辑\n"
        " • 导入程序时 100% 不会出现 xlsx 解析不出列的问题\n\n"
        "XLSX 格式仅用于需要美观样式或发送给他人使用时。")));
    auto *btnCsv = new QPushButton(QStringLiteral("生成 CSV 模板 (推荐)"));
    auto *btnXlsx = new QPushButton(QStringLiteral("生成 XLSX 模板"));
    auto *btnCancel = new QPushButton(QStringLiteral("取消"));
    auto *row = new QHBoxLayout;
    row->addWidget(btnCsv);
    row->addWidget(btnXlsx);
    row->addWidget(btnCancel);
    vl->addLayout(row);
    QObject::connect(btnCancel, &QPushButton::clicked, &dlg, [&]{ dlg.reject(); });
    int choice = 0; // 1=CSV, 2=XLSX
    QObject::connect(btnCsv, &QPushButton::clicked, &dlg, [&]{ choice = 1; dlg.accept(); });
    QObject::connect(btnXlsx, &QPushButton::clicked, &dlg, [&]{ choice = 2; dlg.accept(); });
    if (dlg.exec() != QDialog::Accepted || choice == 0) return;

    QString desktop = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    QString f;
    if (choice == 1) {
        f = QFileDialog::getSaveFileName(this, QStringLiteral("保存 CSV 模板"),
            desktop + QStringLiteral("/人员信息模板.csv"),
            QStringLiteral("CSV 文本 (*.csv)"));
    } else {
        f = QFileDialog::getSaveFileName(this, QStringLiteral("保存 Excel 模板"),
            desktop + QStringLiteral("/人员信息模板.xlsx"),
            QStringLiteral("Excel 文件 (*.xlsx)"));
    }
    if (f.isEmpty()) return;

    bool ok = false;
    QString errMsg;
    if (choice == 1) {
        // CSV: 带 BOM 保证 Excel 打开不乱码; 表头一行, 下面加 3 行示例
        QString csv;
        csv += QStringLiteral("\xEF\xBB\xBF"); // UTF-8 BOM
        csv += headers.join(QStringLiteral(","));
        csv += QStringLiteral("\r\n");
        // 3 行示例
        csv += QStringLiteral("24,信息技术部,24计算机1班,张三,男,住宿\r\n");
        csv += QStringLiteral("23,现代服务部,23商贸班,李四,女,走读\r\n");
        csv += QStringLiteral("25,机电工程部,25机电班,王五,男,住宿\r\n");
        QFile out(f);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(csv.toUtf8());
            out.close();
            ok = true;
        } else {
            errMsg = out.errorString();
        }
    } else {
        QVector<QStringList> rows;
        rows.append(headers);
        QByteArray xlsxData = buildXlsx(rows);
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
        QMessageBox::warning(this, QStringLiteral("失败"),
            QStringLiteral("生成模板失败: %1").arg(errMsg));
        return;
    }
    logOperation(QStringLiteral("生成表格模板"),
                 QStringLiteral("文件=%1 格式=%2").arg(QFileInfo(f).fileName()).arg(choice == 1 ? QStringLiteral("CSV") : QStringLiteral("XLSX")));
    QString tip = choice == 1
        ? QStringLiteral("CSV 模板已生成:\n%1\n\n提示:\n"
                         " • Excel/WPS 打开直接在原文件里改; 如果乱码就用记事本打开→另存为→编码UTF-8\n"
                         " • 填好后, 程序点\"导入Excel\"→文件类型选\"CSV文本\"即可导入。")
        : QStringLiteral("XLSX 模板已生成:\n%1\n\n提示: 如果导入时报\"仅1列\", 就改用 CSV 模板(最稳)。");
    QMessageBox::information(this, QStringLiteral("成功"), tip.arg(f));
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
