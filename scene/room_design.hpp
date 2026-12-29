#pragma once
#include "tool_form.hpp"
#include "gameplay.hpp"
#include <QDialog>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QComboBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace studio_nodes
{
    class Diagram final : public QWidget
    {
    public:
        QStringList rows;
        int current = 0;
        Diagram()
        {
            setToolTip("Follow the arrows to see which events change the prop’s state.");
            setMinimumSize(550, 154);
        }
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            p.fillRect(rect(), QColor("#122632"));
            p.setRenderHint(QPainter::Antialiasing);
            if (rows.isEmpty())
                return;
            const int n = qMin(int(rows.size()), 4);
            const int first = qMax(0, qMin(current - 1, int(rows.size()) - n));
            for (int i = 0; i < n; ++i)
            {
                const auto v = rows[first + i].split(',');
                int y = i * 38 + 5;
                const bool focus = current == i + first;
                auto color = QColor(focus ? "#62dbc2" : "#87a5b8");
                if (focus)
                    p.fillRect(0, y - 3, width(), 36, QColor("#203947"));
                p.setPen(color);
                p.setBrush(QColor("#163543"));
                p.drawRoundedRect(QRect(10, y, 150, 29), 6, 6);
                p.drawRoundedRect(QRect(width() - 160, y, 150, 29), 6, 6);
                p.drawText(QRect(10, y, 150, 29), Qt::AlignCenter, v.value(0));
                p.drawText(QRect(width() - 160, y, 150, 29), Qt::AlignCenter, v.value(2));
                p.setPen(QPen(color, 1.5));
                p.drawLine(160, y + 21, width() - 161, y + 21);
                p.drawLine(width() - 170, y + 16, width() - 161, y + 21);
                p.drawLine(width() - 170, y + 26, width() - 161, y + 21);
                p.setPen(QColor("#ffcf77"));
                p.drawText(QRect(160, y, width() - 320, 20), Qt::AlignCenter, v.value(1));
            }
        }
    };
    inline void machineDialog(QWidget *parent, QString arg, std::function<void(QString)> apply)
    {
        auto &d = *new ToolForm(parent);
        d.setWindowTitle("State machine");
        auto &layout = *new QVBoxLayout(&d);
        auto fields = arg.section('|', 1).split(';');
        auto &initial = d.control<QLineEdit>(fields.takeFirst());
        initial.setMaxLength(20);
        auto &form = *new QFormLayout;
        form.addRow("Initial state", &initial);
        layout.addLayout(&form);
        auto &chart = d.control<Diagram>();
        layout.addWidget(&chart);
        auto &table = d.control<QTableWidget>(0, 5);
        table.setHorizontalHeaderLabels({"From", "Event", "To", "Function", "Pose"});
        table.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        table.setSelectionBehavior(QAbstractItemView::SelectRows);
        table.setMinimumSize(570, 160);
        layout.addWidget(&table);
        auto add = [&](QString row)
        {
            auto parts = row.split(',');
            int i = table.rowCount();
            table.insertRow(i);
            for (int j = 0; j < 5; ++j)
                table.setItem(i, j, new QTableWidgetItem(parts.value(j)));
            table.selectRow(i);
        };
        for (auto field : fields)
            add(field);
        table.selectRow(0);
        auto &hint = d.control<QLabel>("Events include use, touch, hit or a custom name. Pose 0 plays the normal animation.");
        hint.setWordWrap(true);
        layout.addWidget(&hint);
        auto &buttons = d.control<QDialogButtonBox>(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout.addWidget(&buttons);
        auto *more = buttons.addButton("Add transition", QDialogButtonBox::ActionRole);
        auto *remove = buttons.addButton("Remove", QDialogButtonBox::ActionRole);
        auto refresh = [&chart, &table, more, remove]
        {
            chart.rows.clear();
            for (int i = 0; i < table.rowCount(); ++i)
            {
                QStringList row;
                for (int j = 0; j < 5; ++j)
                    row << (table.item(i, j) ? table.item(i, j)->text().trimmed() : QString());
                chart.rows << row.join(',');
            }
            chart.current = table.currentRow();
            chart.update();
            more->setEnabled(table.rowCount() < 16);
            remove->setEnabled(table.currentRow() >= 0);
        };
        QObject::connect(&table, &QTableWidget::cellChanged, &d, refresh);
        QObject::connect(&table, &QTableWidget::currentCellChanged, &d, refresh);
        QObject::connect(more, &QPushButton::clicked, &d, [add, &initial]
                         { add(initial.text() + ",next,newState,-,0"); });
        QObject::connect(remove, &QPushButton::clicked, &d, [&table, refresh]
                         {table.removeRow(table.currentRow());refresh(); });
        auto &value = d.keep<QString>();
        QObject::connect(&buttons, &QDialogButtonBox::accepted, &d, [arg, refresh, &d, &value, &initial, &chart, &hint]
                         {
        refresh();
        value=arg.section('|',0,0)+"|"+initial.text().trimmed()+";"+chart.rows.join(';');
        auto error=validateRules(QJsonArray{QJsonValue(QJsonArray{"start","always","","machine",value})},GameKind::Room);
        if(error.isEmpty()) d.accept();else hint.setText(error); });
        QObject::connect(&buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        refresh();
        QObject::connect(&d, &QDialog::accepted, &d, [apply, &value]
                         { apply(value); });
        d.present();
    }

    class Portrait : public QWidget
    {
    public:
        QString pixels = QString(64, '0');
        int color = 2;
        std::function<void()> changed;
        Portrait()
        {
            setToolTip("Drag on the portrait grid to paint with the selected color.");
            setFixedSize(136, 136);
            setCursor(Qt::CrossCursor);
        }
        void paintEvent(QPaintEvent *) override
        {
            QPainter p(this);
            QColor colors[] = {"#203947", "#fff2c9", "#edb44e", "#59bba8"};
            for (int i = 0; i < 64; i++)
                p.fillRect(i % 8 * 17, i / 8 * 17, 16, 16, colors[qBound(0, pixels[i].digitValue(), 3)]);
        }
        void mousePressEvent(QMouseEvent *e) override { mouseMoveEvent(e); }
        void mouseMoveEvent(QMouseEvent *e) override
        {
            if (!rect().contains(e->pos()))
                return;
            pixels[e->pos().x() / 17 + 8 * (e->pos().y() / 17)] = QChar('0' + ((e->buttons() & Qt::RightButton) ? 0 : color));
            update();
            changed();
        }
    };
}
