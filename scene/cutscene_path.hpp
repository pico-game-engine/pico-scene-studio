#pragma once
#include "cutscene_strip.hpp"
#include "viewport.hpp"
#include <QtMath>

namespace cutscene {
class Monitor final : public Preview {
public:
    Monitor(const Scene &scene,const Library &library):Preview(scene,library) {
        cleanPreview=true;
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }
};

class PathView final : public Preview {
    Draft &d;
    struct Marker {
        Selection s;
        QVector3D world;
        QPointF screen;
        int part=0; // 1..3 axes, 4 yaw, 5..6 Bézier, 7 aim point
    };
    QList<Marker> markers;
    std::optional<Marker> active;
    QPointF down;
    Row original;
    QPointF originalPoint;
    bool dragging=false;
    static QVector3D axis(int part) {
        return {float(part==1),float(part==2),float(part==3)};
    }
    void context(QPoint global,bool keyboard) {
        QList<Selection> hits;
        for(auto m:markers)if(!m.part && QLineF(m.screen,mapFromGlobal(global)).length()<10)hits<<m.s;
        if(!keyboard && hits.isEmpty())return;
        if(!keyboard && hits.size()>1) {
            QMenu choices;
            for(auto s:hits)choices.addAction(QString("Key %1 · %2 ms").arg(s.key+1)
                .arg(d.clips[s.clip].time(d.frames(s.clip).at(s.key).toArray().at(0).toInt())));
            auto *a=choices.exec(global);
            if(!a)return;
            choose(hits[choices.actions().indexOf(a)],false);
        } else if(!keyboard)choose(hits.first(),false);
        popup(global);
    }
public:
    QMap<int,Row> path;
    ViewPose shot;
    std::function<void()> changed,begin,finish,edit;
    std::function<void(Selection,bool)> choose;
    std::function<void(QPoint)> popup;
    PathView(const Scene &scene,const Library &library,Draft &draft):Preview(scene,library),d(draft) {
        setObjectName("CameraPath");setAccessibleName("3D camera path");
        setToolTip(QString("Drag a key or axis. Shift-drag for height. Right-click a key to edit.\n") +
                   view_nav::hint + "\nAlt+right-drag to look around. WASD and Q/E fly.");
        assetMenu=[this](int,QPoint p){context(p,false);};
    }
    void fit() {
        if(path.isEmpty()){frameScene();return;}
        auto low=position(path.first()),high=low;
        for(auto &r:path)for(int j=0;j<3;++j) {
            low[j]=qMin(low[j],position(r)[j]);high[j]=qMax(high[j],position(r)[j]);
        }
        fitCameraPath(low,high);
    }
    void paintEvent(QPaintEvent *e) override {
        Preview::paintEvent(e);
        markers.clear();
        if(path.isEmpty())return;
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const auto v=viewCamera();
        auto project=[&](QVector3D point){return v.project(v.toView(point));};
        auto visible=[&](QVector3D point){return v.toView(point).z()>v.nearDepth;};
        auto line=[&](QPointF a,QPointF b,QColor ink,int w=2) {
            p.setPen(QPen(QColor(13,25,34,205),w+3,Qt::SolidLine,Qt::RoundCap));p.drawLine(a,b);
            p.setPen(QPen(ink,w,Qt::SolidLine,Qt::RoundCap));p.drawLine(a,b);
        };
        for(auto i=std::next(path.begin());i!=path.end();++i) {
            auto a=std::prev(i);
            if(!visible(position(*a)) || !visible(position(*i)))continue;
            if(i.key()-a.key()==1) {
                p.setPen(QPen(QColor("#ffd693"),1,Qt::DashLine));
                p.drawLine(project(position(*a)),project(position(*i)));
            } else line(project(position(*a)),project(position(*i)),QColor("#57ddfa"),3);
        }
        QVector3D eye(shot.eye.x(),shot.height,shot.eye.y());
        if(visible(eye)) {
            double a=qDegreesToRadians(shot.heading);
            float size=53*v.unitsPerPixel(v.toView(eye).z());
            QVector3D forward(cos(a),0,sin(a)),side(-sin(a),0,cos(a)),up(0,1,0);
            QPolygonF frame;
            for(int i:{0,1,3,2}) {
                auto q=eye+size*(forward+side*(i&1?.5f:-.5f)+up*(i&2?.5f:-.5f));
                if(!visible(q))break;
                frame<<project(q);
                line(project(eye),frame.last(),QColor("#ffe092"),1);
            }
            p.setPen(QPen(QColor("#ffe092"),2));p.setBrush(QColor(255,215,132,48));p.drawPolygon(frame);
            p.setBrush(QColor("#ff7466"));p.drawEllipse(project(eye),5,5);
        }
        for(int i=0;i<d.clips.size();++i) {
            const auto &c=d.clips[i];
            auto rows=d.frames(i);
            for(int j=0;j<rows.size();++j) {
                const auto r=rows.at(j).toArray();
                int t=r[0].toInt();
                if(r[1]!="camera" || t<c.in || t>c.out)continue;
                auto world=path.contains(c.time(t)) && (c.relative || c.aim=="orbit" || c.aim=="follow")
                    ?position(path.value(c.time(t))):position(r);
                if(!visible(world))continue;
                auto pixel=project(world);
                markers.append({{i,j},world,pixel});
                bool selected=d.current.clip==i && d.current.key==j;
                p.setBrush(QColor(selected?"#ffe092":"#6be1fb"));p.setPen(QPen(QColor("#132635"),2));
                p.drawEllipse(pixel,selected?8:6,selected?8:6);
                if(!selected || d.fixed(i))continue;
                auto grip=[&](int part,QVector3D pt,QColor color,QString label) {
                    if(!visible(pt))return;
                    auto end=project(pt);
                    if(QLineF(end,pixel).length()<8)return;
                    markers.append({{i,j},pt,end,part});
                    line(pixel,end,color);
                    p.setPen(QPen(QColor("#162634"),1));p.setBrush(color);p.drawEllipse(end,5,5);
                    if(!label.isEmpty()) {
                        p.fillRect(QRectF(end+QPointF(5,-11),QSizeF(17,19)),QColor("#172737"));
                        p.setPen(color);p.drawText(end+QPointF(9,3),label);
                    }
                };
                float size=66*v.unitsPerPixel(v.toView(world).z());
                for(int n=1;n<=3;++n)grip(n,world+axis(n)*size,QColor(n==1?"#ff8277":n==2?"#84e599":"#6da7ff"),QString("XYZ").mid(n-1,1));
                if(c.aim.isEmpty()) {
                    auto yaw=qDegreesToRadians(r[5].toDouble());
                    grip(4,world+QVector3D(cos(yaw),0,sin(yaw))*size*1.5,QColor("#ffd281"),"↻");
                }
                if(r.size()==8)for(int n:{0,1})grip(5+n,world+handle(r,n),QColor("#dfadff"),"");
                if(c.aim=="point" || (c.target.isEmpty() && c.aim=="orbit"))
                    grip(7,{float(c.point.x()),world.y(),float(c.point.y())},QColor("#ff92ae"),"T");
            }
        }
        // Expose the projected keys for keyboard navigation and interaction tests.
        QVariantList points;
        for(auto &m:markers)if(!m.part)points<<m.screen.toPoint();
        setProperty("projectedKeys",points);
    }
    void keyPressEvent(QKeyEvent *e) override {
        if(menuKey(e))context(mapToGlobal(rect().center()),true);
        else if(e->key()==Qt::Key_F2)edit();
        else Preview::keyPressEvent(e);
    }
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()==Qt::LeftButton && e->buttons()==Qt::LeftButton) {
            for(auto it=markers.crbegin();it!=markers.crend();++it)if(QLineF(it->screen,e->position()).length()<9) {
                Marker m=*it;setFocus();choose(m.s,false);
                if(!d.fixed(m.s.clip)) {
                    active=m;down=e->position();dragging=false;
                    original=d.frames(m.s.clip).at(m.s.key).toArray();
                    originalPoint=d.clips[m.s.clip].point;
                }
                return;
            }
        }
        Preview::mousePressEvent(e);
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (e->button() == Qt::MiddleButton) { fit(); e->accept(); return; }
        if (e->button() != Qt::LeftButton) { e->accept(); return; }
        for(auto m:markers)if(!m.part && QLineF(m.screen,e->position()).length()<9) {
            active.reset();choose(m.s,false);edit();return;
        }
        e->accept();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(!active){Preview::mouseMoveEvent(e);return;}
        auto m=*active;
        auto delta=e->position()-down;
        if(!dragging) {
            if(delta.manhattanLength()<QApplication::startDragDistance())return;
            begin();dragging=true;
        }
        auto v=viewCamera();
        auto depth=v.toView(m.world).z();
        auto diff=v.offsetAt(e->position(),depth)-v.offsetAt(down,depth);
        if(m.part>=1 && m.part<=3) {
            auto dir=axis(m.part);
            auto vec=v.project(v.toView(m.world+dir))-m.screen;
            diff=dir*(QPointF::dotProduct(delta,vec)/qMax(.001,QPointF::dotProduct(vec,vec)));
        } else if(e->modifiers()&Qt::ShiftModifier)diff={0,float(-delta.y()*v.unitsPerPixel(depth)),0};
        else if(qAbs(v.forward.y())>.05)diff-=v.forward*(diff.y()/v.forward.y());
        auto r=original;
        auto &c=d.clips[m.s.clip];
        if(m.part==7)c.point=originalPoint+QPointF(diff.x(),diff.z());
        else if(m.part==4)r[5]=r.at(5).toDouble()+delta.x();
        else if(m.part>=5) {
            auto h=r.at(7).toArray();
            h[m.part-5]=coordinates(handle(original,m.part-5)+diff);
            r[7]=h;
        } else {
            auto xyz=coordinates(position(original)+diff);
            for(int j=0;j<3;++j)r[j+2]=xyz.at(j);
        }
        d.replace(m.s,r);changed();
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(active && e->button()==Qt::LeftButton) {
            active.reset();if(dragging)finish();dragging=false;
        } else Preview::mouseReleaseEvent(e);
    }
};
}
