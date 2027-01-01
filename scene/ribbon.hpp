#pragma once
#include <QPointer>
#include <QSet>
#include <QTabBar>
#include <QToolButton>
#include <QVariantMap>
#include <functional>

class QLabel;
class QComboBox;
class QHBoxLayout;

// The scene ribbon owns its presentation. Menu, palette and ribbon actions
// share the editor's enabled state, checkmarks, shortcuts and handlers.
class SceneRibbon final : public QWidget {
  public:
    enum Tab { Design, Insert, Terrain, City, Gameplay, View, Build, Adventure, TileMap };
    enum Mode { Expanded, Compact, Collapsed };
    struct Group {
        SceneRibbon *ribbon;
        int tab;
        QString name;
        QLabel *caption;
        QWidget *panel;
        QList<QAbstractButton *> buttons;
        QSet<QAbstractButton *> large;
        QList<QComboBox *> selectors;
        void addSelector(QComboBox *selector);
        bool available=true;
        QToolButton *action(QAction *source,QString label={},QIcon icon={},bool primary=false);
        void add(QAbstractButton *button,bool primary=false);
        void showWhen(bool enabled);
    };
    explicit SceneRibbon(QWidget *parent,QStringList labels={},QString settingsPrefix={});
    Group *group(int tab,QString title);
    QTabBar *tabs;
    QComboBox *view;
    QHBoxLayout *quick;
    QToolButton *problems,*search,*modeButton;
    void finish(const QList<QPointer<QAction>> &commands);
    void setTiles(bool enabled,bool adventure=false);
    void setPlayingTiles(bool playing);
    void setMode(Mode mode);
    void updatePins();
    void updateLayout();
    QVariantMap state() const;
    QStringList groupNames() const;
    QStringList commandNames() const;
    QString settingsCommand(const QJsonObject &args,QJsonObject &result);
    QString configure(const QVariantMap &settings,bool preview);
    void restore(const QVariantMap &state);
    void pinMenu(QAbstractButton *button,QAction *action);
    void persist();
    void customize();
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    ~SceneRibbon() override;
  private:
    const QString prefix;
    QWidget *header,*body,*pins;
    QHBoxLayout *pinRow;
    QToolButton *more,*favorites,*tabMenu;
    QList<Group *> groups;
    QList<QAction *> modes;
    QMap<QString,QPointer<QAction>> index;
    QStringList order,hidden;
    Mode mode=Expanded;
    bool unfolded=false,tileMode=false,playingTiles=false,ready=false,scheduled=false;
    bool adventureMode=false;
    int activeTab() const { return tileMode && tabs->currentIndex()==Design ? (adventureMode ? Adventure : TileMap) : tabs->currentIndex(); }
    void layoutRibbon();
    void fillMore();
    QList<Group *> ordered(int tab) const;
    void resizeEvent(QResizeEvent *) override;
    bool eventFilter(QObject *,QEvent *) override;
    QList<QLabel *> hints;
    QMap<int,std::function<void()>> keys;
    void keyTips(bool commands);
    void clearTips();
};
