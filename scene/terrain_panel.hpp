#pragma once
#include "document.hpp"
#include <QDockWidget>
#include <functional>

class QSpinBox;
class QDoubleSpinBox;
class QComboBox;
class QLabel;
class QTabWidget;
class QPushButton;
class SelectionView;

class TerrainPanel : public QDockWidget {
  public:
    TerrainPanel(QWidget *parent, const Scene &scene, const Library &library);
    void resetDrafts();
    void sync(int selected=-1);
    int current() const;
    void choose(int index);
    void promptSave();
    QTabWidget *editorTabs() const { return tabs; }
    std::function<void(int)> select;
    std::function<QString(QString)> saveAsset;
    std::function<void(Terrain)> add;
    void watch(SelectionView *view);
    std::function<void(Terrain,bool,bool)> replace;
    std::function<void(bool)> snap;
    std::function<QString(int,int,QString)> bake;
    std::function<void(bool,int,int,double,double,double)> scatter;
    void stopBrush();
  private:
    const Scene &scene;
    const Library &library;
    QComboBox *instances;
    std::weak_ptr<Object::EditorState> active;
    QHash<QUuid,Terrain> drafts; // settings only, never retain a mesh
    QUuid activeId;
    bool syncing=false;
    QTabWidget *tabs;
    QComboBox *preset, *resolution, *brush, *material, *source;
    QSpinBox *seed, *widthBox, *depthBox, *elevation, *roughness, *frequency, *water;
    QSpinBox *column, *row, *count, *scatterSeed, *slope;
    QDoubleSpinBox *radius, *strength, *target, *minimum, *maximum;
    QLabel *stats;
    QPushButton *clear, *store, *regenerate;
    QList<SelectionView *> views;
    SelectionView *stroke = nullptr;
    QPointF last;
    bool started = false;
    bool eventFilter(QObject *watched, QEvent *event) override;
};
