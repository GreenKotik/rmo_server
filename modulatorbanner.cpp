#include "modulatorbanner.h"
#include <QDebug>

ModulatorBanner::ModulatorBanner(QWidget *parent)
    : QWidget(parent), currentAlarmCode(0)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_StyledBackground, false);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);

    // ✅ Убран padding у QLabel, уменьшены margins у layout
    setStyleSheet(
        "QLabel { "
        "  color: #FFFFFF; "
        "  font-size: 22px; "
        "  font-weight: bold; "
        "  background: transparent; "
        "} "
        "QPushButton { "
        "  background-color: #FFFFFF; "
        "  color: #b41e1e; "
        "  border: none; "
        "  border-radius: 4px; "
        "  padding: 10px 30px; "
        "  font-size: 16px; "
        "  font-weight: bold; "
        "} "
        "QPushButton:hover { background-color: #ffe0e0; } "
        "QPushButton:pressed { background-color: #ffc0c0; }"
    );

    QVBoxLayout *layout = new QVBoxLayout(this);
    // ✅ Уменьшены отступы: было 20, стало 15
    layout->setContentsMargins(15, 15, 15, 15);
    layout->setSpacing(15);

    textLabel = new QLabel("⚠️ АВАРИЯ", this);
    textLabel->setAlignment(Qt::AlignCenter);
    textLabel->setWordWrap(true);
    layout->addWidget(textLabel);

    confirmBtn = new QPushButton("ПОДТВЕРДИТЬ АВАРИЮ", this);
    layout->addWidget(confirmBtn, 0, Qt::AlignCenter);

    connect(confirmBtn, &QPushButton::clicked, this, [this]() {
        emit confirmClicked(currentAlarmCode);
    });

    hide();
}

// ✅ РИСУЕМ ФОН ВРУЧНУЮ — это гарантирует полное заполнение
void ModulatorBanner::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);

    // Фон со скруглением
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(180, 30, 30, 245));
    painter.drawRoundedRect(r, 8, 8);

    // Рамка
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(255, 68, 68), 2));
    painter.drawRoundedRect(r, 8, 8);
}

void ModulatorBanner::showAlarm(const QString &alarmText, int alarmCode) {
    currentAlarmCode = alarmCode;
    textLabel->setText("⚠️ АВАРИЯ МОДУЛЯТОРА:\n\n" + alarmText);
    show();
    raise();
}

void ModulatorBanner::hideAlarm() {
    hide();
}

void ModulatorBanner::resizeEvent(QResizeEvent *event) {
    // ✅ НЕ трогаем геометрию — её задаёт ModulatorWidget
    // Только поднимаем наверх, если видим
    raise();
    QWidget::resizeEvent(event);
}
