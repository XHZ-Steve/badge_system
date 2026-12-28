#ifndef XLSXREADER_H
#define XLSXREADER_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <QByteArray>

struct XlsxSheet
{
    QString name;
    QVector<QStringList> rows;
};

class XlsxReader
{
public:
    // 返回二维字符串表: [row][col]，第一行为表头
    static QVector<QStringList> read(const QString &filePath, QString *err = nullptr);
    // 读取工作簿中的全部工作表。花名册以“每个班级一个工作表”组织。
    static QVector<XlsxSheet> readAllSheets(const QString &filePath, QString *err = nullptr);

private:
    struct ZipEntry {
        QString name;
        quint32 crc = 0;
        quint32 compressedSize = 0;
        quint32 uncompressedSize = 0;
        quint16 compression = 0;
        qint64 localHeaderOffset = 0;
    };
    static QVector<ZipEntry> parseZip(const QByteArray &data, QString *err);
    static QByteArray extractEntry(const QByteArray &zip, const ZipEntry &e, QString *err);
    static QStringList parseSharedStrings(const QByteArray &xml);
    static QVector<QStringList> parseSheet(const QByteArray &xml, const QStringList &shared,
                                           QString *err);
};

#endif
