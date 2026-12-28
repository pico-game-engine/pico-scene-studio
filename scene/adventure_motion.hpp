#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QWidget>
#include <functional>

class QFormLayout;
class QComboBox;
class QSpinBox;
namespace king {
QString actorLabel(bool blank,int id,bool variant=false);
QJsonObject motionCatalog(const QJsonObject &room,bool royal=false);
QString validateMotion(const QJsonObject &room);
QString cueText(const QJsonObject &cue);
QJsonObject parseCue(QString text);
QString describeCue(const QJsonObject &room,const QJsonObject &cue,bool royal=false);

class CueFields final : public QWidget {
    QComboBox *actor,*state,*path,*phase;
    QSpinBox *ticks;
public:
    CueFields(const QJsonObject &room,const QJsonObject &node,bool royal);
    QString value() const;
};

class MotionPanel final : public QWidget {
    struct Data;
    Data *d;
public:
    MotionPanel(const QJsonObject &room,QWidget *canvas,std::function<QString(QJsonObject)> apply,
                std::function<void(int)> edit,std::function<void()> close);
    ~MotionPanel();
    void open(int slot=-1);
    void paint(QPainter &p);
    int selectedCast() const;
    QImage preview(const QImage &fallback) const;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
    bool input(QEvent *event,QPoint at,bool inside);
};
}
