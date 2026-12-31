#include "editor_themes.hpp"
#include "studio_hints.hpp"
#include "studio_icons.hpp"
#include "viewport_shading.hpp"
#include <QActionGroup>
#include <QMenu>
#include "appearance.hpp"
#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QSettings>

namespace {
using editor_themes::themes;

int savedTheme() {
    const QString name = QSettings("PicoGameEngine", "SceneStudio").value("appearance/theme").toString();
    for (int i = 0; i < int(themes.size()); ++i)
        if (name == themes[i].name) return i;
    return 0;
}

void applyTheme(int index) {
    const auto &t = themes.at(index);
    QPalette p;
    p.setColor(QPalette::Window, QColor(t.surface));
    p.setColor(QPalette::WindowText, QColor(t.ink));
    p.setColor(QPalette::Base, QColor(t.base));
    p.setColor(QPalette::AlternateBase, QColor(t.surface));
    p.setColor(QPalette::Text, QColor(t.ink));
    p.setColor(QPalette::Button, QColor(t.button));
    p.setColor(QPalette::ButtonText, QColor(t.ink));
    p.setColor(QPalette::Mid, QColor(t.line));
    p.setColor(QPalette::Midlight, QColor(t.button));
    p.setColor(QPalette::Highlight, QColor(t.accent));
    p.setColor(QPalette::HighlightedText, QColor(t.onAccent));
    p.setColor(QPalette::Link, QColor(t.accent));
    p.setColor(QPalette::LinkVisited, QColor(t.accent));
    p.setColor(QPalette::ToolTipBase, QColor(t.base));
    p.setColor(QPalette::ToolTipText, QColor(t.ink));
    p.setColor(QPalette::PlaceholderText, QColor(t.line));
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, QColor(t.line));
    qApp->setPalette(p);
    // Qt caches palette references in style rules. Rebuild the resolved colors for live previews.
    const QString sheet = QStringLiteral(R"(
        QWidget { color:%1; }
        QMainWindow,QDialog,QMenuBar,QMenu,QStatusBar,QToolBar { background:%2; }
        QToolTip { color:%1; background:%3; border:1px solid %7; padding:5px 7px; }
        QMenu::item:selected,QMenuBar::item:selected,QListWidget::item:selected { background:%5; color:%6; }
        QLineEdit,QComboBox,QSpinBox,QDoubleSpinBox,QListWidget,QPlainTextEdit,QTextBrowser {
            color:%1; background:%3; selection-background-color:%5; selection-color:%6;
            border:1px solid %7; border-radius:4px; padding:4px;
        }
        QListWidget::item { padding:4px; }
        QPushButton,QToolButton { color:%1; background:%4; border:1px solid transparent; border-radius:4px; padding:4px 6px; }
        /* Instant menus use the whole button. Play has its own split menu-arrow. */
        QToolButton::menu-indicator { image:none; width:0px; height:0px; }
        QPushButton { border-color:%7; padding:6px 12px; }
        QPushButton:hover,QToolButton:hover,QPushButton:focus,QToolButton:focus,QLineEdit:focus { border-color:%5; }
        QToolButton:checked:enabled,QPushButton:checked:enabled,QToolButton#play:enabled,QPushButton#MidiPublish:enabled,QPushButton#PublishClip:enabled { background:%5; color:%6; }
        QToolButton#play { padding:6px 12px; }
        QToolBar#AssetTools QToolButton#play { padding:6px; }
        QTabBar#DockTabs::tab { background:%4; color:%1; padding:4px 8px; border-bottom:2px solid transparent; }
        QTabBar#DockTabs::tab:selected { background:%2; border-bottom-color:%5; font-weight:bold; }
        QTabBar#DockTabs::tab:hover:!selected { background:%3; }
        QTabBar#DockTabs:focus { border:1px solid %5; }
        QTabBar#CommandTabs::tab { background:%2; color:%1; padding:2px 12px; border-bottom:2px solid transparent; }
        QTabBar#CommandTabs QToolButton { padding:0px; }
        QTabBar#CommandTabs::tab:selected { border-bottom-color:%5; font-weight:bold; }
        QTabBar#CommandTabs::tab:hover { background:%4; }
        QFrame#CommandDivider { background:%7; border:none; }
        QToolBar#TileBrushes::separator { background:%7; width:1px; margin:3px 6px; }
        QTreeWidget#PresetTree,QTreeWidget#RuleExplorer { background:%3; border:1px solid %7; border-radius:4px; padding:2px; }
        QTreeWidget#PresetTree::item,QTreeWidget#RuleExplorer::item { padding:1px; }
        QTreeWidget#PresetTree::item:hover:!selected,QTreeWidget#RuleExplorer::item:hover:!selected { background:%4; }
        QTreeWidget#PresetTree::item:selected,QTreeWidget#RuleExplorer::item:selected { background:%5; color:%6; }
        QFrame#CommandGroup QPushButton { padding:4px 5px; }
        QWidget:disabled { color:%7; }
        QFrame[canvasPanel="true"],QToolBar#CanvasNavigation,QToolButton#CanvasContext {
            background:%2; border:1px solid %7; border-radius:6px;
        }
        QToolBar#CanvasNavigation,QToolButton#CanvasContext { padding:3px; }
        QWidget#PanelHeader,QLabel#PanelHandle,QToolButton#PanelButton,QLabel#ViewLabel { background:%4; }
        QLabel#PanelHandle { font-weight:bold; padding-left:4px; }
        QLabel#PanelHeading { font-weight:600; padding-top:5px; }
        QLabel#ViewLabel { padding:2px 6px; border-radius:3px; }
        QFrame#SettingsSide { background:%3; }
        QListWidget#SettingsNav { background:%3; border:none; padding:0; outline:none; }
        QListWidget#SettingsNav::item { padding:9px 10px; margin:2px 0; border-radius:5px; }
        QListWidget#SettingsNav::item:hover:!selected { background:%4; }
        QListWidget#SettingsNav::item:selected { background:%5; color:%6; }
        QFrame#SettingsFooter { background:%3; }
        QDialog#EditorSettings QScrollArea, QWidget#SettingsPage, QListWidget#Themes {
            background:%2; border:none; padding:0; outline:none;
        }
        QFrame#SettingRow { background:%3; border-radius:6px; border:1px solid transparent; }
        QFrame#SettingRow:hover { border-color:%7; }
        QFrame#SettingRow[settingsMatch="true"], QDialog#EditorSettings QPushButton[settingsMatch="true"],
        QDialog#EditorSettings QLineEdit[settingsMatch="true"] { border-color:%5; }
        QDialog#EditorSettings QToolButton:disabled { background:transparent; }
        QDialog#EditorSettings QComboBox:focus, QDialog#EditorSettings QSpinBox:focus,
        QDialog#EditorSettings QToolButton:focus { border-color:%5; }
        /* WinLayout puts Reject immediately before Apply, independent of the host style. */
        QDialogButtonBox[studioDraft="true"] { button-layout:0; }
        QPushButton[studioApply="true"]:enabled { background:%5; color:%6; border-color:%5; }
        QPushButton[studioApply="true"]:enabled:focus,QPushButton[studioApply="true"]:enabled:hover { border-color:%1; }
        QPushButton#SaveSettings { font-weight:bold; }
        QPushButton#SaveSettings:focus, QPushButton#SaveSettings:hover { border-color:%1; }
        QToolButton#PanelButton { padding:2px; }
        QToolButton#PanelButton:hover { background:%5; color:%6; }
    )").arg(t.ink, t.surface, t.base, t.button, t.accent, t.onAccent, t.line);
    qApp->setStyleSheet(sheet);
}

class ToolIcon : public QIconEngine {
  public:
    ToolIcon(const QPixmap &mask, bool accent) : mask(mask), accent(accent) {}
    QIconEngine *clone() const override { return new ToolIcon(mask, accent); }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap icon = mask;
        QPainter tint(&icon);
        tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
        const bool highlighted = accent || state == QIcon::On || mode == QIcon::Selected;
        const auto ink = mode == QIcon::Disabled ? qApp->palette().color(QPalette::Disabled, QPalette::ButtonText)
                         : qApp->palette().color(highlighted ? QPalette::HighlightedText : QPalette::ButtonText);
        tint.fillRect(icon.rect(), ink);
        tint.end();
        return icon.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override {
        painter->drawPixmap(rect, pixmap(rect.size(), mode, state));
    }
  private:
    QPixmap mask;
    bool accent;
};
}

QIcon editorToolIcon(const QPixmap &mask, bool accent) {
    return QIcon(new ToolIcon(mask, accent));
}

void loadEditorAppearance() {
    studio_icons::installButtonIcons();
    studio_hints::install();
    applyTheme(savedTheme());
}

QStringList editorThemes() {
    QStringList names;
    for(const auto &theme:themes) names<<theme.name;
    return names;
}

QString editorTheme() {return themes.at(savedTheme()).name;}

void setEditorTheme(const QString &name) {
    const auto index=editorThemes().indexOf(name);
    if(index<0) return;
    QSettings("PicoGameEngine","SceneStudio").setValue("appearance/theme",name);
    applyTheme(index);
}

void editor_themes::preview(const QString &name) {
    const int index=editorThemes().indexOf(name);
    if(index>=0)applyTheme(index);
}

// A null mode is the schematic footprint view, offered only for the layout map.
void addShadingChoices(QMenu *menu, const QString &setting, bool footprints,
                       std::function<void(std::optional<ViewportShading>)> apply, const QString &defaultKey) {
    auto *group = new QActionGroup(menu);
    QAction *preferred = nullptr;
    const auto saved = QSettings("PicoGameEngine", "SceneStudio").value(setting, defaultKey).toString();
    auto add = [&](const char *label, const char *key, std::optional<ViewportShading> mode) {
        QAction *action = menu->addAction(label);
        action->setCheckable(true);
        group->addAction(action);
        if (!preferred || saved == key) preferred = action;
        QObject::connect(action, &QAction::triggered, menu, [=] {
            apply(mode);
            QSettings("PicoGameEngine", "SceneStudio").setValue(setting, key);
        });
        action->setProperty("preferencePath",setting);
        action->setProperty("preferenceValue",key);
        action->setData(mode ? int(*mode) : -1);
    };
    if (footprints) add("Footprints", "footprints", {});
    add("Textured", "textured", ViewportShading::Textured);
    add("Solid", "solid", ViewportShading::Solid);
    add("Wireframe", "wireframe", ViewportShading::Wireframe);
    add("Textured + Edges", "textured-edges", ViewportShading::TexturedEdges);
    preferred->setChecked(true);
    int value = preferred->data().toInt();
    apply(value < 0 ? std::nullopt : std::optional(ViewportShading(value)));
}
