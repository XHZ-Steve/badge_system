#pragma once

#include <QDialog>
#include <QImage>
#include <QStringList>
#include <QVector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;
class PrintPreviewWidget;

class PrintPreviewDialog : public QDialog
{
public:
    PrintPreviewDialog(const QVector<QImage> &images, const QStringList &names,
                       QWidget *parent = nullptr);

    qreal offsetXMm() const;
    qreal offsetYMm() const;
    int cardCount() const;
    QString printerName() const;
    int copies() const;
    QSizeF cardSizeMm() const;

private:
    void showCard(int idx);

    PrintPreviewWidget *m_preview;
    QDoubleSpinBox *m_xSpin;
    QDoubleSpinBox *m_ySpin;
    QComboBox *m_printerCombo;
    QComboBox *m_cardSizeCombo;
    QDoubleSpinBox *m_cardWidth;
    QDoubleSpinBox *m_cardHeight;
    QSpinBox *m_copiesSpin;
    QLabel *m_nameLabel;
    QVector<QImage> m_images;
    QStringList m_names;
    int m_curIdx = 0;
};
