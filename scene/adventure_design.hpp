#pragma once
#include "tool_form.hpp"
#include "room_design.hpp"
#include "document.hpp"
#include <QDoubleSpinBox>
#include <QSlider>
#include <QtMath>

namespace studio_nodes
{
    // An orthographic 3D detail view, with the same transformed mesh and
    // world-aligned collision dimensions as Play.
    class BoxView final : public QWidget
    {
        QPointF origin, pressed;
        QPointF axes[4], handles[4];
        int drag = -1;
        double initial = 0, zoom = 100;
        const Object object;
        const Asset asset;
        QPointF project(double x, double y, double z) const
        {
            return origin + QPointF(.81 * x - .59 * z, .32 * x + .44 * z - .84 * y) * zoom;
        }

    public:
        QDoubleSpinBox *fields[4];
        BoxView(const Object &o, const Asset &a) : object(o), asset(a)
        {
            setToolTip("Drag a gold handle to change the collision box dimensions or vertical offset.");
            setMinimumSize(452, 360);
        }
        void paintEvent(QPaintEvent *) override
        {
            const double w = fields[0]->value(), h = fields[1]->value(), d = fields[2]->value(), y = fields[3]->value();
            if (drag < 0)
            {
                zoom = qMin(width() / (1.6 + 1.1 * w + .8 * d), height() / (1.3 + h + .45 * w + .6 * d + std::abs(y)));
                origin = QPointF(width() / 2., height() / 2. + .42 * (h + y) * zoom);
            }
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.fillRect(rect(), QColor("#162833"));
            p.setPen(QColor("#263f4c"));
            for (int i = -10; i <= 10; ++i)
            {
                p.drawLine(project(-10, 0, i), project(10, 0, i));
                p.drawLine(project(i, 0, -10), project(i, 0, 10));
            }
            const auto rotation = object.orientation();
            QVector<QPair<float, QPolygonF>> faces;
            for (auto &face : asset.faces)
            {
                QPolygonF triangle;
                float depth = 0;
                for (int i = 0; i < 9; i += 3)
                {
                    auto v = rotation.rotatedVector({float(face.v[i] * object.scale[0]), float(face.v[i + 1] * object.scale[1]), float(face.v[i + 2] * object.scale[2])});
                    triangle << project(v.x(), v.y(), v.z());
                    depth += .5 * v.x() + .54 * v.y() + .68 * v.z();
                }
                faces.append({depth, triangle});
            }
            std::sort(faces.begin(), faces.end(), [](auto &a, auto &b)
                      { return a.first < b.first; });
            p.setPen(QColor("#77949d"));
            p.setBrush(QColor("#385665"));
            for (auto &face : faces)
                p.drawPolygon(face.second);
            if (!asset.billboard.isEmpty())
            {
                double r = asset.worldHeight * object.scale[0] / 2, t = asset.worldHeight * object.scale[1];
                p.drawPolygon(QPolygonF{project(-r, 0, 0), project(r, 0, 0), project(r, t, 0), project(-r, t, 0)});
            }
            p.setPen(QPen(QColor("#5edbc2"), 2));
            p.setBrush(QColor(55, 225, 182, 28));
            QPointF corners[8];
            for (int i = 0; i < 8; ++i)
                corners[i] = project((i & 1 ? w : -w) * .5, y + (i & 2 ? h : 0), (i & 4 ? d : -d) * .5);
            for (int i : {0, 2})
                p.drawPolygon(QPolygonF{corners[i], corners[i + 1], corners[i + 5], corners[i + 4]});
            for (int i : {0, 1, 4, 5})
                p.drawLine(corners[i], corners[i + 2]);
            handles[0] = project(w / 2, y + h / 2, 0);
            handles[1] = project(0, y + h, 0);
            handles[2] = project(0, y + h / 2, d / 2);
            handles[3] = project(0, y, 0);
            axes[0] = project(.5, 0, 0) - origin;
            axes[1] = axes[3] = project(0, 1, 0) - origin;
            axes[2] = project(0, 0, .5) - origin;
            const QStringList labels{"Width", "Height", "Depth", "Offset"};
            for (int i = 0; i < 4; ++i)
            {
                p.setPen(QPen(QColor("#0c232a"), 2));
                p.setBrush(QColor(i == drag ? "#ffffff" : "#ffcb71"));
                p.drawEllipse(handles[i], 7, 7);
                p.setPen(Qt::white);
                p.drawText(handles[i] + QPointF(i == 2 ? -54 : 11, 4), labels[i]);
            }
        }
        void mousePressEvent(QMouseEvent *e) override
        {
            for (int i = 0; i < 4; ++i)
                if (QLineF(handles[i], e->position()).length() < 13)
                {
                    drag = i;
                    pressed = e->position();
                    initial = fields[i]->value();
                    update();
                    break;
                }
        }
        void mouseMoveEvent(QMouseEvent *e) override
        {
            if (drag < 0)
                return;
            auto axis = axes[drag];
            fields[drag]->setValue(initial + QPointF::dotProduct(e->position() - pressed, axis) / QPointF::dotProduct(axis, axis));
        }
        void mouseReleaseEvent(QMouseEvent *) override
        {
            drag = -1;
            update();
        }
    };

    inline void boxDialog(QWidget *parent, const Scene &scene, const Library &assets, QString arg, std::function<void(QString)> apply)
    {
        auto id = arg.section('|', 0, 0);
        int index = scene.objectIndex(QUuid(id));
        if (index < 0)
            return;
        auto &o = scene.objects[index];
        auto asset = assets.constFind(o.asset);
        if (asset == assets.end())
            return;
        HitBox box = HitBox::parse(arg.section('|', 1));
        auto &d = *new ToolForm(parent);
        d.setWindowTitle("Edit collision box");
        auto &layout = *new QVBoxLayout(&d);
        auto &body = *new QHBoxLayout;
        auto &form = *new QFormLayout;
        layout.addWidget(new QLabel("Drag the gold handles to fit the box to " + o.asset + "."));
        layout.addLayout(&body);
        auto &view = d.control<BoxView>(o, asset.value());
        body.addWidget(&view);
        body.addLayout(&form);
        auto &kind = d.control<QComboBox>();
        kind.addItems({"solid", "sensor", "platform"});
        kind.setCurrentText(box.kind);
        form.addRow("Type", &kind);
        const double values[]{box.width, box.height, box.depth, box.offset};
        QStringList names{"Width", "Height", "Depth", "Y offset"};
        for (int i = 0; i < 4; ++i)
        {
            auto f = view.fields[i] = new QDoubleSpinBox;
            f->setRange(i == 3 ? -100 : .01, 100);
            f->setValue(values[i]);
            f->setSingleStep(.1);
            form.addRow(names[i], f);
            QObject::connect(f, &QDoubleSpinBox::valueChanged, &view, [&]
                             { view.update(); });
        }
        auto &layer = d.control<QSpinBox>();
        auto &mask = d.control<QSpinBox>();
        layer.setRange(1, 255);
        mask.setRange(0, 255);
        layer.setValue(box.layer);
        mask.setValue(box.mask);
        form.addRow("Layer", &layer);
        form.addRow("Mask", &mask);
        auto &buttons = d.control<QDialogButtonBox>(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout.addWidget(&buttons);
        QObject::connect(&buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        QObject::connect(&buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        QObject::connect(&d, &QDialog::accepted, &d, [apply, id, &layer, &mask, &view, &kind]
                         {
        HitBox box{layer.value(),mask.value(),view.fields[0]->value(),view.fields[1]->value(),
         view.fields[2]->value(),view.fields[3]->value(),kind.currentText()};
        apply(id+"|"+box.text()); });
        d.present();
    }

    inline void lobDialog(QWidget *parent, QString arg, std::function<void(QString)> apply)
    {
        auto &d = *new ToolForm(parent);
        d.setWindowTitle("Edit lob");
        auto *form = new QFormLayout(&d);
        auto *hint = new QLabel("Offsets are relative to the starting pose. Use integer expressions. "
                                "A bounce of 0 gives one arc. Contact checks global counters at arrival.");
        hint->setWordWrap(true);
        form->addRow(hint);
        QStringList names{"X offset (cm)", "Z offset (cm)", "Rise (cm)", "Arc height (cm)", "Duration (ms)",
                          "Bounce (%)", "Contact test", "Hit signal", "Miss signal"};
        const auto parts = arg.section('|', 1).split(',');
        QList<QLineEdit *> fields;
        for (int i = 0; i < names.size(); ++i)
        {
            fields << new QLineEdit(parts.value(i));
            form->addRow(names[i], fields.last());
        }
        auto *error = new QLabel;
        error->setWordWrap(true);
        form->addRow(error);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        form->addRow(buttons);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &d, [=, &d]
                         {
        QStringList values;
        for(auto *field:fields) values<<field->text().trimmed();
        const auto value=arg.section('|',0,0)+"|"+values.join(',');
        const auto issue=validateRules(QJsonArray{QJsonValue(QJsonArray{"start","always","","lob",value})},GameKind::Room);
        if(!issue.isEmpty()) {error->setText(issue);return;}
        d.accept();
        apply(value); });
        d.present();
    }

    inline void timelineDialog(QWidget *parent, QString op, QString arg, std::function<void(QString)> apply)
    {
        const bool prop = op == "timeline";
        auto &d = *new ToolForm(parent);
        d.setWindowTitle(prop ? "Animate prop" : "Camera timeline");
        auto &layout = *new QVBoxLayout(&d);
        auto &hint = d.control<QLabel>(prop ? "Offsets from the starting pose. Scale multiplies all axes." : "World coordinates and heading. The camera holds its last pose.");
        layout.addWidget(&hint);
        auto &table = d.control<QTableWidget>(0, 7);
        table.setHorizontalHeaderLabels({"Time (ms)", "X", "Z", "Height", "Yaw (°)", "Scale", "Signal"});
        table.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table.setMinimumSize(670, 210);
        table.setColumnHidden(5, !prop);
        layout.addWidget(&table);
        auto append = [&](QStringList f)
        {
            int i = table.rowCount();
            table.insertRow(i);
            for (int j = 0; j < 7; ++j)
                table.setItem(i, j, new QTableWidgetItem(f.value(j)));
        };
        for (auto line : arg.section('|', -1).split(';'))
            append(line.split(','));
        auto rows = [&]
        {
            QStringList result;
            for (int i = 0; i < table.rowCount(); ++i)
            {
                QStringList row;
                for (int j = 0; j < 7; ++j)
                    row << table.item(i, j)->text().trimmed();
                result << row.join(',');
            }
            return result.join(';');
        };
        auto &bar = *new QHBoxLayout;
        layout.addLayout(&bar);
        auto &add = d.control<QPushButton>("Add keyframe");
        auto &remove = d.control<QPushButton>("Delete keyframe");
        bar.addWidget(&add);
        bar.addWidget(&remove);
        bar.addStretch();
        auto &readout = d.control<QLabel>();
        auto &scrub = d.control<QSlider>(Qt::Horizontal);
        layout.addWidget(&scrub);
        layout.addWidget(&readout);
        auto sample = [&, rows]
        {
            QStringList ignored;
            auto p = KeyPose::sample(rows(), scrub.value(), scrub.value(), ignored);
            readout.setText(QString("%1 ms    ·    X %2    Z %3    Height %4    Yaw %5°    Scale %6")
                                .arg(scrub.value())
                                .arg(p.point.x(), 0, 'f', 2)
                                .arg(p.point.y(), 0, 'f', 2)
                                .arg(p.height, 0, 'f', 2)
                                .arg(p.yaw, 0, 'f', 1)
                                .arg(p.scale, 0, 'f', 2));
        };
        auto refresh = [&, sample]
        {
            scrub.setRange(0, qBound(1, table.item(table.rowCount() - 1, 0)->text().toInt(), 60000));
            remove.setEnabled(table.rowCount() > 2);
            add.setEnabled(table.rowCount() < 32);
            sample();
        };
        QObject::connect(&add, &QPushButton::clicked, &d, [&, rows, append, refresh]
                         {
        auto f=rows().section(';',-1).split(',');
        if(f.size()!=7) return;
        f[0]=QString::number(qBound(0,f[0].toInt(),59000)+1000);f[6]="-";
        {QSignalBlocker block(&table);append(f);}
        table.selectRow(table.rowCount()-1);refresh(); });
        QObject::connect(&remove, &QPushButton::clicked, &d, [&, refresh]
                         {
        if(table.currentRow()>=0 && table.rowCount()>2) table.removeRow(table.currentRow());
        refresh(); });
        QObject::connect(&table, &QTableWidget::cellChanged, &d, refresh);
        QObject::connect(&scrub, &QSlider::valueChanged, &d, sample);
        refresh();
        auto &error = d.control<QLabel>();
        layout.addWidget(&error);
        auto &buttons = d.control<QDialogButtonBox>(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout.addWidget(&buttons);
        auto &value = d.keep<QString>();
        QObject::connect(&buttons, &QDialogButtonBox::accepted, &d, [&, prop, arg, rows, op]
                         {
        value=(prop?arg.section('|',0,0)+"|":QString())+rows();
        auto issue=validateRules(QJsonArray{QJsonValue(QJsonArray{"start","always","",op,value})},GameKind::Room);
        if(issue.isEmpty()) d.accept();else error.setText(issue); });
        QObject::connect(&buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        QObject::connect(&d, &QDialog::accepted, &d, [apply, &value]
                         { apply(value); });
        d.present();
    }
}
