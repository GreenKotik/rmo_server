#ifndef MODULATORBANNER_H
#define MODULATORBANNER_H

#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QPaintEvent>
#include <QPainter>

class ModulatorBanner : public QWidget {
    Q_OBJECT
public:
    explicit ModulatorBanner(QWidget *parent = nullptr);

    void showAlarm(const QString &alarmText, int alarmCode);
    void hideAlarm();

signals:
    void confirmClicked(int alarmCode);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void paintEvent(QPaintEvent *event) override;  // ✅ ДОБАВИТЬ

private:
    QLabel *textLabel;
    QPushButton *confirmBtn;
    int currentAlarmCode;
};

#endif // MODULATORBANNER_H
