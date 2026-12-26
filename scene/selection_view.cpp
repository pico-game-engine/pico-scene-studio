#include "studio_hints.hpp"
#include "selection_view.hpp"
#include <QApplication>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QDragEnterEvent>
#include <QMimeData>

void SelectionView::setSelectTool(SelectTool next) {
    cancelRegion();
    tool = next;
    update();
}

void SelectionView::cancelRegion() {
    if (!drawingRegion()) return;
    button = Qt::NoButton;
    points.clear();
    update();
}

QPainterPath SelectionView::region() const {
    QPainterPath path;
    if (gesture == SelectTool::Box)
        path.addRect(QRectF(points.first(), points.last()).normalized());
    else {
        path.addPolygon(points);
        path.closeSubpath();
    }
    return path;
}

void SelectionView::extend(QPointF point) {
    if (gesture == SelectTool::Box && points.size() > 1)
        points.last() = point;
    else if (points.last() != point)
        points.append(point);
}

void SelectionView::previewAsset(const QString &key) {
    dropSites.clear();
    dropPoint.reset();
    dropGhost={};
    dropKey=key;
    dropError.clear();
    if(!key.isEmpty() && place && isVisible() && acceptDrops()) {
        dropError=placementIssue?placementIssue(key):QString();
        if(dropError.isEmpty()) {
            // Sample the actual placement surface once per drag. The cursor
            // still uses a full-resolution hit test, independent of this grid.
            const int step=qMax(28,qMax(width(),height())/34);
            for(int y=height()/2%step;y<height();y+=step)
                for(int x=width()/2%step;x<width();x+=step)
                    if(placementAt({double(x),double(y)}))dropSites<<QPoint(x,y);
        }
    }
    update();
}

void SelectionView::drawSelectionRegion(QPainter &p) const {
    if(!dropSites.isEmpty()) {
        p.save();
        const auto area=(p.hasClipping()?p.clipBoundingRect():QRectF(rect())).adjusted(2,2,-2,-2);
        p.setRenderHint(QPainter::Antialiasing);
        const bool over=dropPoint && placementAt(*dropPoint);
        p.setPen(QPen(QColor(105,239,196,over?235:165),over?3:2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(area,4,4);
        p.setPen(QPen(QColor(15,48,48,125),4,Qt::SolidLine,Qt::RoundCap));
        p.drawPoints(dropSites);
        p.setPen(QPen(QColor(133,255,213,200),2,Qt::SolidLine,Qt::RoundCap));
        p.drawPoints(dropSites);
        p.restore();
    }
    if(dropPoint) {
        const auto point=placementAt(*dropPoint);
        p.save();
        const bool valid=point && dropError.isEmpty();
        if(!dropGhost.isNull()) {
            p.setOpacity(valid?.72:.32);
            p.drawImage(*dropPoint-QPointF(dropGhost.width()*.5,dropGhost.height()),dropGhost);
            p.setOpacity(1.);
        }
        const QColor color(valid ? "#70ebbc" : "#ff8176");
        p.setPen(QPen(color,2));
        p.setBrush(QColor(13,31,37,206));
        p.drawEllipse(*dropPoint,15,15);
        QPointF target;
        if(valid) {
            target={point->x(),point->z()};
            if(snapPlacement)target=snapPlacement(target);
        }
        const auto label=valid ? QString("%1 · %2, %3").arg(dropKey).arg(target.x(),0,'f',2).arg(target.y(),0,'f',2)
                               : dropError.isEmpty()?QString("Move onto visible ground in Edit mode"):dropError;
        QRect box=p.fontMetrics().boundingRect(label).adjusted(-8,-5,8,5);
        box.moveTopLeft(QPoint(qBound(0,int(dropPoint->x())+16,qMax(0,width()-box.width()-1)),qMax(1,int(dropPoint->y())-40)));
        p.drawRoundedRect(box,4,4);p.drawText(box,Qt::AlignCenter,label);p.restore();
    }
    if (!drawingRegion()) return;
    p.save();
    p.setPen(QPen(QColor("#ffe29b"), 1, Qt::DashLine));
    p.setBrush(QColor(255, 226, 155, 38));
    p.drawPath(region());
    p.restore();
}

bool SelectionView::event(QEvent *event) {
    if(event->type()==QEvent::ToolTip && selectionHint && editingScene && editingScene() && !drawingRegion()) {
        auto *help=static_cast<QHelpEvent*>(event);
        const int index=hitAt(help->pos());
        const auto label=selectionHint(index);
        if(!label.isEmpty()) return studio_hints::show(this,help,label,
            index<0?"Select to change the starting position, heading and eye height.":
            "Select to inspect this object and its logic. Right-click for commands.");
    }
    if (editingGesture && event->type() == QEvent::MouseButtonPress &&
        static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) editingGesture(true);
    if (editingGesture && event->type() == QEvent::MouseButtonRelease &&
        static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton && !drawingRegion()) {
        const bool handled = QWidget::event(event);
        editingGesture(false);
        return handled;
    }
    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        suppressContext = false;
        if (drawingRegion()) {
            suppressContext = mouse->button() == Qt::RightButton;
            cancelRegion();
            return true;
        }
        const auto mods = mouse->modifiers();
        const bool quickLasso = mouse->button() == Qt::RightButton && mods.testFlag(Qt::ControlModifier);
        if (!selectRegion || mouse->buttons() != mouse->button() ||
            (!quickLasso && (tool == SelectTool::Pointer || mouse->button() != Qt::LeftButton)))
            break;
        setFocus(Qt::MouseFocusReason);
        button = mouse->button();
        gesture = quickLasso ? SelectTool::Lasso : tool;
        if (quickLasso)
            operation = mods.testFlag(Qt::ShiftModifier) ? SelectOperation::Subtract : SelectOperation::Add;
        else if (mods.testFlag(Qt::ControlModifier))
            operation = SelectOperation::Subtract;
        else
            operation = mods.testFlag(Qt::ShiftModifier) ? SelectOperation::Add : SelectOperation::Replace;
        suppressContext = quickLasso;
        points = {mouse->position()};
        update();
        return true;
    }
    case QEvent::MouseMove:
        if (drawingRegion()) {
            extend(static_cast<QMouseEvent *>(event)->position());
            update();
            return true;
        }
        break;
    case QEvent::MouseButtonRelease: {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (!drawingRegion() || mouse->button() != button) break;
        extend(mouse->position());
        const QRectF bounds = points.boundingRect();
        QSet<int> hits;
        if (qMax(bounds.width(), bounds.height()) < QApplication::startDragDistance()) {
            const int hit = hitAt(mouse->position());
            if (hit >= 0) hits.insert(hit);
        } else {
            hits = objectsInRegion(region());
        }
        cancelRegion();
        selectRegion(hits, operation);
        if (editingGesture) editingGesture(false);
        return true;
    }
    case QEvent::ContextMenu:
        if (suppressContext && static_cast<QContextMenuEvent *>(event)->reason() == QContextMenuEvent::Mouse)
            return true;
        break;
    case QEvent::KeyPress:
        if (drawingRegion() && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            cancelRegion();
            return true;
        }
        break;
    case QEvent::Wheel:
        if (drawingRegion()) return true;
        break;
    case QEvent::FocusOut:
    case QEvent::Hide:
    case QEvent::UngrabMouse:
        if (editingGesture) editingGesture(false);
        cancelRegion();
        break;
    default:
        break;
    }
    return QWidget::event(event);
}

void SelectionView::dragEnterEvent(QDragEnterEvent *e) {
    if (place && e->mimeData()->hasFormat(sceneAssetMime)) {
        dropKey=QString::fromUtf8(e->mimeData()->data(sceneAssetMime));
        dropError=placementIssue?placementIssue(dropKey):QString();
        dropGhost=qvariant_cast<QImage>(e->mimeData()->imageData());
        dropPoint=e->position();
        update();
        e->acceptProposedAction();
    }
}

void SelectionView::dragMoveEvent(QDragMoveEvent *e) {
    if(place && e->mimeData()->hasFormat(sceneAssetMime)) {
        dropPoint=e->position();update();
    }
    if (place && dropError.isEmpty() && e->mimeData()->hasFormat(sceneAssetMime) && placementAt(e->position()))
        e->acceptProposedAction();
}

void SelectionView::dropEvent(QDropEvent *e) {
    dropPoint.reset();update();
    if (!place || !e->mimeData()->hasFormat(sceneAssetMime)) return;
    const auto key=QString::fromUtf8(e->mimeData()->data(sceneAssetMime));
    if(placementIssue && !placementIssue(key).isEmpty())return;
    if (const auto point = placementAt(e->position()))
        if (place(key, *point))
            e->acceptProposedAction();
}
