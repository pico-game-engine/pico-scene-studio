#pragma once
#include "tile_game.hpp"
#include <QDialog>
#include <QWidget>
#include <functional>
class TileBoard;
struct PlayState;
struct PlayDebugger;
class QLabel;

class TileWorkspace : public QWidget {
  public:
    TileWorkspace(TileGame &game, std::function<void()> beforeEdit, QWidget *parent, QWidget *commandHost);
    void refresh();
    void togglePlay();
    void updateRules();
    bool paused() const;
    void debugWith(PlayDebugger *debug);
    PlayState *liveState();
    QString inspectPlay() const;
    int traceRow() const;
    std::function<bool()> applyNodes;
    void separatePlay();
    void stop();
    std::function<void(const QString &, bool, bool, const QString &)> controlsChanged;
  private:
    void settings();
    void syncControls();
    TileGame &game;
    std::function<void()> beforeEdit;
    TileBoard *board, *separate = nullptr;
    QDialog *window = nullptr;
    QWidget *tools;
    QLabel *separateHint = nullptr;
};

QWidget *playTileLevel(TileGame &game, QWidget *parent, std::function<void(bool)> done);
