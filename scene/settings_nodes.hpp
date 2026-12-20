#pragma once
#include "event_dialog.hpp"
#include <QComboBox>
#include <QFile>
#include <QGraphicsProxyWidget>
#include <QGraphicsView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

// Fixed connections describe the built-in game systems. Values live in the
// existing scene and project records, independently of ordered scene rules.
class SettingsNodes final : public QGraphicsView {
    const Scene &source;
    QGraphicsScene graph;
    QComboBox *item, *corner;
    QSpinBox *hp, *shield, *interval;
    QList<QGraphicsProxyWidget*> arenaNodes;
    QList<QPair<QGraphicsProxyWidget*,QGraphicsProxyWidget*>> links;
    QString manifest;
    bool loading=false;
    static constexpr int nodeWidth=184, nodeHeight=68;
    QGraphicsProxyWidget *node(int x,int y,const QString &label,QWidget *field,const QString &accent) {
        auto *card=new QWidget;
        card->setObjectName("SettingsCard");
        card->setFixedSize(nodeWidth,nodeHeight);
        card->setStyleSheet("#SettingsCard {background:#252f3a; border:1px solid "+accent+"; border-radius:7px;}");
        auto *layout=new QVBoxLayout(card);
        layout->setContentsMargins(8,4,8,6);
        layout->setSpacing(2);
        auto *title=new QLabel(label);
        title->setStyleSheet("font-weight:bold; color:"+accent);
        title->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(title);
        layout->addWidget(field);
        field->setAccessibleName(label);
        auto *proxy=graph.addWidget(card);
        proxy->setFlag(QGraphicsItem::ItemIsMovable);
        proxy->setPos(x,y);
        return proxy;
    }
    void drawBackground(QPainter *p,const QRectF &rect) override {
        p->fillRect(rect,QColor("#161f28"));
        p->setRenderHint(QPainter::Antialiasing);
        for (auto link:links) {
            if (!link.first->isVisible()) continue;
            const auto a=link.first->pos()+QPointF(nodeWidth,nodeHeight/2);
            const auto b=link.second->pos()+QPointF(0,nodeHeight/2);
            QPainterPath wire(a);
            wire.cubicTo(a+QPointF(52,0),b-QPointF(52,0),b);
            p->setPen(QPen(QColor("#63d6bd"),2));
            p->setBrush(Qt::NoBrush);
            p->drawPath(wire);
            p->setBrush(QColor("#63d6bd"));
            p->drawEllipse(a,5,5);
            p->drawEllipse(b,5,5);
        }
    }
  public:
    ItemIndicator original;
    std::optional<ArenaRules> originalArena;
    std::function<void()> changed;
    explicit SettingsNodes(const Scene &scene) : source(scene) {
        setScene(&graph);
        setObjectName("SettingsNodes");
        setViewportUpdateMode(FullViewportUpdate);
        setAlignment(Qt::AlignCenter);
        setDragMode(ScrollHandDrag);
        item=new QComboBox;
        item->setEditable(true);
        item->setInsertPolicy(QComboBox::NoInsert);
        corner=new QComboBox;
        corner->addItems({"Top left","Top right","Bottom left","Bottom right"});
        auto *held=node(0,0,"Has item",item,"#f0bf74");
        auto *hud=node(240,0,"HUD item indicator",corner,"#a9afff");
        links.append(qMakePair(held,hud));
        auto notify=[this]{if (!loading && changed) changed();};
        connect(item,&QComboBox::currentTextChanged,this,notify);
        connect(corner,&QComboBox::currentIndexChanged,this,notify);
        auto number=[&](int low,int high) {
            auto *box=new QSpinBox;
            box->setRange(low,high);
            connect(box,&QSpinBox::valueChanged,this,notify);
            return box;
        };
        hp=number(2,20);
        shield=number(1,50);
        interval=number(500,10000);
        auto *start=node(466,74,"Game starts",new QLabel("Arena"),"#63d6bd");
        arenaNodes<<start<<node(710,0,"Enemy HP",hp,"#a9afff")
                  <<node(710,76,"Attack interval (ms)",interval,"#a9afff")
                  <<node(710,152,"Player shield",shield,"#a9afff");
        for (int i=1;i<arenaNodes.size();++i) links.append(qMakePair(start,arenaNodes[i]));
    }
    void frame() {
        const auto bounds=sceneRect();
        const auto zoom=std::clamp(std::min((width()-6)/bounds.width(),(height()-6)/bounds.height()),.85,1.1);
        setTransform(QTransform::fromScale(zoom,zoom));
        centerOn(bounds.center());
    }
    void resizeEvent(QResizeEvent *event) override {
        QGraphicsView::resizeEvent(event);
        frame();
    }
    ItemIndicator hud() const {return {item->currentText().trimmed(),corner->currentText()};}
    std::optional<ArenaRules> arena() const {
        if (!originalArena) return {};
        return ArenaRules{hp->value(),shield->value(),interval->value()};
    }
    bool arenaChanged() const {return originalArena && arena()->json()!=originalArena->json();}
    bool hudChanged() const {return hud().json()!=original.json();}
    bool pending() const {return !loading && (arenaChanged() || hudChanged());}
    bool stale() const {
        return source.arena.has_value()!=originalArena.has_value() ||
            (source.arena && source.arena->json()!=originalArena->json()) ||
            (manifest.isEmpty() && source.hud.json()!=original.json());
    }
    QString reload(const QString &project) {
        loading=true;
        manifest=project;
        original=source.hud;
        QString error;
        if (!manifest.isEmpty() && !source.tiles) {
            QFile f(manifest);
            if (!f.open(QIODevice::ReadOnly)) error=f.errorString();
            else {
                const auto header=QJsonDocument::fromJson(f.readAll()).object();
                if (header.isEmpty() || (header.contains("hud") && !ItemIndicator::read(header["hud"].toObject(),original)))
                    error="Invalid project HUD";
            }
        }
        originalArena=source.arena;
        for (auto *n:arenaNodes) n->setVisible(bool(originalArena));
        if (originalArena) {
            hp->setValue(originalArena->enemyHP);
            shield->setValue(originalArena->shield);
            interval->setValue(originalArena->interval);
        }
        itemChoices(*item,source,original.item);
        item->lineEdit()->setPlaceholderText("Empty disables the HUD");
        corner->setCurrentText(original.corner);
        item->setEnabled(error.isEmpty());
        corner->setEnabled(error.isEmpty());
        setSceneRect(originalArena ? QRectF(-14,-8,922,236) : QRectF(-14,-8,452,84));
        frame();
        loading=false;
        return error;
    }
};
