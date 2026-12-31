#pragma once
#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>

namespace author::controls {
inline QHBoxLayout *row(QBoxLayout *parent) {
    auto *r = new QHBoxLayout;
    r->setSpacing(4);
    parent->addLayout(r);
    return r;
}
template <class F> QPushButton *button(QBoxLayout *layout, QString text, F fn) {
    auto *b = new QPushButton(text);
    layout->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, b, fn);
    return b;
}
inline QLabel *label(QBoxLayout *layout, QString text) {
    auto *l = new QLabel(text);
    l->setWordWrap(true);
    l->setTextFormat(Qt::PlainText);
    layout->addWidget(l);
    return l;
}
inline void title(QVBoxLayout *layout, QString text) {
    auto *l = label(layout, text);
    auto f = l->font();
    f.setBold(true);
    l->setFont(f);
    l->setContentsMargins(0, 5, 0, 1);
}
inline QComboBox *combo(QBoxLayout *layout, QStringList items, QString name) {
    auto *c = new QComboBox;
    c->addItems(items);
    layout->addWidget(c);
    c->setAccessibleName(name);
    c->setToolTip(name);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    c->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    c->setFocusPolicy(Qt::StrongFocus);
    return c;
}
inline QCheckBox *check(QBoxLayout *layout, QString name, bool active = false) {
    auto *c = new QCheckBox(name);
    layout->addWidget(c);
    c->setChecked(active);
    c->setFocusPolicy(Qt::StrongFocus);
    return c;
}
inline QDoubleSpinBox *numberBox(QString text, double initial, double min, double max, int decimals) {
    auto *s = new QDoubleSpinBox;
    s->setDecimals(decimals);
    s->setRange(min, max);
    s->setValue(initial);
    s->setSingleStep(decimals ? .1 : 1);
    s->setMinimumWidth(75);
    s->setMaximumWidth(110);
    s->setKeyboardTracking(false);
    s->setAccessibleName(text);
    s->setFocusPolicy(Qt::StrongFocus);
    return s;
}
inline QDoubleSpinBox *number(QBoxLayout *layout, QString text, double initial = 0, double min = -1000000,
                              double max = 1000000, int decimals = 3) {
    auto *h = row(layout);
    auto *l = label(h, text);
    l->setWordWrap(false);
    h->addStretch();
    auto *s = numberBox(text, initial, min, max, decimals);
    h->addWidget(s);
    return s;
}
} // namespace author::controls
