#include "score.hpp"
#include "score_editor.hpp"
#include "saved_items.hpp"
#include <QShortcut>
#include "audio_preferences.hpp"
#include "item_shortcuts.hpp"
#include "studio_hints.hpp"
#include "project_assets.hpp"
#include "audio_studio.hpp"
#include "midi.hpp"
#include "midi_editor.hpp"
#include <QStackedLayout>
#include <QWheelEvent>
#include "tracker.hpp"
#include "chip_audio.hpp"
#include <QComboBox>
#include "play_media.hpp"
#include "save_path.hpp"
#include "asset_icons.hpp"
#include "command_strip.hpp"
#include "studio_icons.hpp"
#include <QApplication>
#include <QStyleOptionSpinBox>
#include <QClipboard>
#include <QSignalBlocker>
#include <QDataStream>
#include <QHideEvent>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QFileDialog>
#include <QToolButton>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpressionValidator>
#include <QSaveFile>
#include <QSettings>
#include <QKeyEvent>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace audio_studio
{
    namespace
    {
        using studio_icons::commandIcon;
        const QString theme = "Firefly|125|262,0,330,392,440,392,330,0,294,330,392,0,330,294,262,0";
        const QString chime = "Crystal|60|392,494,659,784,1047,1319,1568,0,1047,1319,1568,2093";

        bool valid(const QString &s)
        {
            return validateRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "musicOnce", s})}, GameKind::Room).isEmpty();
        }
        int midi(int hz) { return hz ? qRound(69 + 12 * std::log2(hz / 440.0)) : -1; }
        int frequency(int key) { return qBound(40, qRound(440 * std::exp2((key - 69) / 12.0)), 5000); }
        QString noteName(int key)
        {
            static const QStringList names = {"C", "C♯", "D", "D♯", "E", "F", "F♯", "G", "G♯", "A", "A♯", "B"};
            return key < 0 ? "Rest" : names[key % 12] + QString::number(key / 12 - 1);
        }

        struct Pattern
        {
            QString name;
            int ms;
            QList<int> notes;

            Pattern(QString title, int duration, const QList<int> &pitches)
                : name(title), ms(duration), notes(pitches) {}
            explicit Pattern(const QString &s) : name(s.section('|', 0, 0)), ms(s.section('|', 1, 1).toInt())
            {
                for (auto f : s.section('|', 2).split(','))
                    notes << f.toInt();
            }
            QString value(int first = 0) const
            {
                QStringList parts;
                for (int i = first; i < notes.size(); ++i)
                    parts << QString::number(notes[i]);
                return name + "|" + QString::number(ms) + "|" + parts.join(',');
            }
            int length() const { return notes.size() * ms; }
        };

        struct Span
        {
            int start, end, hz;
        };
        Span span(const QList<int> &notes, int step)
        {
            Span n{step, step + 1, notes[step]};
            while (n.start > 0 && notes[n.start - 1] == n.hz)
                --n.start;
            while (n.end < notes.size() && notes[n.end] == n.hz)
                ++n.end;
            return n;
        }
        QString adjust(QList<int> &notes, int step, Span target)
        {
            if (target.start < 0 || target.end <= target.start || target.end > 32 || target.hz < 40 || target.hz > 5000)
                return "Choose at least one step within the 32-step clip and 40–5000 Hz.";
            const auto old = span(notes, step);
            for (int i = target.start; i < target.end && i < notes.size(); ++i)
                if ((i < old.start || i >= old.end) && notes[i])
                    return "Another pitch occupies this step.";
            if (target.end > notes.size())
                notes.resize(target.end);
            std::fill(notes.begin() + old.start, notes.begin() + old.end, 0);
            std::fill(notes.begin() + target.start, notes.begin() + target.end, target.hz);
            return {};
        }

        // Some platform styles draw dark arrows on dark spin buttons. Use the same
        // icon engine and palette as the ribbon, keeping Qt's native hit areas.
        class StepField final : public QSpinBox
        {
            void paintEvent(QPaintEvent *event) override
            {
                QSpinBox::paintEvent(event);
                QStyleOptionSpinBox option;
                initStyleOption(&option);
                QPainter p(this);
                for (auto control : {QStyle::SC_SpinBoxUp, QStyle::SC_SpinBoxDown})
                {
                    auto r = style()->subControlRect(QStyle::CC_SpinBox, &option, control, this);
                    if (r.isEmpty())
                        continue;
                    const bool up = control == QStyle::SC_SpinBoxUp;
                    const bool enabled = stepEnabled().testFlag(up ? StepUpEnabled : StepDownEnabled);
                    p.fillRect(r.adjusted(0, 0, -1, -1), palette().button());
                    commandIcon(up ? "Oct +" : "Oct −").paint(&p, r, Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);
                }
            }
        };

        // Pitch is stored in Hz throughout. Switching views never quantizes a saved track.
        class Roll final : public QWidget
        {
            static constexpr int gutter = 65, header = 23;
            int rows = 12;
            int last = -1, lastPitch = 0, origin = -1;
            QList<int> beforeDrag;
            bool erase = false;
            enum Gesture
            {
                None,
                Pan,
                Move,
                Left,
                Right
            } gesture = None;
            QPoint originPoint;
            int firstStep = 0, zoom = 0, baseStep = 0, baseKey = 0, grabbed = 0;
            double zoomPitch = 1, low = 0, baseLow = 0, dragWidth = 0;
            QList<int> previewNotes;
            int previewIndex = 0;
            int visibleCount() const { return zoom ? qMin(zoom, int(notes.size())) : int(notes.size()); }
            int first() const { return qBound(0, firstStep, int(notes.size()) - visibleCount()); }
            int index(int x) const { return first() + qBound(0, int((x - gutter) / stepWidth()), visibleCount() - 1); }
            double stepWidth() const { return double(width() - gutter) / visibleCount(); }
            double rowHeight() const { return double(height() - header) / rows; }
            int pitch(int y) const
            {
                if (fx)
                    return qBound(40, qRound(40 * std::pow(125.0, low + double(height() - y) / (height() - header) / zoomPitch)), 5000);
                return frequency(bottom + qBound(0, int((height() - y) / rowHeight()), rows - 1));
            }
            int pitchY(int hz) const
            {
                return height() - qRound((std::log(qMax(40, hz) / 40.) / std::log(125.) - low) * zoomPitch * (height() - header));
            }
            Gesture hit(QPoint pt) const
            {
                if (pt.x() < gutter || pt.y() < header)
                    return None;
                const int n = index(pt.x()), hz = notes[n];
                if (!hz)
                    return None;
                if (fx ? qAbs(pitchY(hz) - pt.y()) > 6 : midi(hz) != midi(pitch(pt.y())))
                    return None;
                const auto run = span(notes, n);
                const double w = stepWidth(), edge = qMin(7., w * .28);
                if (pt.x() - gutter - (run.start - first()) * w <= edge)
                    return Left;
                if (gutter + (run.end - first()) * w - pt.x() <= edge)
                    return Right;
                return fx ? None : Move;
            }
            void cursorAt(QPoint pt)
            {
                const auto h = hit(pt);
                setCursor(h == Left || h == Right ? Qt::SizeHorCursor : h == Move ? Qt::OpenHandCursor
                                                                                  : Qt::CrossCursor);
            }
            void dragTo(QPoint pt)
            {
                const int delta = qRound((pt.x() - originPoint.x()) / dragWidth);
                if (gesture == Pan)
                {
                    firstStep = qBound(0, baseStep - delta, int(notes.size()) - visibleCount());
                    if (fx)
                        low = qBound(0., baseLow + (pt.y() - originPoint.y()) / double(height() - header) / zoomPitch, 1. - 1. / zoomPitch);
                    else
                        bottom = qBound(27, baseKey + qRound((pt.y() - originPoint.y()) / rowHeight()), highestBase());
                }
                else
                {
                    auto run = span(notes, grabbed);
                    if (gesture == Left)
                        run.start = qBound(0, run.start + delta, run.end - 1);
                    if (gesture == Right)
                        run.end = qBound(run.start + 1, run.end + delta, 32);
                    if (gesture == Move)
                    {
                        int shift = qBound(-run.start, delta, 32 - run.end);
                        run.start += shift;
                        run.end += shift;
                        const int dy = qRound((originPoint.y() - pt.y()) / rowHeight());
                        if (dy)
                            run.hz = frequency(qBound(27, midi(run.hz) + dy, 111));
                    }
                    auto proposed = notes;
                    auto issue = adjust(proposed, grabbed, run);
                    previewNotes = issue.isEmpty() ? proposed : notes;
                    previewIndex = issue.isEmpty() ? (gesture == Right ? run.end - 1 : run.start) : grabbed;
                    message(issue.isEmpty() ? QString("Steps %1–%2  ·  %3 Hz").arg(run.start + 1).arg(run.end).arg(run.hz) : issue);
                }
                update();
            }
            int wheelDelta = 0;
            void hideEvent(QHideEvent *) override { resetGesture(); }
            void wheelEvent(QWheelEvent *e) override
            {
                if (gesture != None || last >= 0)
                    return;
                wheelDelta += e->angleDelta().y();
                const int n = wheelDelta / 120;
                wheelDelta %= 120;
                if (e->modifiers() & Qt::ShiftModifier)
                    firstStep = qBound(0, first() - n, int(notes.size()) - visibleCount());
                else if (e->modifiers() & Qt::AltModifier)
                {
                    if (fx)
                        low = qBound(0., low + n * .1, 1. - 1. / zoomPitch);
                    else
                        bottom = qBound(27, bottom + 2 * n, highestBase());
                }
                else
                {
                    const double at = qBound(0., (e->position().x() - gutter) / (width() - gutter), 1.);
                    int old = visibleCount(), left = first();
                    zoom = qBound(qMin(2, int(notes.size())), old - n * 2, int(notes.size()));
                    if (zoom == notes.size())
                        zoom = 0;
                    firstStep = qBound(0, left + qRound((old - visibleCount()) * at), int(notes.size()) - visibleCount());
                    if (fx)
                    {
                        const double y = qBound(0., (height() - e->position().y()) / (height() - header), 1.);
                        const double saved = low + y / zoomPitch;
                        zoomPitch = qBound(1., zoomPitch + n * .5, 6.);
                        low = qBound(0., saved - y / zoomPitch, 1. - 1. / zoomPitch);
                    }
                }
                update();
                e->accept();
            }
            void stroke(QPoint pt, bool start)
            {
                int n = index(pt.x()), hz = erase ? 0 : pitch(pt.y());
                if (start)
                {
                    checkpoint();
                    anchor = origin = n;
                    beforeDrag = notes;
                }
                else if (n == last && hz == lastPitch)
                    return;
                if (!start && (fx || erase) && last != n)
                {
                    const int direction = n > last ? 1 : -1;
                    for (int i = last + direction; i != n; i += direction)
                        notes[i] = lastPitch + (hz - lastPitch) * (i - last) / (n - last);
                }
                if (!start && !fx && !erase)
                {
                    notes = beforeDrag;
                    notes[origin] = 0;
                    anchor = n;
                }
                notes[n] = hz;
                selected = last = n;
                lastPitch = hz;
                changed(hz);
                update();
            }
            void mousePressEvent(QMouseEvent *e) override
            {
                if (gesture != None || last >= 0)
                    return;
                setFocus();
                if (e->button() == Qt::MiddleButton)
                {
                    gesture = Pan;
                    originPoint = e->pos();
                    baseStep = first();
                    baseKey = bottom;
                    baseLow = low;
                    dragWidth = stepWidth();
                    setCursor(Qt::ClosedHandCursor);
                    return;
                }
                if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton)
                    return;
                if (e->pos().y() < header)
                {
                    selected = index(e->pos().x());
                    if (!(e->modifiers() & Qt::ShiftModifier))
                        anchor = selected;
                    changed(notes[selected]);
                    update();
                    return;
                }
                if (e->pos().x() < gutter)
                {
                    audition(pitch(e->pos().y()));
                    return;
                }
                erase = e->button() == Qt::RightButton;
                if (!erase && (gesture = hit(e->pos())) != None)
                {
                    grabbed = index(e->pos().x());
                    originPoint = e->pos();
                    dragWidth = stepWidth();
                    setCursor(gesture == Move ? Qt::ClosedHandCursor : Qt::SizeHorCursor);
                    return;
                }
                stroke(e->pos(), true);
            }
            void mouseMoveEvent(QMouseEvent *e) override
            {
                if (gesture != None)
                    dragTo(e->pos());
                else if (last >= 0 && e->buttons())
                    stroke(e->pos(), false);
                else
                    cursorAt(e->pos());
            }
            void mouseReleaseEvent(QMouseEvent *e) override
            {
                if (gesture != None)
                {
                    if (e->button() != (gesture == Pan ? Qt::MiddleButton : Qt::LeftButton))
                        return;
                    dragTo(e->pos());
                    if (gesture != Pan)
                    {
                        if (previewNotes != notes)
                        {
                            checkpoint();
                            notes = previewNotes;
                            anchor = selected = previewIndex;
                            reveal();
                        }
                        else
                            anchor = selected = grabbed;
                        changed(notes[selected]);
                    }
                    resetGesture();
                    cursorAt(e->pos());
                    return;
                }
                if (last >= 0 && index(e->pos().x()) != last)
                    stroke(e->pos(), false);
                last = -1;
            }
            void resizeEvent(QResizeEvent *) override
            {
                const int count = qBound(12, (height() - header) / 15, 17);
                bottom = qBound(27, bottom + (rows - 12) / 2 - (count - 12) / 2, 112 - count);
                rows = count;
            }
            bool event(QEvent *event) override
            {
                if (event->type() == QEvent::ToolTip && !notes.isEmpty() && width() > gutter && height() > header)
                {
                    auto *help = static_cast<QHelpEvent *>(event);
                    auto pt = help->pos();
                    const auto n = index(pt.x());
                    const auto hz = pitch(pt.y());
                    auto title = QString("Step %1 · ").arg(n + 1) + (notes[n] ? QString("%1 Hz").arg(notes[n]) : "Rest");
                    if (pt.y() < header)
                        return studio_hints::show(this, help, title, "Click to select this step. Shift-click to extend the selection.");
                    const auto pitchName = fx ? QString("%1 Hz").arg(hz) : noteName(midi(hz)) + QString(" · %1 Hz").arg(hz);
                    if (pt.x() < gutter)
                        return studio_hints::show(this, help, pitchName, "Click to audition this pitch without changing the pattern.");
                    return studio_hints::show(this, help, title, pitchName + " here. " + (fx ? "Drag to draw a curve. " : "Drag a note to move it. ") + "Drag either edge to resize. Right-drag erases. Middle-drag pans. Wheel zooms. Shift+wheel scrolls time. Alt+wheel scrolls pitch. Home resets.");
                }
                if (event->type() == QEvent::ShortcutOverride)
                {
                    auto *key = static_cast<QKeyEvent *>(event);
                    if (key->matches(QKeySequence::Copy) || key->matches(QKeySequence::Paste) ||
                        key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace ||
                        (key->key() >= Qt::Key_Left && key->key() <= Qt::Key_Down))
                    {
                        key->accept();
                        return true;
                    }
                }
                return QWidget::event(event);
            }
            void keyPressEvent(QKeyEvent *e) override
            {
                if (e->key() == Qt::Key_Escape && gesture != None)
                {
                    resetGesture();
                    return;
                }
                if (e->key() == Qt::Key_Home)
                {
                    resetView();
                    reveal();
                    update();
                    return;
                }
                if (gesture != None)
                    return;
                const int from = qMin(selected, anchor), to = qMax(selected, anchor);
                if (e->matches(QKeySequence::Copy))
                {
                    QStringList values;
                    for (int i = from; i <= to; ++i)
                        values << QString::number(notes[i]);
                    QApplication::clipboard()->setText(values.join(','));
                    return;
                }
                if (e->matches(QKeySequence::Paste))
                {
                    const QString data = "Clip|100|" + QApplication::clipboard()->text().trimmed();
                    if (data.size() > 168 || score::timed(data) || !valid(data))
                    {
                        message("Paste 1–32 comma-separated pitches in Hz. Use 0 for a rest.");
                        return;
                    }
                    const auto source = Pattern(data).notes;
                    if (from + source.size() > 32)
                    {
                        message("This paste would exceed 32 steps.");
                        return;
                    }
                    checkpoint();
                    if (from + source.size() > notes.size())
                        notes.resize(from + source.size());
                    std::copy(source.begin(), source.end(), notes.begin() + from);
                    anchor = from;
                    selected = from + source.size() - 1;
                    reveal();
                    changed(notes[selected]);
                    update();
                    return;
                }
                switch (e->key())
                {
                case Qt::Key_Left:
                    selected = qMax(0, selected - 1);
                    break;
                case Qt::Key_Right:
                    selected = qMin(int(notes.size()) - 1, selected + 1);
                    break;
                case Qt::Key_Delete:
                case Qt::Key_Backspace:
                    checkpoint();
                    for (int i = from; i <= to; ++i)
                        notes[i] = 0;
                    break;
                case Qt::Key_Up:
                case Qt::Key_Down:
                {
                    checkpoint();
                    int key = midi(notes[selected]);
                    notes[selected] = frequency(key < 0 ? bottom : key + (e->key() == Qt::Key_Up ? 1 : -1));
                    reveal();
                    break;
                }
                default:
                    QWidget::keyPressEvent(e);
                    return;
                }
                if (!(e->modifiers() & Qt::ShiftModifier))
                    anchor = selected;
                reveal();
                changed(notes[selected]);
                update();
            }
            void paintEvent(QPaintEvent *) override
            {
                QPainter p(this);
                const auto pal = palette();
                const auto base = pal.base().color(), ink = pal.text().color();
                const auto accent = pal.highlight().color(), onAccent = pal.highlightedText().color();
                const auto line = pal.mid().color();
                const bool dark = base.lightness() < ink.lightness();
                auto tint = [](QColor c, int alpha)
                {c.setAlpha(alpha);return c; };
                p.fillRect(rect(), base);
                p.setRenderHint(QPainter::Antialiasing);
                const auto w = stepWidth(), h = rowHeight();
                const auto &shown = previewNotes.isEmpty() ? notes : previewNotes;
                auto font = p.font();
                font.setPixelSize(qBound(10, qRound(h * .58), fontMetrics().height()));
                font.setBold(true);
                p.setFont(font);
                if (!fx)
                {
                    for (int r = 0; r < rows; ++r)
                    {
                        int y = qRound(height() - (r + 1) * h), rh = qRound(height() - r * h) - y;
                        auto label = noteName(bottom + r);
                        bool black = label.contains("♯");
                        if (black != dark)
                            p.fillRect(gutter, y, width() - gutter, rh - 1, pal.alternateBase());
                        p.fillRect(0, y, gutter - 3, rh, line);
                        p.fillRect(0, y, gutter - 3, rh - 1, black == dark ? base : ink);
                        p.setPen(black == dark ? ink : base);
                        p.drawText(0, y, gutter - 12, rh, Qt::AlignVCenter | Qt::AlignRight, label);
                    }
                }
                else
                {
                    for (int hz : {40, 80, 160, 320, 640, 1280, 2560, 5000})
                    {
                        int y = pitchY(hz);
                        if (y < header || y > height())
                            continue;
                        p.setPen(tint(line, 120));
                        p.drawLine(gutter, y, width(), y);
                        p.setPen(ink);
                        p.drawText(0, qBound(header, y - 10, height() - 20), gutter - 12, 20, Qt::AlignVCenter | Qt::AlignRight, QString::number(hz));
                    }
                }
                p.setPen(ink);
                p.drawText(0, 0, gutter, header, Qt::AlignCenter, fx ? "Hz" : "Note");
                for (int i = first(); i < first() + visibleCount(); ++i)
                {
                    double x = gutter + (i - first()) * w;
                    bool beat = i % 4 == 0;
                    p.setPen(beat ? line : tint(line, 85));
                    p.drawLine(QPointF(x, header), QPointF(x, height()));
                    if (i >= qMin(selected, anchor) && i <= qMax(selected, anchor))
                        p.fillRect(QRectF(x, 0, w, height()), tint(accent, 34));
                    if (i == selected)
                        p.fillRect(QRectF(x, 0, w, header - 1), accent);
                    p.setPen(i == selected ? onAccent : beat ? accent
                                                             : ink);
                    p.drawText(QRectF(x, 0, w, header), Qt::AlignCenter, QString::number(i + 1));
                }
                p.save();
                p.setClipRect(gutter, header, width() - gutter, height() - header);
                for (int i = first(); i < first() + visibleCount(); ++i)
                {
                    if (!shown[i])
                        continue;
                    const auto run = span(shown, i);
                    double x = gutter + (i - first()) * w;
                    if (fx)
                    {
                        int y = pitchY(shown[i]);
                        QLinearGradient g(0, y, 0, height());
                        g.setColorAt(0, tint(accent, 155));
                        g.setColorAt(1, tint(accent, 15));
                        p.fillRect(QRectF(x + 1, y, w - 2, height() - y), g);
                        p.setPen(QPen(accent, 3));
                        p.drawLine(QPointF(x, y), QPointF(x + w, y));
                        if (i && shown[i - 1])
                            p.drawLine(QPointF(x, pitchY(shown[i - 1])), QPointF(x, y));
                        p.setPen(QPen(ink, 2));
                        if (i == run.start)
                            p.drawLine(QPointF(x + 2, y - 4), QPointF(x + 2, y + 4));
                        if (i == run.end - 1)
                            p.drawLine(QPointF(x + w - 2, y - 4), QPointF(x + w - 2, y + 4));
                        p.setPen(Qt::NoPen);
                        p.setBrush(accent);
                        p.drawEllipse(QPointF(x + w / 2, y), 4, 4);
                    }
                    else
                    {
                        int key = midi(shown[i]), row = key - bottom;
                        bool outside = row < 0 || row >= rows;
                        const QRectF cell(gutter + (run.start - first()) * w + 2, height() - (qBound(0, row, rows - 1) + 1) * h + 1,
                                          (run.end - run.start) * w - 4, h - 2);
                        i = run.end - 1;
                        p.setPen(Qt::NoPen);
                        p.setBrush(outside ? ink : accent);
                        p.drawRoundedRect(cell, 4, 4);
                        p.setPen(outside ? base : onAccent);
                        QString label = outside ? (row < 0 ? "↓" : "↑") : noteName(key);
                        if (cell.width() > p.fontMetrics().horizontalAdvance(label) + 12)
                            p.drawText(cell, Qt::AlignCenter, label);
                        if (!outside && cell.width() > 10)
                        {
                            p.setPen(tint(onAccent, 180));
                            for (auto edge : {cell.left() + 3, cell.right() - 3})
                                p.drawLine(QPointF(edge, cell.top() + 3), QPointF(edge, cell.bottom() - 3));
                        }
                    }
                }
                p.restore();
                if (position >= first() && position < first() + visibleCount())
                {
                    double x = gutter + w * (position - first());
                    p.setPen(QPen(base, 4));
                    p.drawLine(QPointF(x, header), QPointF(x, height()));
                    p.setPen(QPen(ink, 2));
                    p.drawLine(QPointF(x, header), QPointF(x, height()));
                    p.setBrush(ink);
                    p.drawPolygon(QPolygonF{{x - 4, header - 5}, {x + 4, header - 5}, {x, header}});
                }
            }

        public:
            int baseFor(int low) const { return qBound(27, low - 1 - (rows - 12) / 2, highestBase()); }
            int highestBase() const { return 112 - rows; } // 5,000 Hz rounds to MIDI note 111.
            bool fx = false;
            QList<int> notes{0};
            int bottom = 60, selected = 0, anchor = 0;
            std::function<void(QString)> message;
            double position = -1;
            std::function<void()> checkpoint;
            std::function<void(int)> changed, audition;
            Roll()
            {
                setProperty("customHoverHelp", true);
                setMinimumSize(320, 160);
                setObjectName("PianoRoll");
                setAccessibleName("Note and pitch grid");
                setCursor(Qt::CrossCursor);
                setFocusPolicy(Qt::StrongFocus);
                setMouseTracking(true);
            }
            void resetGesture()
            {
                gesture = None;
                last = -1;
                previewNotes.clear();
                setCursor(Qt::CrossCursor);
                update();
            }
            void resetView()
            {
                resetGesture();
                zoom = firstStep = 0;
                zoomPitch = 1;
                low = 0;
            }
            void reveal()
            {
                firstStep = qBound(qMax(0, selected - visibleCount() + 1), first(), selected);
                int key = midi(notes[selected]);
                if (key >= 0 && (key < bottom || key >= bottom + rows))
                    bottom = qBound(27, key - 6, highestBase());
            }
        };

        class Composer final : public Workspace
        {
            QString project, scope;
            QPushButton *quick = nullptr, *saveTrack = nullptr, *sharedButton = new QPushButton("Shared clips…");
            QToolButton *destinations = new QToolButton;
            int serial = 0;
            QSettings library{"PicoGameEngine", "SceneStudio"};
            QListWidget *list = new QListWidget;
            Roll *roll = new Roll;
            QLineEdit *name = new QLineEdit;
            QSpinBox *steps = new StepField, *ms = new StepField, *bpm = new StepField, *hz = new StepField;
            QLabel *duration = new QLabel, *selection = new QLabel, *feedback = new QLabel, *clock = new QLabel;
            QLabel *headingTools = new QLabel("Variations");
            QTabBar *tabs = new QTabBar;
            QComboBox *chip = new QComboBox;
            QString chips[2] = {audio_preferences::chip(false), audio_preferences::chip(true)};
            bool previewEdits = QSettings("PicoGameEngine", "SceneStudio").value("audio/previewEdits", true).toBool();
            void refreshPreferences(bool music, bool fx) override
            {
                previewEdits = QSettings("PicoGameEngine", "SceneStudio").value("audio/previewEdits", true).toBool();
                if (music)
                    chips[0] = audio_preferences::chip(false);
                if (fx)
                    chips[1] = audio_preferences::chip(true);
                if (roll->fx ? fx : music)
                {
                    stop();
                    chip->setCurrentIndex(chip->findData(chips[roll->fx]));
                }
            }
            QPushButton *loop, *undo, *redo, *insert, *test, *cancel;
            QPushButton *lockRhythm, *lockPitch;
            QWidget *octaves = new QWidget;
            bool updating = false, arena = false;
            ApplyTrack applyNode;
            bool nodeEffect = false, nodeOnce = false, previousMode = false;

            // CanvasPanel supplies scrolling for the active page. Hidden MIDI tools
            // must not impose their minimum dimensions on the step editor.
            struct Pages final : QStackedLayout
            {
                using QStackedLayout::QStackedLayout;
                QSize minimumSize() const override
                {
                    return currentWidget() ? currentWidget()->minimumSizeHint() : QSize();
                }
            };
            Pages *pages = new Pages(this);
            QWidget *tonePage = new QWidget;
            struct Buffer
            {
                QString value;
                QStringList past, future;
                bool loop;
                studio_midi::Editor *page = nullptr;
                QString source;
                QString converted;
                QJsonObject arrangement;
                QWidget *timeline = nullptr;
                QString timelineBase;
            };
            void forgetTimeline(Buffer &b)
            {
                if (!b.timeline)
                    return;
                if (pages->currentWidget() == b.timeline)
                    pages->setCurrentWidget(tonePage);
                pages->removeWidget(b.timeline);
                b.timeline->deleteLater();
                b.timeline = nullptr;
                b.timelineBase.clear();
            }
            void showTimeline(Buffer &b)
            {
                stop();
                pages->setCurrentWidget(b.timeline);
                updateGeometry();
                if (tabChanged)
                    tabChanged();
            }
            void forgetMidi(Buffer &b)
            {
                if (!b.page)
                    return;
                pages->removeWidget(b.page);
                b.page->deleteLater();
                b.page = nullptr;
                b.source.clear();
            }
            bool recordingTake() const override
            {
                for (const auto &b : buffers)
                    if (b.page && b.page->recordingTake())
                        return true;
                return false;
            }
            void reloadLibrary() override
            {
                fillLibrary();
                for (auto &b : buffers)
                    if (b.page)
                        b.page->reloadTakes();
            }
            bool arrangementActive() const override
            {
                auto *page = pages->currentWidget();
                return page && (page == buffers[0].timeline || page == buffers[1].timeline || page == nodeBuffer.timeline);
            }
            void editArrangement() override
            {
                if (arrangementActive())
                    return;
                auto &b = current();
                if (midiActive())
                    b.page->arrangeTake();
                else if (b.timeline && b.timelineBase == b.value)
                    showTimeline(b);
                else if (check())
                    arrange(b.value);
            }
            bool midiActive() const override { return pages->currentWidget() != tonePage && !arrangementActive(); }
            Buffer buffers[2] = {{theme, {}, {}, true}, {chime, {}, {}, false}};
            Buffer nodeBuffer;
            QString nodeTarget, nodeSource;
            Buffer &buffer(bool fx) { return applyNode && fx == nodeEffect ? nodeBuffer : buffers[fx]; }
            Buffer &current() { return buffer(roll->fx); }
            Pattern pattern() const
            {
                return {name->text(), ms->value(), roll->notes};
            }
            void checkpoint()
            {
                auto &b = current();
                if (b.past.isEmpty() || b.past.last() != b.value)
                    b.past << b.value;
                if (b.past.size() > 100)
                    b.past.removeFirst();
                b.future.clear();
            }
            void history(bool back)
            {
                auto &b = current();
                auto &source = back ? b.past : b.future;
                auto &dest = back ? b.future : b.past;
                if (source.isEmpty())
                    return;
                dest << b.value;
                load(source.takeLast());
            }
            void sync()
            {
                updating = true;
                const auto clip = pattern();
                auto &b = current();
                b.value = clip.value();
                roll->anchor = qMin(int(clip.notes.size()) - 1, roll->anchor);
                // A saved copy can have the same sound as a built-in. Keep the
                // exact row as both the visible selection and the removal target.
                QListWidgetItem *match = nullptr;
                for (int j = 0; j < list->count(); ++j)
                {
                    auto *item = list->item(j);
                    if (item->data(Qt::UserRole) != b.value || item->data(Qt::UserRole + 1).toBool() != roll->fx)
                        continue;
                    if (!match || item == list->currentItem())
                        match = item;
                }
                list->setCurrentItem(match, QItemSelectionModel::ClearAndSelect);
                int i = roll->selected;
                steps->setValue(clip.notes.size());
                hz->setValue(clip.notes[i]);
                selection->setText(QString("Step %1   /   %2").arg(i + 1, 2, 10, QChar('0')).arg(noteName(midi(clip.notes[i]))));
                bpm->setValue(qRound(15000. / clip.ms));
                const QString timing = roll->fx ? "Pitch curve" : QString("%1 BPM").arg(15000. / clip.ms, 0, 'f', 1);
                duration->setText(timing + QString("    ·    %1 s").arg(clip.length() / 1000., 0, 'f', 3));
                const bool usable = audible(b.value) && (!applyNode || roll->fx == nodeEffect);
                quick->setEnabled(usable);
                saveTrack->setEnabled(audible(b.value));
                insert->setEnabled(usable);
                destinations->setEnabled(usable);
                undo->setEnabled(!b.past.isEmpty());
                redo->setEnabled(!b.future.isEmpty());
                roll->update();
                updating = false;
            }
            void load(const QString &value)
            {
                stop();
                if (score::timed(value))
                {
                    arrange(value);
                    return;
                }
                Pattern p(value);
                updating = true;
                name->setText(p.name);
                ms->setValue(p.ms);
                roll->resetView();
                roll->notes = p.notes;
                roll->anchor = roll->selected = qMin(roll->selected, int(p.notes.size()) - 1);
                auto voiced = p.notes;
                voiced.removeAll(0);
                if (!voiced.isEmpty())
                {
                    int low = midi(*std::min_element(voiced.begin(), voiced.end()));
                    roll->bottom = roll->baseFor(low);
                }
                sync();
            }
            void mode(bool fx, const QString &replacement = {})
            {
                pages->setCurrentWidget(tonePage);
                updateGeometry();
                roll->fx = fx;
                chip->setCurrentIndex(chip->findData(chips[fx]));
                const QSignalBlocker block(tabs);
                tabs->setCurrentIndex(fx ? 1 : 0);
                if (tabChanged)
                    tabChanged();
                loop->setChecked(current().loop);
                octaves->setVisible(!fx);
                bpm->setVisible(!fx);
                test->setVisible(!fx);
                updateAction();
                roll->selected = 0;
                auto &b = current();
                if (!replacement.isEmpty())
                {
                    checkpoint();
                    load(replacement);
                }
                else if (score::timed(b.value) && b.timeline && b.timelineBase == b.value)
                {
                    showTimeline(b);
                }
                else
                    load(b.value);
                if (!list->selectedItems().isEmpty())
                    list->scrollToItem(list->selectedItems().first());
                message(fx ? "Drag to draw · Edge to resize · Right-click to erase" : "Drag to move · Edge to resize · Middle-drag to pan");
            }
            void updateAction()
            {
                const bool fx = roll->fx;
                cancel->setVisible(bool(applyNode));
                destinations->setVisible(!applyNode);
                quick->setText(publishLabel());
                quick->setAccessibleName(publishLabel().replace("&&", "and"));
                quick->setToolTip(applyNode ? "Update this node, apply the graph and save the scene" : "Set or replace the matching unconditional clip, then save the scene. Use the arrow for other destinations.");
                insert->setText(applyNode ? "Use track" : fx ? (arena ? "Add on hit" : "Add on pickup")
                                                             : "Add on start");
                insert->setIcon(commandIcon(insert->text()));
                insert->setEnabled(!applyNode || fx == nodeEffect);
                insert->setToolTip(applyNode && fx != nodeEffect ? "Return to the node’s tab to use its track" : QString());
            }
            void fillLibrary()
            {
                list->clear();
                QHash<QString, int> versions;
                auto section = [this](QString text)
                {
                    auto *item = new QListWidgetItem(text, list);
                    item->setFlags(Qt::ItemIsEnabled);
                    item->setBackground(palette().button());
                    auto font = list->font();
                    font.setBold(true);
                    item->setFont(font);
                };
                auto add = [this, &versions](QString s, bool fx, QString local = {})
                {
                    if (!valid(s))
                        return;
                    Pattern p(s);
                    auto *item = new QListWidgetItem(fx ? icon() : studio_icons::glyph(studio_icons::Mark::Music), p.name, list);
                    const auto version = ++versions[p.name];
                    if (version > 1)
                        item->setText(p.name + " · v" + QString::number(version));
                    item->setData(Qt::UserRole, s);
                    item->setData(Qt::UserRole + 1, fx);
                    item->setData(Qt::UserRole + 2, local);
                    item->setToolTip(score::timed(s) ? score::description(s) : QString("%1 steps · %2 ms").arg(p.notes.size()).arg(p.length()) + "\n" + s);
                };
                for (bool fx : {false, true})
                {
                    section(fx ? "Sound FX" : "Music");
                    for (const auto &clip : factoryClips())
                        if (clip.effect == fx)
                            add(clip.value, fx);
                }
                if (!project.isEmpty())
                {
                    project_assets::Store store(QFileInfo(project).absoluteDir());
                    bool first = true;
                    for (const auto &kind : {"music", "sound"})
                        for (const auto &track : store.values(kind))
                        {
                            if (first)
                            {
                                section("Project tracks");
                                first = false;
                            }
                            add(track.second.toString(), QString(kind) == "sound");
                        }
                }
                if (!library.childKeys().isEmpty())
                    section("My Tracks");
                for (auto key : library.childKeys())
                    add(library.value(key).toString(), library.value("effects/" + key, false).toBool(), key);
            }
            void message(const QString &text)
            {
                feedback->setText(text);
                feedback->setToolTip(text);
            }
            bool check()
            {
                if (valid(current().value))
                    return true;
                message("Use a name of 1–20 letters, digits or underscores. Start with a letter or underscore.");
                name->setFocus();
                return false;
            }
            QString publishLabel() const
            {
                if (applyNode)
                    return "Update node && save";
                return roll->fx ? (arena ? "Set hit && save" : "Set pickup && save") : "Set music && save";
            }
            QJsonObject arrangement()
            {
                auto &b = current();
                if (b.converted.section('|', 1) == b.value.section('|', 1))
                    return b.arrangement;
                return {};
            }
            bool rememberSource()
            {
                const auto source = arrangement();
                if (source.isEmpty())
                    return true;
                const auto issue = storeSource(project, current().value, roll->fx, source);
                if (issue.isEmpty() && project.isEmpty())
                    stagedSources[project_assets::audioKey(current().value, roll->fx)] = source;
                if (!issue.isEmpty())
                    message(issue);
                return issue.isEmpty();
            }
            QString publishClip(QString clip, QJsonObject source, QString action = {})
            {
                const bool fx = roll->fx;
                if (!audible(clip) || (applyNode && fx != nodeEffect))
                    return "Choose an audible clip in the correct tab.";
                if (applyNode)
                {
                    const auto prior = stagedSources;
                    if (!source.isEmpty())
                    {
                        auto issue = storeSource(project, clip, fx, source);
                        if (!issue.isEmpty())
                            return issue;
                        if (project.isEmpty())
                            stagedSources[project_assets::audioKey(clip, fx)] = source;
                    }
                    if (!applyNode(clip))
                    {
                        stagedSources = prior;
                        return "Rule changed. Reopen this node before saving.";
                    }
                    finishNode();
                    back();
                    if (!saveScene())
                        return "Applied but unsaved. Retry Save or Undo.";
                    return {};
                }
                const auto issue = publish({clip, fx}, source, action);
                if (!issue.isEmpty())
                    return issue;
                if (midiActive() && !score::timed(clip))
                {
                    mode(fx, clip);
                    current().source = clip;
                    current().converted = clip;
                    current().arrangement = source;
                }
                fillLibrary();
                if (!score::timed(clip))
                    sync();
                message("Scene saved · " + clip.section('|', 0, 0) + " · F5 to test");
                return {};
            }
            void publishCurrent(QString action = {})
            {
                if (!check())
                    return;
                stop();
                auto issue = publishClip(current().value, arrangement(), action);
                if (!issue.isEmpty())
                    message(issue);
            }
            void save()
            {
                if (!check() || !rememberSource())
                    return;
                auto key = name->text();
                if (!project.isEmpty())
                {
                    auto error = project_assets::Store(QFileInfo(project).absoluteDir()).save(roll->fx ? "sound" : "music", key, current().value);
                    if (!error.isEmpty())
                    {
                        message(error);
                        return;
                    }
                    fillLibrary();
                    sync();
                    message("Saved to Project tracks. Existing rules keep their version.");
                    return;
                }
                if (library.contains(key) && library.value(key) != current().value &&
                    QMessageBox::question(this, "Save track", "Replace the saved track “" + key + "”?", QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                    return;
                library.setValue(key, current().value);
                library.setValue("effects/" + key, roll->fx);
                library.sync();
                fillLibrary();
                for (int i = 0; i < list->count(); ++i)
                    if (list->item(i)->data(Qt::UserRole + 2).toString() == key)
                        list->setCurrentRow(i);
                sync();
                message(library.status() == QSettings::NoError ? "Saved to My Tracks on this computer. Existing nodes keep their copies." : "Could not save your local library.");
            }
            void exportWave()
            {
                if (!check())
                    return;
                auto path = chooseSavePath(this, "Export WAV", name->text() + ".wav", "Wave audio (*.wav)");
                if (path.isEmpty())
                    return;
                QSaveFile file(path);
                auto bytes = chips[roll->fx] == "studio" ? wav(current().value) : studio_midi::Song::fromClip(current().value).render(-1, -1, chips[roll->fx]);
                bool ok = !bytes.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
                message(ok ? "Exported one pass as 16-bit mono PCM." : "Could not export WAV · " + file.errorString());
            }
            void generate(bool mutate)
            {
                checkpoint();
                auto *random = QRandomGenerator::global();
                static constexpr int scale[] = {0, 2, 4, 7, 9, 12, 14, 16};
                int key = random->bounded(45, 88);
                auto &notes = roll->notes;
                for (int &n : notes)
                {
                    if (mutate && random->bounded(3))
                        continue;
                    if (!lockRhythm->isChecked() && random->bounded(5) == 0)
                    {
                        n = 0;
                        continue;
                    }
                    if (!n && lockRhythm->isChecked())
                        continue;
                    if (lockPitch->isChecked())
                    {
                        if (!n)
                            n = roll->fx ? 440 : frequency(roll->bottom);
                        continue;
                    }
                    key = qBound(28, key + random->bounded(-9, 10), 97);
                    n = frequency(roll->fx ? key : roll->bottom + scale[random->bounded(8)]);
                }
                stop();
                sync();
            }

            TrackPlayer player;
            QTimer tick;
            QElapsedTimer elapsed;
            int first = 0, resume = -1;
            bool interrupted = false;
            void stop() override
            {
                if (arrangementActive())
                    score::stopPreview(pages->currentWidget());
                if (midiActive() && current().page)
                    current().page->suspend();
                tick.stop();
                player.stop();
                interrupted = false;
                resume = -1;
                roll->position = -1;
                roll->update();
                clock->setText("00.000");
            }
            void audition(int f)
            {
                if (f && !tick.isActive())
                    player.preview("Note|110|" + QString::number(f), chips[roll->fx]);
            }
            void start(int step = 0, bool fx = false)
            {
                interrupted = fx;
                first = step;
                Pattern clip(fx ? buffer(true).value : current().value);
                clip.name = "Preview";
                player.preview(clip.value(step), chips[fx || roll->fx]);
                message(TrackPlayer::status());
                elapsed.restart();
                tick.start();
                advance();
            }
            void advance()
            {
                int now = elapsed.elapsed();
                if (interrupted)
                {
                    if (now >= Pattern(buffer(true).value).length())
                    {
                        if (resume >= roll->notes.size() && !loop->isChecked())
                            stop();
                        else
                            start(resume % roll->notes.size());
                    }
                    return;
                }
                const int time = first * ms->value() + now;
                if (time >= roll->notes.size() * ms->value())
                {
                    if (loop->isChecked())
                        start();
                    else
                        stop();
                    return;
                }
                roll->position = double(time) / ms->value();
                clock->setText(QString::number(time / 1000., 'f', 3).rightJustified(6, '0'));
                roll->update();
            }
            void playEffect()
            {
                if (!tick.isActive())
                    start();
                if (interrupted)
                    return;
                resume = int(roll->position) + 1;
                start(0, true);
                message("Effect takes priority · " + Pattern(buffer(true).value).name + "    /    " + TrackPlayer::status());
            }
            void hideEvent(QHideEvent *) override { stop(); }
            void resizeEvent(QResizeEvent *) override
            {
                headingTools->setVisible(height() >= 270);
            }
            void changeEvent(QEvent *event) override
            {
                QWidget::changeEvent(event);
                if (event->type() == QEvent::PaletteChange)
                    for (int i = 0; i < list->count(); ++i)
                        if (!list->item(i)->data(Qt::UserRole).isValid())
                            list->item(i)->setBackground(palette().button());
            }
            bool event(QEvent *event) override
            {
                // Keep scene commands available, but route editing keys to the focused workspace.
                if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)
                {
                    if (arrangementActive())
                        return QWidget::event(event);
                    auto *key = static_cast<QKeyEvent *>(event);
                    if (midiActive())
                    {
                        if (key->key() == Qt::Key_Escape || key->key() == Qt::Key_Space ||
                            key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo))
                            return QApplication::sendEvent(current().page, event);
                        return QWidget::event(event);
                    }
                    const bool back = key->matches(QKeySequence::Undo), forward = key->matches(QKeySequence::Redo);
                    if (back || forward || key->key() == Qt::Key_Space || key->key() == Qt::Key_Escape)
                    {
                        key->accept();
                        if (event->type() == QEvent::KeyPress)
                        {
                            if (back || forward)
                                history(back);
                            else if (key->key() == Qt::Key_Escape)
                                dismiss();
                            else if (tick.isActive())
                                stop();
                            else
                                start();
                        }
                        return true;
                    }
                }
                return QWidget::event(event);
            }
            void setProject(const QString &manifest, const QString &sceneKey) override
            {
                const auto next = project_assets::projectId(manifest).isEmpty() ? QString() : manifest;
                const auto key = manifest.isEmpty() ? sceneKey : manifest;
                const bool reset = scope != key && (!scope.isEmpty() || !manifest.isEmpty());
                if (reset)
                {
                    stop();
                    finishNode();
                    if (pages->currentWidget() != tonePage)
                        mode(roll->fx);
                    for (auto &b : buffers)
                    {
                        forgetTimeline(b);
                        forgetMidi(b);
                    }
                    buffers[0] = {theme, {}, {}, true};
                    buffers[1] = {chime, {}, {}, false};
                    serial = 0;
                }
                project = next;
                scope = key;
                sharedButton->setVisible(!project.isEmpty());
                fillLibrary();
                if (reset)
                    mode(roll->fx);
            }
            void previewClip(const Clip &clip) override
            {
                stop();
                if (audible(clip.value))
                    player.preview(clip.value, chips[clip.effect]);
            }
            void openTrack(Clip clip) override
            {
                if (!valid(clip.value))
                {
                    message("Invalid project track.");
                    return;
                }
                finishNode();
                mode(clip.effect);
                checkpoint();
                load(clip.value);
            }
            bool effectTab() const override { return roll->fx; }
            void selectTab(bool effect) override
            {
                if (pages->currentWidget() != tonePage)
                    mode(effect);
                else
                    tabs->setCurrentIndex(effect ? 1 : 0);
            }
            void editSequence(bool tracker) override
            {
                if (!check() || (tracker && !studio_tracker::available()))
                    return;
                const auto path = tracker ? studio_midi::chooseTracker(this) : QString();
                if (tracker && path.isEmpty())
                    return;
                convert(path, roll->fx, false);
            }
            void openMidi(const QString &path, bool fx) override
            {
                convert(path, fx, !path.isEmpty());
            }
            void arrange(const QString &value, QJsonObject data = {})
            {
                const bool fx = roll->fx;
                if (applyNode && fx != nodeEffect)
                {
                    message("Return to the node's tab first.");
                    return;
                }
                const bool fromMidi = midiActive();
                if (data.isEmpty())
                {
                    const auto saved = sourceFor ? sourceFor(value, fx) : QJsonObject{};
                    if (score::timed(value) && saved.contains("arrangement"))
                        data = score::command({{"name", value.section('|', 0, 0)}, {"source", saved}});
                    else
                    {
                        data = score::command({{"clip", value}});
                        auto midi = value == current().value ? arrangement() : QJsonObject{};
                        if (midi.isEmpty())
                            midi = saved;
                        if (midi.contains("song"))
                        {
                            auto src = data["source"].toObject();
                            src["midi"] = midi;
                            data["source"] = src;
                        }
                    }
                }
                if (data.contains("error"))
                {
                    message(data["error"].toString());
                    return;
                }
                score::Share share;
                if (shared && !project.isEmpty())
                    share = [this, fx](QString clip, QJsonObject src)
                    {
                        shared({clip, fx, nodeTarget}, src);
                    };
                auto &b = current();
                forgetTimeline(b);
                b.timelineBase = b.value;
                const bool looping = !fx && !(applyNode && nodeOnce);
                b.timeline = score::editor(data, publishLabel(), looping, !fx && !applyNode, [this, fx, owner = &b](QString clip, QJsonObject src, bool once) -> QString
                                           {
                if(&current()!=owner || pages->currentWidget()!=owner->timeline || roll->fx!=fx) return "Reopen the intended clip.";
                return publishClip(clip,src,once?"once":""); }, [this, fromMidi]
                                           {
                forgetTimeline(current());
                if(fromMidi && current().page) pages->setCurrentWidget(current().page);
                else if(applyNode) {finishNode();back();}
                else mode(roll->fx);
                if(tabChanged)tabChanged(); }, [this, fromMidi](QJsonObject)
                                           {
                if(fromMidi && current().page) pages->setCurrentWidget(current().page);
                else editSequence(false);
                if(tabChanged)tabChanged(); }, share);
                pages->addWidget(b.timeline);
                showTimeline(b);
            }
            void convert(const QString &path, bool fx, bool projectFile)
            {
                stop();
                if (projectFile)
                    finishNode();
                if (fx != roll->fx)
                    mode(fx);
                auto &b = buffer(fx);
                const bool fromTimeline = arrangementActive() && path.isEmpty();
                const auto draft = fromTimeline ? score::draft(b.timeline) : QJsonObject{};
                if (fromTimeline && draft.isEmpty())
                    return;
                const QString clip = fromTimeline ? draft["clip"].toString() : b.value;
                if (b.page && b.source != clip)
                {
                    if (b.source.section('|', 1) == clip.section('|', 1))
                    {
                        b.page->renameClip(clip.section('|', 0, 0));
                        b.source = clip;
                    }
                    else if (b.page->hasEdits() && path.isEmpty())
                    {
                        QMessageBox ask(QMessageBox::Question, "Reopen MIDI", "The game tones changed. Choose which version to edit.", QMessageBox::Cancel, this);
                        auto *resume = ask.addButton("Resume MIDI", QMessageBox::AcceptRole);
                        auto *rebuild = ask.addButton("Use changed tones", QMessageBox::ActionRole);
                        ask.setDefaultButton(QMessageBox::Cancel);
                        ask.exec();
                        if (ask.clickedButton() == rebuild)
                            forgetMidi(b);
                        else if (ask.clickedButton() == resume)
                            b.page->renameClip(clip.section('|', 0, 0));
                        else
                            return;
                    }
                    else
                        forgetMidi(b);
                }
                if (!b.page)
                {
                    b.source = clip;
                    auto *editor = studio_midi::createEditor(this, clip, fx, path, chips[fx], project);
                    b.page = editor;
                    pages->addWidget(b.page);
                    editor->arrange = [this](QJsonObject result)
                    { arrange({}, result); };
                    if (path.isEmpty())
                    {
                        auto data = fromTimeline ? draft["source"].toObject() : arrangement();
                        if (data.isEmpty() && sourceFor)
                            data = sourceFor(clip, fx);
                        if (data.contains("arrangement"))
                            data = data["midi"].toObject();
                        if (!data.isEmpty())
                            editor->restoreSource(data);
                    }
                    editor->publish = [this, editor, fx](QString value, QJsonObject data) -> QString
                    {
                        if (current().page != editor || roll->fx != fx)
                            return "Reopen the intended clip.";
                        return publishClip(value, data);
                    };
                    editor->done = [this, fx, editor](const QString &value, bool discard)
                    {
                        if (!midiActive() || current().page != editor)
                            return;
                        // Install the conversion before choosing which page to show.
                        // Loading the old T1 value first would reopen its timeline.
                        mode(fx, value);
                        if (discard)
                            forgetMidi(current());
                        else if (!value.isEmpty())
                        {
                            current().source = value;
                            current().converted = value;
                            current().arrangement = editor->source();
                            message("Converted to tones. Use a save action to keep the arrangement.");
                        }
                        roll->setFocus();
                    };
                }
                else if (!path.isEmpty())
                    b.page->importFile(path);
                b.page->configurePublish(!applyNode || fx == nodeEffect ? publishLabel() : QString());
                pages->setCurrentWidget(b.page);
                updateGeometry();
                b.page->setFocus();
                if (tabChanged)
                    tabChanged();
            }
            void setArena(bool enabled) override
            {
                arena = enabled;
                updateAction();
            }
            void editNode(Clip initial, ApplyTrack apply) override
            {
                if (applyNode && !initial.target.isEmpty() && initial.target == nodeTarget && initial.value == nodeSource)
                {
                    applyNode = std::move(apply);
                    if (!midiActive() && !arrangementActive())
                        mode(initial.effect);
                    return;
                }
                if (applyNode && !nodeTarget.isEmpty() &&
                    (nodeBuffer.value != nodeSource || nodeBuffer.page || nodeBuffer.timeline))
                {
                    message("Use track or Cancel the current draft before opening another sound.");
                    return;
                }
                nodeTarget = initial.target;
                nodeSource = initial.value;
                if (!applyNode)
                    previousMode = roll->fx;
                applyNode = std::move(apply);
                nodeEffect = initial.effect;
                nodeOnce = initial.once;
                const bool ok = valid(initial.value);
                forgetTimeline(nodeBuffer);
                forgetMidi(nodeBuffer);
                nodeBuffer = {ok ? initial.value : (nodeEffect ? chime : theme), {}, {}, !nodeEffect};
                mode(nodeEffect);
                if (!ok)
                    message("Invalid track. Use track replaces it with the displayed pattern. Cancel keeps the original.");
            }
            void finishNode() override
            {
                if (!applyNode)
                    return;
                applyNode = {};
                nodeTarget.clear();
                mode(previousMode);
                forgetTimeline(nodeBuffer);
                forgetMidi(nodeBuffer);
            }

        public:
            QSize sizeHint() const override { return {1000, 380}; }
            Composer()
            {
                setObjectName("AudioStudio");
                library.beginGroup("gameplay/tracks");
                pages->setContentsMargins(0, 0, 0, 0);
                pages->addWidget(tonePage);
                auto *page = new QVBoxLayout(tonePage);
                page->setContentsMargins(5, 2, 5, 4);
                page->setSpacing(2);
                auto row = [](QVBoxLayout *box)
                {
                    auto *line = new QHBoxLayout;
                    line->setSpacing(4);
                    box->addLayout(line);
                    return line;
                };
                auto button = [this](QHBoxLayout *line, QString title, auto run, QString id = "", QIcon glyph = {})
                {
                    auto *b = new CompactCommand(glyph.isNull() ? commandIcon(title) : glyph, title);
                    b->setObjectName(id);
                    b->setAccessibleName(title);
                    b->setAutoDefault(false);
                    line->addWidget(b);
                    connect(b, &QPushButton::clicked, this, run);
                    return b;
                };

                // Match the scene ribbon. Playback stays put when the task changes.
                auto *top = row(page);
                tabs->setObjectName("CommandTabs");
                tabs->setAccessibleName("Audio tools");
                tabs->setDrawBase(false);
                tabs->setExpanding(false);
                tabs->addTab("Music");
                tabs->addTab("Sound FX");
                top->addWidget(tabs);
                button(top, "New", [this]
                       {
            stop();checkpoint();
            QString title;
            do {
                title=(roll->fx?"Effect":"Music")+QString::number(++serial);
            } while(!list->findItems(title,Qt::MatchExactly).isEmpty());
            load(Pattern(title,roll->fx?60:125,QList<int>(roll->fx?8:16,0)).value());
            message("Blank draft · Draw a note or open MIDI to record."); }, "NewClip")
                    ->setToolTip("Start a named blank draft. Undo restores the previous clip.");
                button(top, "MIDI…", [this]
                       { editSequence(false); }, "MidiEditor")
                    ->setToolTip("Record or edit MIDI and import tracker modules such as XM, MOD, IT and S3M.");
                button(top, "Arrange…", [this]
                       { editArrangement(); }, "ArrangeClip")
                    ->setToolTip("Arrange this draft as named patterns. The original stays unchanged until you save.");
                button(top, "Import…", [this]
                       {
            if(!check()) return;
            const auto filters=studio_tracker::available()?"Music files (*.mid *.midi *.xm *.it *.s3m *.mod *.mptm *.mtm *.669 *.stm *.far *.okt *.med)":"MIDI (*.mid *.midi)";
            const auto path=QFileDialog::getOpenFileName(this,"Import music",{},filters);
            if(!path.isEmpty()) convert(path,roll->fx,false); }, "ImportClip")
                    ->setToolTip("Open MIDI or tracker music for editing and game preview.");
                auto *tracker = button(top, "Tracker…", [this]
                                       { editSequence(true); }, "TrackerImport");
                tracker->setEnabled(studio_tracker::available());
                tracker->setToolTip(studio_tracker::available() ? "Import tracker notes into the current Music or Sound FX draft." : "Requires libopenmpt.");
                connect(tabs, &QTabBar::currentChanged, this, [this](int i)
                        { mode(i == 1); });
                top->addWidget(commandDivider());
                undo = button(top, "Undo", [this]
                              { history(true); }, "UndoClip");
                redo = button(top, "Redo", [this]
                              { history(false); }, "RedoClip");
                button(top, "Clear", [this]
                       {checkpoint();stop();roll->notes.fill(0);sync(); }, "ClearClip");
                top->addStretch();
                auto field = [](QHBoxLayout *line, QString title, QSpinBox *spin)
                {
                    auto *label = new QLabel(title);
                    label->setBuddy(spin);
                    line->addWidget(label);
                    line->addWidget(spin);
                };
                steps->setObjectName("Steps");
                steps->setRange(1, 32);
                field(top, "Steps", steps);
                top->addSpacing(6);
                ms->setObjectName("StepMs");
                ms->setRange(40, 2000);
                ms->setSuffix(" ms");
                field(top, "Step", ms);
                bpm->setRange(8, 375);
                bpm->setSuffix(" BPM");
                bpm->setObjectName("BPM");
                bpm->setAccessibleName("Tempo in beats per minute");
                top->addWidget(bpm);
                top->addStretch();
                top->addWidget(commandDivider());
                clock->setObjectName("ViewLabel");
                clock->setMinimumWidth(fontMetrics().horizontalAdvance("88.888") + 10);
                clock->setAlignment(Qt::AlignCenter);
                top->addWidget(clock);
                auto *play = new QToolButton;
                play->setObjectName("play");
                play->setIcon(author::icon(author::Icon::Play, true));
                play->setText("Play");
                play->setToolTip("Play the current track (Space)");
                play->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                connect(play, &QToolButton::clicked, this, [this]
                        { start(); });
                top->addWidget(play);
                button(top, "Stop", [this]
                       { stop(); }, "StopClip");
                loop = button(top, "Loop", [this]
                              { current().loop = loop->isChecked(); }, "LoopClip");
                loop->setCheckable(true);
                test = button(top, "Test FX", [this]
                              { playEffect(); }, "TestFX");
                test->setToolTip("Interrupt this melody with the Sound FX clip, then resume on the next step.");
                auto policy = test->sizePolicy();
                policy.setRetainSizeWhenHidden(true);
                test->setSizePolicy(policy);

                auto *body = row(page);
                body->setSpacing(8);
                page->setStretchFactor(body, 1);
                auto *side = new QVBoxLayout;
                body->addLayout(side);
                auto *heading = new QLabel("Track Library");
                heading->setObjectName("PanelHeading");
                side->addWidget(heading);
                list->setIconSize({18, 18});
                list->setMinimumHeight(64);
                list->setObjectName("TrackLibrary");
                list->setAccessibleName(heading->text());
                list->setFixedWidth(fontMetrics().horizontalAdvance("MMMMMMMMMMMM") + 34);
                side->addWidget(list, 1);
                auto *forget = new QPushButton("Remove from My Tracks");
                forget->setObjectName("RemoveMyTrack");
                forget->setToolTip("Remove the selected personal copy. Built-ins and project assets stay in their libraries.");
                forget->setEnabled(false);
                sharedButton->setObjectName("SharedClips");
                sharedButton->setToolTip("Link saved Music and Sound FX nodes across rooms, or make one use unique.");
                sharedButton->hide();
                side->addWidget(sharedButton);
                connect(sharedButton, &QPushButton::clicked, this, [this]
                        {
            if(shared)shared({current().value,roll->fx,nodeTarget},arrangement()); });
                side->addWidget(forget);
                connect(list, &QListWidget::currentItemChanged, this, [forget](QListWidgetItem *item)
                        { forget->setEnabled(item && !item->data(Qt::UserRole + 2).toString().isEmpty()); });
                connect(forget, &QPushButton::clicked, this, [this]
                        {
            auto *item=list->currentItem();
            if(!item || !item->isSelected())return;
            const auto key=item->data(Qt::UserRole+2).toString();
            const auto value=item->data(Qt::UserRole).toString();
            if(key.isEmpty() || QMessageBox::question(this,"Remove from My Tracks",
               "Remove "+key+" from My Tracks? Existing nodes keep their copies.",
               QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return;
            if(library.value(key).toString()!=value){message("The saved track changed. Select it again.");fillLibrary();return;}
            auto issue=saved_items::forget("track",key);
            fillLibrary();message(issue.isEmpty()?"Removed from My Tracks.":issue); });
                auto *del = new QShortcut(QKeySequence::Delete, list);
                del->setContext(Qt::WidgetShortcut);
                connect(del, &QShortcut::activated, forget, &QPushButton::click);
                fillLibrary();
                connect(list, &QListWidget::itemClicked, this, [this](QListWidgetItem *item)
                        {
            auto s=item->data(Qt::UserRole).toString();
            if(s.isEmpty()) return;
            mode(item->data(Qt::UserRole+1).toBool());
            checkpoint();load(s); });
                itemShortcuts(list, [this, forget](auto add, auto *item)
                              {
            if(item->data(Qt::UserRole).toString().isEmpty()) return;
            add(item->data(Qt::UserRole+1).toBool()?"Edit Sound FX":"Edit Music",
                [this,item]{list->itemClicked(item);});
            const auto value=item->data(Qt::UserRole).toString();
            if(!score::timed(value)) add("Open MIDI editor",[this,item]{list->itemClicked(item);editSequence(false);});
            add("Open arrangement",[this,item,value]{
                mode(item->data(Qt::UserRole+1).toBool());
                arrange(value);
            });
            add("Preview",[this,item,value]{
                previewClip({value,item->data(Qt::UserRole+1).toBool()});
            })->setEnabled(audible(value));
            if(!project.isEmpty() && shared)add("Shared clips…",[this,item]{
                shared({item->data(Qt::UserRole).toString(),item->data(Qt::UserRole+1).toBool()},{});
            });
            if(!item->data(Qt::UserRole+2).toString().isEmpty())
                add("Remove from My Tracks",[forget]{forget->click();}); });
                connect(list, &QListWidget::itemActivated, list, &QListWidget::itemClicked);

                body->addWidget(roll, 1);
                setFocusProxy(roll);
                auto *inspector = new QVBoxLayout;
                inspector->setSpacing(1);
                body->addLayout(inspector);
                auto *track = row(inspector);
                track->addWidget(new QLabel("Track name"));
                name->setMaxLength(20);
                name->setObjectName("TrackName");
                name->setMinimumWidth(90);
                name->setValidator(new QRegularExpressionValidator(QRegularExpression("[A-Za-z_][A-Za-z0-9_]{0,19}"), name));
                name->setToolTip("Name · letters, digits and underscores");
                name->setAccessibleName("Track name");
                track->addWidget(name, 1);
                auto *info = row(inspector);
                selection->setObjectName("ViewLabel");
                selection->setMinimumWidth(fontMetrics().horizontalAdvance("Step 32   /   C♯8") + 14);
                info->addWidget(selection);
                hz->setObjectName("Frequency");
                hz->setRange(0, 5000);
                hz->setSuffix(" Hz");
                hz->setSpecialValueText("Rest");
                hz->setAccessibleName("Selected step frequency");
                info->addWidget(hz);
                button(info, "Rest", [this]
                       { hz->setValue(0); });
                auto *nav = row(inspector);
                auto *octave = new QHBoxLayout(octaves);
                octave->setContentsMargins(0, 0, 0, 0);
                octave->setSpacing(4);

                button(octave, "Oct −", [this]
                       {roll->bottom=qMax(27,roll->bottom-12);roll->update(); })
                    ->setToolTip("Show the octave below");
                button(octave, "Oct +", [this]
                       {roll->bottom=qMin(roll->highestBase(),roll->bottom+12);roll->update(); })
                    ->setToolTip("Show the octave above");
                nav->addWidget(octaves);
                nav->addStretch();
                nav->addWidget(duration);
                headingTools->setObjectName("PanelHeading");
                headingTools->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
                headingTools->setMaximumHeight(headingTools->sizeHint().height());
                inspector->addWidget(headingTools, 1);
                auto *variations = row(inspector);
                button(variations, "Generate", [this]
                       { generate(false); }, "Generate", studio_icons::glyph(studio_icons::Mark::Dice));
                button(variations, "Mutate", [this]
                       { generate(true); }, "Mutate");
                variations = row(inspector);
                auto lock = studio_icons::glyph(studio_icons::Mark::Lock);
                lockRhythm = button(variations, "Lock rests", [this](bool on)
                                    {if(on)lockPitch->setChecked(false); }, "LockRests", lock);
                lockPitch = button(variations, "Lock pitch", [this](bool on)
                                   {if(on)lockRhythm->setChecked(false); }, "LockPitch", lock);
                lockRhythm->setCheckable(true);
                lockPitch->setCheckable(true);

                inspector->addStretch();

                auto *bottom = row(page);
                feedback->setTextFormat(Qt::PlainText);
                feedback->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                feedback->setMinimumHeight(fontMetrics().height() + 4);
                bottom->addWidget(new QLabel("Chip"));
                chip->setAccessibleName("Preview chip");
                chip->setObjectName("AudioChip");
                chip->setToolTip("Sound for desktop audition and WAV export. Game rules keep the original tone sequence.");
                for (auto id : studio_chip::chips())
                    chip->addItem(studio_chip::label(id), id);
                connect(chip, &QComboBox::activated, this, [this]
                        {
            stop();
            chips[roll->fx]=chip->currentData().toString();
            message("Preview and WAV use "+chip->currentText()+". Games keep tones."); });
                bottom->addWidget(chip);
                bottom->addWidget(feedback, 1);
                button(bottom, "Export WAV…", [this]
                       { exportWave(); });
                saveTrack = button(bottom, "Save track", [this]
                                   { save(); }, "SaveTrack");
                saveTrack->setToolTip("Save to Project tracks or to My Tracks in a standalone scene");
                bottom->addWidget(commandDivider());
                cancel = button(bottom, "Cancel", [this]
                                {finishNode();back(); }, "CancelNode");
                insert = new QPushButton;
                insert->setAutoDefault(false);
                insert->setObjectName("Main");
                bottom->addWidget(insert);
                quick = button(bottom, "Set music && save", [this]
                               { publishCurrent(); }, "PublishClip");
                destinations->setObjectName("AudioDestinations");
                destinations->setArrowType(Qt::DownArrow);
                destinations->setAccessibleName("Other audio destinations");
                destinations->setToolTip("Play once, attach to the selected object or keep a library copy");
                destinations->setPopupMode(QToolButton::InstantPopup);
                auto *menu = new QMenu(destinations);
                destinations->setMenu(menu);
                bottom->addWidget(destinations);
                connect(menu, &QMenu::aboutToShow, this, [this, menu]
                        {
            menu->clear();
            if(!roll->fx) menu->addAction("Play once on start && save",this,[this]{publishCurrent("once");});
            auto *object=menu->addAction("Set selected object success clip && save",this,[this]{publishCurrent("object");});
            object->setEnabled(selectedTrigger && !selectedTrigger().isEmpty());
            menu->addAction("Save to library",this,[this]{save();});
            menu->addAction(insert->text()+" in Node Editor",insert,&QPushButton::click); });
                connect(insert, &QPushButton::clicked, this, [this]
                        {
            if(!check() || !rememberSource()) return;
            stop();
            if(!applyNode) {add({current().value,roll->fx});return;}
            if(applyNode(current().value)) {finishNode();back();}
            else message("Track not applied. Review the selected rule or Cancel to keep the original."); });
                tick.setInterval(12);
                tick.setTimerType(Qt::PreciseTimer);
                connect(&tick, &QTimer::timeout, this, [this]
                        { advance(); });
                roll->message = [this](QString text)
                { message(text); };
                roll->checkpoint = [this]
                {checkpoint();stop(); };
                roll->changed = [this](int f)
                {sync();if(previewEdits)audition(f); };
                roll->audition = [this](int f)
                { audition(f); };
                connect(name, &QLineEdit::textEdited, this, [this]
                        {checkpoint();sync(); });
                for (auto *spin : {steps, ms, bpm, hz})
                    spin->setKeyboardTracking(false);
                connect(steps, &QSpinBox::valueChanged, this, [this](int n)
                        {
            if(updating) return;
            checkpoint();stop();roll->notes.resize(n);roll->selected=qMin(roll->selected,n-1);sync(); });
                connect(ms, &QSpinBox::valueChanged, this, [this]
                        {if(!updating){checkpoint();stop();sync();} });
                connect(bpm, &QSpinBox::valueChanged, this, [this](int b)
                        {if(!updating) ms->setValue(qRound(15000./b)); });
                connect(hz, &QSpinBox::valueChanged, this, [this](int n)
                        {
            if(updating) return;
            int &v=roll->notes[roll->selected];
            checkpoint();stop();
            v=n>0 && n<40 ? (v>=40?0:40) : n;
            roll->reveal();sync();if(previewEdits)audition(v); });
                mode(false);
            }
        };
    }

    QString Workspace::storeSource(const QString &manifest, const QString &clip, bool fx, const QJsonObject &source, bool preview) const
    {
        if (source.isEmpty())
            return {};
        // Standalone scenes and unapplied graph edits both key sources by family
        // and playback data. Equal playback does not imply equal MIDI originals.
        if (project_assets::projectId(manifest).isEmpty())
        {
            const auto staged = stagedSources.value(project_assets::audioKey(clip, fx)).toObject();
            const auto saved = sourceFor ? sourceFor(clip, fx) : QJsonObject{};
            if ((!staged.isEmpty() && staged != source) || (!saved.isEmpty() && saved != source))
                return "Another arrangement uses these exact tones. Rename this track to keep both.";
        }
        return project_assets::storeAudioSource(manifest, clip, fx, source, preview);
    }

    bool audible(const QString &clip)
    {
        if (!valid(clip))
            return false;
        if (score::timed(clip))
            return score::command({{"clip", clip}})["audible"].toBool();
        const Pattern pattern(clip);
        for (auto hz : pattern.notes)
            if (hz > 0)
                return true;
        return false;
    }
    QJsonObject noteEdit(const QJsonObject &args)
    {
        const auto clip = args["clip"].toString();
        if (!valid(clip))
            return {{"error", "Choose a valid game clip."}};
        if (score::timed(clip))
            return {{"error", "Use audio.arrange for a timeline."}};
        Pattern p(clip);
        int step = args["step"].toInt(-1);
        if (step < 0 || step >= p.notes.size() || !p.notes[step])
            return {{"error", "Choose a voiced step."}};
        const auto old = span(p.notes, step);
        int start = args["start"].toInt(old.start), length = args["length"].toInt(old.end - old.start);
        if (start < 0 || start >= 32 || length < 1 || length > 32)
            return {{"error", "Use steps 0–31 and length 1–32."}};
        const auto issue = adjust(p.notes, step, {start, start + length, args["hz"].toInt(old.hz)});
        if (!issue.isEmpty())
            return {{"error", issue}};
        const auto result = span(p.notes, start);
        return {{"clip", p.value()}, {"start", result.start}, {"length", result.end - result.start}, {"hz", result.hz}};
    }

    QList<Clip> factoryClips()
    {
        return {
            {theme, false},
            {"Meadow|180|392,494,587,0,494,440,392,0", false},
            {"Nightfall|150|220,262,330,392,440,0,392,330,196,247,294,370,392,0,330,294", false},
            {"Orbit|100|330,494,659,494,392,494,659,494,294,440,587,440,262,392,523,392", false},
            {chime, true},
            {"Coin|80|784,1047", true},
            {"Jump|45|196,247,330,440,587,784,1047,1319", true},
            {"Laser|40|2500,1860,1400,950,550,360,240,160,100,60", true},
            {"Hit|40|185,92,155,66,55,42", true},
            {"Step|80|196,131", true}};
    }

    QIcon icon() { return commandIcon("Audio Studio"); }
    Workspace *Workspace::create() { return new Composer; }

    QByteArray wav(const QString &value, int startTick)
    {
        if (!valid(value))
            return {};
        constexpr int rate = 22050;
        auto data = TrackPlayer::render(value, rate, 1, startTick);
        if (data.isEmpty())
            return {};
        QByteArray bytes;
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out.writeRawData("RIFF", 4);
        out << quint32(36 + data.size());
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << quint16(1) << quint32(rate) << quint32(2 * rate) << quint16(2) << quint16(16);
        out.writeRawData("data", 4);
        out << quint32(data.size());
        if (QSysInfo::ByteOrder == QSysInfo::BigEndian)
            for (int i = 0; i < data.size(); i += 2)
                std::swap(data[i], data[i + 1]);
        return bytes + data;
    }
}
