#include "studio_icons.hpp"
#include "ribbon.hpp"
#include "command_strip.hpp"
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QListWidget>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <QActionGroup>
#include <algorithm>

namespace {
QString labelOf(QAbstractButton *b) {
    return b->text().isEmpty()?b->accessibleName():b->text().remove('&');
}
QToolButton *popup(QWidget *host,QString name) {
    auto *button=new QToolButton(host);
    button->setText(name);
    button->setIcon(studio_icons::commandIcon(name));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setMenu(new QMenu(button));
    button->setPopupMode(QToolButton::InstantPopup);
    button->menu()->setToolTipsVisible(true);
    return button;
}
QString groupKey(SceneRibbon::Group *g) { return QString::number(g->tab)+"/"+g->name; }
void styleButton(QAbstractButton *b,bool large) {
    if(auto *t=qobject_cast<QToolButton*>(b);t && !t->icon().isNull() && !t->text().isEmpty()) {
        t->setToolButtonStyle(large?Qt::ToolButtonTextUnderIcon:Qt::ToolButtonTextBesideIcon);
        t->setIconSize(large?QSize(26,26):QSize(16,16));
    }
}
}
SceneRibbon::SceneRibbon(QWidget *parent):QWidget(parent) {
    setObjectName("SceneRibbon");
    setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    header=new QWidget(this);
    quick=new QHBoxLayout(header);
    quick->setContentsMargins(6,2,6,2);
    quick->setSpacing(3);
    tabs=new QTabBar;
    tabs->setObjectName("CommandTabs");
    tabs->setAccessibleName("Ribbon tabs");
    tabs->setDrawBase(false);
    tabs->setExpanding(false);
    tabs->setUsesScrollButtons(false);
    tabs->setElideMode(Qt::ElideNone);
    for(auto text:{"Design","Insert","Terrain","City","Gameplay","View","Build"}) tabs->addTab(text);
    quick->addWidget(tabs);
    tabMenu=popup(header,"Design ▾");
    tabMenu->setIcon(studio_icons::glyph(studio_icons::Mark::List));
    tabMenu->hide();
    tabMenu->setAccessibleName("Ribbon tabs");
    tabMenu->setToolTip("Change ribbon tab");
    quick->addWidget(tabMenu);
    for(int i=0;i<tabs->count();++i) {
        auto *action=tabMenu->menu()->addAction(tabs->tabText(i),this,[this,i] {
            tabs->setCurrentIndex(i);unfolded=true;updateLayout();
        });
        action->setCheckable(true);
    }
    connect(tabMenu->menu(),&QMenu::aboutToShow,this,[this]{
        for(int i=0;i<tabs->count();++i) {
            auto *action=tabMenu->menu()->actions()[i];
            action->setText(tabs->tabText(i));
            action->setVisible(tabs->isTabVisible(i));
            action->setChecked(tabs->currentIndex()==i);
        }
    });
    pins=new QWidget;
    pinRow=new QHBoxLayout(pins);
    pinRow->setContentsMargins(0,0,0,0);
    pinRow->setSpacing(3);
    quick->addWidget(pins);
    favorites=popup(header,"★");
    favorites->setIcon(studio_icons::glyph(studio_icons::Mark::Star));
    favorites->setToolButtonStyle(Qt::ToolButtonIconOnly);
    favorites->setToolTip("Pinned commands");
    quick->addWidget(favorites);
    quick->addStretch();
    search=new QToolButton;
    search->setText("Search commands…");
    search->setAccessibleName("Search commands");
    search->setIcon(studio_icons::glyph(studio_icons::Mark::Search));
    quick->addWidget(search);
    problems=new QToolButton;
    problems->setText("Problems");
    problems->setAccessibleName("Problems");
    problems->setIcon(studio_icons::glyph(studio_icons::Mark::Issues));
    quick->addWidget(problems);
    modeButton=popup(header,"Ribbon");
    modeButton->setToolTip("Ribbon display and groups · F10 shows keyboard hints");
    auto *choice=new QActionGroup(this);
    for(auto name:{"Expanded","Compact","Collapsed"}) {
        auto *a=modeButton->menu()->addAction(name);
        a->setCheckable(true);
        choice->addAction(a);
        modes<<a;
        connect(a,&QAction::triggered,this,[this,a]{setMode(Mode(modes.indexOf(a)));persist();});
    }
    modeButton->menu()->addSeparator();
    modeButton->menu()->addAction("Customize ribbon…",this,&SceneRibbon::customize);
    modeButton->menu()->addAction("Reset ribbon",this,[this]{
        order.clear();hidden.clear();setMode(Expanded);persist();
    });
    modeButton->menu()->addAction("Show key tips\tF10",this,[this]{keyTips(false);});
    body=new QWidget(this);
    view=new QComboBox(body);
    view->setAccessibleName("Scene view");
    view->addItems({"3D View","2D Layout","Split","Quad View"});
    tiles=new QWidget(body);
    (new QHBoxLayout(tiles))->setContentsMargins(0,0,0,0);
    tiles->hide();
    more=popup(body,"More…");
    more->setToolTip("More commands for this tab");
    connect(more->menu(),&QMenu::aboutToShow,this,&SceneRibbon::fillMore);
    connect(tabs,&QTabBar::currentChanged,this,[this]{unfolded=true;updateLayout();});
    connect(tabs,&QTabBar::tabBarClicked,this,[this](int i){
        if(i>=0 && mode==Collapsed) {unfolded=i!=tabs->currentIndex() || !unfolded;updateLayout();}
    });
    connect(tabs,&QTabBar::tabBarDoubleClicked,this,[this](int i){
        if(i>=0){setMode(mode==Collapsed?Expanded:Collapsed);persist();}
    });
    qApp->installEventFilter(this);
}
SceneRibbon::~SceneRibbon() { qApp->removeEventFilter(this);qDeleteAll(groups); }
SceneRibbon::Group *SceneRibbon::group(int tab,QString name) {
    auto *panel=new QFrame(body);
    panel->setAccessibleName(name);
    panel->setObjectName("CommandGroup");
    auto *caption=new QLabel(name,panel);
    caption->setAlignment(Qt::AlignCenter);
    caption->setObjectName("GroupCaption");
    auto f=font();
    if(f.pointSizeF()>0)f.setPointSizeF(f.pointSizeF()*.89);
    else f.setPixelSize(qMax(1,qRound(f.pixelSize()*.89)));
    caption->setFont(f);
    auto *divider=commandDivider();
    divider->setParent(panel);
    auto *g=new Group{this,tab,name,caption,panel,{},{}};
    groups<<g;
    return g;
}
void SceneRibbon::Group::showWhen(bool enabled) {
    if(available==enabled)return;
    available=enabled;
    ribbon->updateLayout();
}
void SceneRibbon::Group::add(QAbstractButton *button,bool primary) {
    button->setParent(panel);
    buttons<<button;
    if(primary)large.insert(button);
    button->setFocusPolicy(Qt::TabFocus);
    QObject::connect(button,&QAbstractButton::clicked,ribbon,[r=ribbon]{
        if(r->mode==Collapsed){r->unfolded=false;r->updateLayout();}
    });
}
QToolButton *SceneRibbon::Group::action(QAction *source,QString label,QIcon icon,bool primary) {
    auto *b=new QToolButton;
    if(icon.isNull())icon=studio_icons::commandIcon(source->text());
    if(!icon.isNull())source->setIcon(icon);
    b->setDefaultAction(source);
    if(source->menu())b->setPopupMode(QToolButton::InstantPopup);
    add(b,primary);
    auto sync=[=] {
        b->setText(label.isEmpty()?source->text().remove('&'):label);

        auto tip=source->text().remove('&');
        if(!source->shortcut().isEmpty())tip+=" ("+source->shortcut().toString(QKeySequence::NativeText)+")";
        if(!source->isEnabled())tip+="\n"+(source->statusTip().isEmpty()?QString("Check the active selection and workspace."):source->statusTip());
        else if(source->toolTip()!=source->text().remove('&'))tip+="\n"+source->toolTip();
        b->setToolTip(tip);
        ribbon->updateLayout();
    };
    QObject::connect(source,&QAction::changed,b,sync);
    sync();
    ribbon->pinMenu(b,source);
    return b;
}
void SceneRibbon::pinMenu(QAbstractButton *button,QAction *action) {
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(button,&QWidget::customContextMenuRequested,this,[this,action,button](QPoint p){
        auto name=action->property("commandName").toString();
        if(name.isEmpty() || !index.contains(name))return;
        QSettings prefs("PicoGameEngine","SceneStudio");
        auto names=prefs.value("commands/pins").toStringList();
        bool remove=names.contains(name);
        QMenu menu;
        auto *toggle=menu.addAction(remove?"Unpin":"Pin to ribbon");
        if(menu.exec(button->mapToGlobal(p))!=toggle)return;
        if(remove)names.removeAll(name);else names<<name;
        prefs.setValue("commands/pins",names);
        updatePins();
    });
}
void SceneRibbon::updatePins() {
    while(auto *item=pinRow->takeAt(0)) {
        item->widget()->hide();item->widget()->deleteLater();delete item;
    }
    favorites->menu()->clear();
    for(auto name:QSettings("PicoGameEngine","SceneStudio").value("commands/pins").toStringList()) {
        auto *a=index.value(name).data();
        if(!a || !a->isVisible())continue;
        favorites->menu()->addAction(a);
        auto *b=new QToolButton;
        b->setDefaultAction(a);
        if(a->icon().isNull()) {
            auto icon=studio_icons::commandIcon(a->text());
            a->setIcon(icon.isNull()?studio_icons::glyph(studio_icons::Mark::Pin):icon);
        }
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        pinRow->addWidget(b);
        pinMenu(b,a);
    }
    updateLayout();
}
void SceneRibbon::finish(const QList<QPointer<QAction>> &commands) {
    for(auto a:commands)if(a)index.insert(a->property("commandName").toString(),a);
    quick->addWidget(modeButton);
    ready=true;
    restore(QSettings("PicoGameEngine","SceneStudio").value("ribbon/state").toMap());
    layoutRibbon();
}
void SceneRibbon::setTiles(bool enabled) {
    tileMode=enabled;
    setPlayingTiles(false);
    tabs->setCurrentIndex(Design);
    tabs->setTabText(Design,enabled?"Tile Map":"Design");
    for(int t:{Insert,Terrain,City,View})tabs->setTabVisible(t,!enabled);
    updateLayout();
}
void SceneRibbon::setPlayingTiles(bool playing) {
    playingTiles=playing;
    tabs->setEnabled(!playing);
    tabMenu->setEnabled(!playing);
    updateLayout();
}
void SceneRibbon::setMode(Mode m) {
    mode=m;
    unfolded=false;
    modes.at(mode)->setChecked(true);
    updateGeometry();
    updateLayout();
}
QVariantMap SceneRibbon::state() const {
    return {{"mode",int(mode)},{"order",order},{"hidden",hidden},
            {"pins",QSettings("PicoGameEngine","SceneStudio").value("commands/pins").toStringList()}};
}
void SceneRibbon::restore(const QVariantMap &s) {
    order=s.value("order").toStringList();
    hidden=s.value("hidden").toStringList();
    if(s.contains("pins"))QSettings("PicoGameEngine","SceneStudio").setValue("commands/pins",s.value("pins"));
    setMode(Mode(qBound(0,s.value("mode").toInt(),2)));
    updatePins();
}
void SceneRibbon::persist() {
    auto settings=state();
    settings.remove("pins"); // Global favorites are shared with the command palette.
    QSettings("PicoGameEngine","SceneStudio").setValue("ribbon/state",settings);
}
QList<SceneRibbon::Group *> SceneRibbon::ordered(int tab) const {
    QList<Group *> result;
    for(auto *g:groups)if(g->tab==tab)result<<g;
    auto rank=[this](Group *g){int i=order.indexOf(groupKey(g));return i<0?int(order.size()):i;};
    std::stable_sort(result.begin(),result.end(),[&](Group *a,Group *b){return rank(a)<rank(b);});
    return result;
}
void SceneRibbon::customize() {
    QDialog d(this);
    d.setWindowTitle("Customize ribbon");
    QVBoxLayout layout(&d);
    QTabWidget pages;
    layout.addWidget(new QLabel("Drag groups to reorder them. Unchecked groups stay in More…"));
    layout.addWidget(&pages);
    QList<QListWidget*> lists;
    for(int i=0;i<tabs->count();++i) {
        auto *list=new QListWidget;
        list->setDragDropMode(QAbstractItemView::InternalMove);
        lists<<list;
        pages.addTab(list,i==Design?"Design":tabs->tabText(i));
        for(auto *g:ordered(i)) {
            auto *item=new QListWidgetItem(g->name,list);
            item->setCheckState(hidden.contains(groupKey(g))?Qt::Unchecked:Qt::Checked);
            item->setData(Qt::UserRole,groupKey(g));
        }
    }
    pages.setCurrentIndex(tabs->currentIndex());
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    if(d.exec()!=QDialog::Accepted)return;
    order.clear();hidden.clear();
    for(auto *list:lists)for(int i=0;i<list->count();++i) {
        auto *item=list->item(i);
        auto id=item->data(Qt::UserRole).toString();
        order<<id;
        if(item->checkState()!=Qt::Checked)hidden<<id;
    }
    persist();updateLayout();
}
QSize SceneRibbon::sizeHint() const {
    const int row=qMax(30,fontMetrics().height()+14);
    return {840,header->sizeHint().height()+
        (playingTiles || (mode==Collapsed && !unfolded)?0:mode==Expanded?2*row+fontMetrics().height()+6:row+6)};
}
QSize SceneRibbon::minimumSizeHint() const {return {360,sizeHint().height()};}
void SceneRibbon::resizeEvent(QResizeEvent *) {clearTips();layoutRibbon();}
void SceneRibbon::updateLayout() {
    if(!ready || scheduled)return;
    scheduled=true;
    QTimer::singleShot(0,this,[this]{scheduled=false;layoutRibbon();});
}
void SceneRibbon::layoutRibbon() {
    if(!ready)return;
    int w=width();
    // Prefer a complete tab strip. The star keeps all pins reachable when
    // individual shortcuts would force tabs off the edge.
    search->setText(w<1100?"Search":"Search commands…");
    for(auto *b:{search,problems})b->setToolButtonStyle(w<760?Qt::ToolButtonIconOnly:Qt::ToolButtonTextBesideIcon);
    int fixed=quick->contentsMargins().left()+quick->contentsMargins().right();
    for(int i=0;i<quick->count();++i) {
        auto *widget=quick->itemAt(i)->widget();
        if(!widget || widget==tabs || widget==tabMenu || widget==pins || widget==favorites || widget->isHidden())continue;
        fixed+=widget->sizeHint().width()+quick->spacing();
    }
    // Leave room for bold selected text on platforms that compute the tab
    // hint with the unselected font. Never clip a partial tab or arrow.
    const int strip=tabs->sizeHint().width()+16;
    if(tabs->minimumWidth()!=strip)tabs->setFixedWidth(strip);
    const bool hasPins=!favorites->menu()->isEmpty();
    const int star=hasPins?favorites->sizeHint().width()+quick->spacing():0;
    const bool narrow=w<fixed+strip+star;
    tabs->setVisible(!narrow);
    tabMenu->setText(tabs->tabText(tabs->currentIndex())+" ▾");
    tabMenu->setVisible(narrow);
    const int pinSpace=w-fixed-(narrow?tabMenu->sizeHint().width():strip)-quick->spacing();
    const bool fit=hasPins && pins->sizeHint().width()<=pinSpace;
    pins->setVisible(fit);favorites->setVisible(hasPins && !fit);
    const int top=header->sizeHint().height();
    header->setGeometry(0,0,w,top);
    header->layout()->activate();
    updateGeometry();
    bool open=!playingTiles && (mode!=Collapsed || unfolded);
    body->setVisible(open);
    if(!open)return;
    const int h=sizeHint().height()-top;
    body->setGeometry(0,top,w,h);
    const bool expanded=mode==Expanded;
    int x=6;
    view->setVisible(!tileMode);
    if(!tileMode) {
        auto size=view->sizeHint();
        view->setGeometry(x,(h-size.height())/2,size.width(),size.height());
        x+=size.width()+5;
    }
    const int tab=tabs->currentIndex();
    const bool brush=tileMode && tab==Design;
    tiles->setVisible(brush);
    tiles->setGeometry(5,0,w-10,h);
    for(auto *g:groups)if(brush || tab!=g->tab || !g->available)g->panel->hide();
    if(brush){more->hide();return;}
    const int row=qMax(30,fontMetrics().height()+14);
    QList<QPair<Group*,int>> widths;
    int total=x;
    bool overflow=false;
    for(auto *g:ordered(tab)) {
        if(!g->available)continue;
        if(hidden.contains(groupKey(g))){overflow=true;g->panel->hide();continue;}
        QList<QAbstractButton*> visible;
        for(auto *b:g->buttons) {
            auto *t=qobject_cast<QToolButton*>(b);
            bool on=!t || !t->defaultAction() || t->defaultAction()->isVisible();
            b->setVisible(on);
            if(on)visible<<b;
        }
        if(visible.isEmpty()){g->panel->hide();continue;}
        // Stack secondary commands in pairs. A primary action gets both rows.
        int col=6;
        for(int i=0;i<visible.size();++i) {
            auto *a=visible[i];
            bool big=expanded && g->large.contains(a);
            styleButton(a,big);
            int cw=a->sizeHint().width();
            // Keep the transform tools together on small screens. CompactCommand
            // drops its painted label but retains its tooltip and accessible text.
            if(!expanded && w<1050 && dynamic_cast<CompactCommand*>(a))
                cw=a->minimumSizeHint().width();
            auto *b=expanded && !big && !g->large.contains(visible.value(i+1))?visible.value(i+1):nullptr;
            if(b) {
                styleButton(b,false);
                cw=qMax(cw,b->sizeHint().width());
                b->setGeometry(col,row+3,cw,row-2);
                ++i;
            }
            a->setGeometry(col,b || big?3:expanded?row/2+3:3,cw,(big?row*2:row)-2);
            col+=cw+3;
        }
        int width=qMax(col+3,expanded?g->caption->sizeHint().width()+12:0);
        g->caption->setVisible(expanded);
        if(expanded)g->caption->setGeometry(3,2*row+2,width-6,h-2*row-3);
        g->panel->findChild<QFrame*>("CommandDivider")->setGeometry(0,3,1,h-6);
        widths.append({g,width});
        total+=width;
    }
    overflow|=total>w-5;
    const int limit=w-5-(overflow?more->sizeHint().width()+5:0);
    for(auto [g,width]:widths){
        bool fits=x+width<=limit;
        g->panel->setVisible(fits);
        if(fits){g->panel->setGeometry(x,0,width,h);x+=width;}
    }
    more->setVisible(overflow);
    auto s=more->sizeHint();
    more->setGeometry(x+3,(h-s.height())/2,s.width(),s.height());
}
void SceneRibbon::fillMore() {
    auto *menu=more->menu();
    menu->clear();
    for(auto *g:ordered(tabs->currentIndex())) {
        if(!g->available || !g->panel->isHidden())continue;
        menu->addSection(g->name);
        for(auto *b:g->buttons) {
            auto *t=qobject_cast<QToolButton*>(b);
            if(t && t->defaultAction())menu->addAction(t->defaultAction());
            else if(t && t->menu()) {
                auto *a=menu->addAction(b->icon(),labelOf(b));
                a->setMenu(t->menu());a->setEnabled(b->isEnabled());
            } else {
                auto *a=menu->addAction(b->icon(),labelOf(b),b,&QAbstractButton::click);
                a->setToolTip(b->toolTip());a->setEnabled(b->isEnabled());
                a->setCheckable(b->isCheckable());a->setChecked(b->isChecked());
            }
        }
    }
}
void SceneRibbon::clearTips() {
    qDeleteAll(hints);hints.clear();keys.clear();
}
void SceneRibbon::keyTips(bool commands) {
    clearTips();
    auto badge=[this](QWidget *target,QPoint point,QChar c,std::function<void()> run){
        auto *label=new QLabel(c,this);
        label->setStyleSheet("background:#ffe5a0;color:#171c21;border-radius:3px;padding:1px 4px;font-weight:bold");
        label->adjustSize();
        label->move(target->mapTo(this,point)-QPoint(label->width()/2,0));
        label->show();label->raise();
        hints<<label;keys.insert(c.unicode(),run);
    };
    if(!commands){
        if(tabMenu->isVisible()) {
            badge(tabMenu,{tabMenu->width()/2,0},'T',[this]{tabMenu->showMenu();});
            badge(modeButton,{modeButton->width()/2,0},'R',[this]{modeButton->showMenu();});
            badge(search,{search->width()/2,0},'S',[this]{search->click();});
            badge(problems,{problems->width()/2,0},'P',[this]{problems->click();});
            return;
        }
        for(int i=0;i<tabs->count();++i) if(tabs->isTabVisible(i)) {
            auto rect=tabs->tabRect(i);
            badge(tabs,{rect.center().x(),0},QChar('1'+i),[this,i]{
                tabs->setCurrentIndex(i);unfolded=true;layoutRibbon();
                QTimer::singleShot(0,this,[this]{keyTips(true);});
            });
        }
    } else {
        auto add=[&](QAbstractButton *b){
            if(!b->isVisible() || !b->isEnabled() || keys.size()>=26)return;
            badge(b,{b->width()/2,0},QChar('A'+int(keys.size())),[b]{
                auto *tool=qobject_cast<QToolButton*>(b);
                if(tool && tool->menu())tool->showMenu();else b->click();
            });
        };
        for(auto *g:ordered(tabs->currentIndex()))for(auto *b:g->buttons)add(b);
        add(more);
        if(keys.isEmpty())tabs->setFocus();
    }
}
bool SceneRibbon::eventFilter(QObject *obj,QEvent *event) {
    if(!ready)return false;
    auto type=event->type();
    if(type==QEvent::MouseButtonPress || type==QEvent::WindowDeactivate) {
        if(!keys.isEmpty())clearTips();
        auto *target=qobject_cast<QWidget*>(obj);
        if(mode==Collapsed && unfolded && target && !isAncestorOf(target) && !QApplication::activePopupWidget()) {
            unfolded=false;updateLayout();
        }
    }
    if(type==QEvent::ShortcutOverride && isVisible() && window()==QApplication::activeWindow() && !QApplication::activePopupWidget()) {
        auto *k=static_cast<QKeyEvent*>(event);
        if(k->modifiers()==Qt::NoModifier && (!keys.isEmpty() || k->key()==Qt::Key_F10)) {
            event->accept();
            return true;
        }
    }
    if(type==QEvent::KeyPress && isVisible() && window()==QApplication::activeWindow() && !QApplication::activePopupWidget()) {
        auto *k=static_cast<QKeyEvent*>(event);
        if(k->modifiers()!=Qt::NoModifier)return false;
        if(k->key()==Qt::Key_F10 && !playingTiles) {
            if(keys.isEmpty())keyTips(false);else clearTips();
            return true;
        }
        if(!keys.isEmpty()) {
            auto run=keys.value(k->key());clearTips();
            if(run)run();
            return true;
        }
        if(k->key()==Qt::Key_Escape && mode==Collapsed && unfolded){unfolded=false;updateLayout();return true;}
    }
    if(type==QEvent::LayoutRequest && obj==header)updateLayout();
    if((type==QEvent::FontChange || type==QEvent::StyleChange) && obj==this)updateLayout();
    return false;
}
