#pragma once

#include "registrationqr.h"

#include <QDialog>
#include <QPrinter>
#include <QTimer>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class RegistrationQrPaperPreview;

class RegistrationQrPrintDialog : public QDialog
{
    Q_OBJECT
public:
    explicit RegistrationQrPrintDialog(const RegistrationQr &code, QWidget *parent = nullptr,
                                       const QString &settingsPath = {});

signals:
    void operationStatus(const QString &message);

protected:
    void done(int result) override;

private:
    void updatePaperChoices();
    void updatePreview();
    void print();
    void saveSettings();
    QRectF qrArea() const;

    QPrinter m_printer{QPrinter::HighResolution};
    QComboBox *m_printerChoice;
    QComboBox *m_paper;
    QComboBox *m_orientation;
    QDoubleSpinBox *m_size;
    QDoubleSpinBox *m_left;
    QDoubleSpinBox *m_top;
    QSpinBox *m_copies;
    QLabel *m_feedback;
    QPushButton *m_printButton;
    RegistrationQrPaperPreview *m_preview;
    bool m_pageAccepted = false;
    QTimer m_saveTimer;
    QString m_settingsPath;
    QString m_paperKey;
};
