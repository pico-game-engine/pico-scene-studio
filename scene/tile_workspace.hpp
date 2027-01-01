#pragma once
#include "rhythm.hpp"
#include "board.hpp"
#include <QDialog>
#include <QWidget>
#include <functional>
class TileBoard;
namespace cutscene { struct Playback; }
QWidget *tileCutPreview(TileGame &game,QWidget *parent);
void scrubTileCut(QWidget *view,const cutscene::Playback &sequence,int at);
struct PlayState;
struct PlayDebugger;
class QLabel;
class QMenu;

class TileWorkspace : public QWidget {
  public:
    TileWorkspace(TileGame &game, std::function<void()> beforeEdit, QWidget *parent, QWidget *commandHost);
    void refresh();
    void togglePlay();
    QWidget *inputTarget() const;
    QJsonObject mapView(const QJsonObject &args);
    void updateRules();
    bool paused() const;
    void debugWith(PlayDebugger *debug);
    PlayState *liveState(bool includeFinished=false);
    QJsonObject playStatus() const;
    QJsonObject routeStatus(bool includeFrames=false) const;
    QString routeCommand(const QString &operation,const QString &scene,int revision,const QString &path,bool preview);
    bool routeActive() const;
    bool routeReplaying() const;
    QJsonObject flowState() const;
    QString inspectPlay() const;
    int traceRow() const;
    rhythm::Change changeBeat;
    rhythm::OpenAudio openBeatAudio;
    std::function<bool()> applyNodes;
    std::function<GameTarget()> screen;
    void separatePlay();
    void stop();
    std::function<void(const QString &, bool, bool, const QString &)> controlsChanged;
    void settings();
    void beatmap();
    void actors(int index=-1);
    void composite(QString use={},QString source={},QString member={});
    std::function<QString(const TileGame &,bool)> applyTileDraft;
    std::function<void(bool)> projectTools;
    std::function<void()> editFlight;
    void populateActors(QMenu *menu);
    std::function<void()> selectPit;
    QJsonArray actorPositions() const;
  private:
    void syncControls();
    TileGame &game;
    std::function<void()> beforeEdit;
    TileBoard *board, *separate = nullptr;
    QDialog *window = nullptr;
    QWidget *tools;
    QLabel *separateHint = nullptr;
};

QJsonObject tileFlowState(QWidget *level);
QString tileLevelReport(QWidget *level);
QWidget *playTileLevel(TileGame &game, QWidget *parent, const GameTarget &target, std::function<void(bool)> done, const QJsonObject &carry={}, int seed=-1);
QJsonObject tickTileRoute(QWidget *level,int ms,int previous,int key);
