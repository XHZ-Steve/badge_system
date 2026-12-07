#pragma once

#include <QDialog>
#include <QImage>
#include <QStringList>
#include <QTimer>
#include <QVector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;
class QStatusBar;
class PrintPreviewWidget;

class PrintPreviewDialog : public QDialog
{
    Q_OBJECT
public:
    PrintPreviewDialog(const QVector<QImage> &images, const QStringList &names,
                       const QSizeF &cardSize, QWidget *parent = nullptr, const QString &settingsPath = {});

    qreal offsetXMm() const;
    qreal offsetYMm() const;
    int cardCount() const;
    QString printerName() const;
    int copies() const;
    QSizeF cardSizeMm() const;

signals:
    void settingsSaveFinished(bool success);

protected:
    void done(int result) override;

private:
    void showCard(int idx);
    void savePrintSettings();

    PrintPreviewWidget *m_preview;
    QDoubleSpinBox *m_xSpin;
    QDoubleSpinBox *m_ySpin;
    QComboBox *m_printerCombo;
    QSpinBox *m_copiesSpin;
    QLabel *m_nameLabel;
    QStatusBar *m_statusBar;
    QSizeF m_cardSize;
    QString m_settingsPath;
    QTimer m_saveTimer;
    bool m_settingsChanged = false;
    bool m_saveSucceeded = false;
    QVector<QImage> m_images;
    QStringList m_names;
    int m_curIdx = 0;
};
