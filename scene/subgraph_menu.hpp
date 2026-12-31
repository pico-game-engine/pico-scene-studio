#pragma once
#include "rule_explorer.hpp"
#include "tool_form.hpp"
#include "draft_input.hpp"
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>

namespace studio_nodes
{
    // All operations go through the same draft, history and live-update path as
    // ordinary nodes. This menu never owns a second copy of the scene.
    class SubgraphMenu final : public QMenu
    {
        Canvas &canvas;
        RuleExplorer &explorer;
        Graph &graph;
        QString route(int i, subgraphs::ResultRoute &plan)
        {
            auto next = graph;
            const auto issue = subgraphs::routeResult(next, i, canvas.catalog.kind, plan);
            if (!issue.isEmpty())
                return issue;
            canvas.checkpoint();
            graph = std::move(next);
            ++canvas.indexGeneration;
            canvas.refresh();
            canvas.openDefinition(i);
            canvas.report(plan.cases.isEmpty() ? "Edit " + plan.success + " for a nonzero result or " + plan.denied + " for zero." : "Follow Else to the next test. Unmatched results run " + plan.fallback + ".");
            return {};
        }
        void prompt(QString title, QString suggestion, std::function<void(QString)> apply, QString previous = {})
        {
            draft_input::text(parentWidget(), title, "Subgraph name", suggestion,
                              [this, apply, previous, before = encode(graph), selection = canvas.selected](QString fn) -> QString
                              {
                                  if (fn == previous)
                                      return {};
                                  static const QRegularExpression valid(R"(\A[A-Za-z_][A-Za-z0-9_]{0,19}\z)");
                                  if (before != encode(graph) || selection != canvas.selected)
                                      return "The graph or selection changed. Select the nodes again.";
                                  if (!valid.match(fn).hasMatch())
                                      return "Use up to 20 letters, digits or underscores. Start with a letter or underscore.";
                                  if (subgraphs::reserved(graph).contains(fn))
                                      return "This name is in use. Choose a different subgraph name.";
                                  apply(fn);
                                  return {};
                              });
        }
        void create(bool extract)
        {
            prompt(extract ? "Extract subgraph" : "New subgraph", subgraphs::unique("mechanic", subgraphs::reserved(graph)),
                   [this, extract](QString fn)
                   {
                       if (!extract)
                       {
                           canvas.append(fromRules(QJsonArray{QJsonValue(QJsonArray{"function:" + fn, "always", "", "chime", ""})}));
                           explorer.locate(subgraphs::entry(graph, fn), {}, true);
                           return;
                       }
                       const auto error = subgraphs::extractionIssue(graph, canvas.selected);
                       if (!error.isEmpty())
                       {
                           canvas.report(error);
                           return;
                       }
                       int call;
                       auto next = subgraphs::extract(graph, canvas.selected, fn, call);
                       canvas.checkpoint();
                       graph = std::move(next);
                       ++canvas.indexGeneration;
                       canvas.selected = {call};
                       canvas.refresh();
                       canvas.openDefinition(call);
                   });
        }
        void addCall(int source, QString fn)
        {
            const int row = subgraphs::entry(graph, fn);
            if (row < 0)
                return;
            const auto signature = graph[row].value;
            QString arg = fn;
            if (signature.contains('|'))
            {
                QStringList defaults;
                for (auto param : signature.section('|', 1, 1).split(','))
                    defaults << (param.endsWith(":item") ? "item@Coin" : param.endsWith(":music") ? "music@Loop@125@262.330.392"
                                                                     : param.endsWith(":fx")      ? "fx@Coin@80@784.1047"
                                                                                                  : "0");
                arg += "|" + defaults.join(',') + "|local.result";
            }
            if (source < 0)
            {
                canvas.append(fromRules(QJsonArray{QJsonValue(QJsonArray{"start", "always", "", "call", arg})}));
                explorer.locate(graph.size() - 1);
            }
            else
            {
                canvas.checkpoint();
                const auto pos = canvas.freePosition(graph[source].pos + QPointF(222, 0));
                const int i = graph.size();
                graph.append(Node{Action, "call", arg, pos, source});
                canvas.selected = {i};
                canvas.refresh();
                canvas.frame();
            }
            if (signature.contains('|'))
                canvas.report("Choose Call arguments… to set inputs and a result counter.");
        }
        void detach(int i, QString fn)
        {
            QList<int> indices;
            for (int j = 0; j < graph.size(); ++j)
                if (subgraphs::owner(graph, j) == fn)
                    indices << j;
            if (indices.isEmpty())
                return;
            auto part = subset(graph, indices);
            isolateValues(part);
            const auto fresh = subgraphs::unique(fn, subgraphs::reserved(graph));
            subgraphs::rename(part, fn, fresh);
            canvas.checkpoint();
            subgraphs::relink(graph[i], fn, fresh);
            const int base = graph.size();
            const auto offset = QPointF(0, bounds(graph).bottom() + 74 - bounds(part).top());
            for (auto n : part)
            {
                n.pos += offset;
                n.group = 0;
                n.name.clear();
                if (n.input >= 0)
                    n.input += base;
                graph.append(n);
            }
            canvas.refresh();
            canvas.openDefinition(i);
        }
        void rebuild()
        {
            clearNodeMenu(this);
            canvas.finishEdit();
            const int i = canvas.current();
            const bool call = i >= 0 && (graph[i].op == "call" || graph[i].op == "invoke");
            const auto fn = call ? subgraphs::name(graph[i]) : i >= 0 ? subgraphs::owner(graph, i)
                                                                      : explorer.activeFunction();
            const int target = subgraphs::entry(graph, fn);
            const int source = i >= 0 && graph[i].type <= Condition ? i : -1;
            QMap<QString, int> definitions;
            for (int n = 0; n < graph.size(); ++n)
                if (graph[n].op == "function")
                    if (!definitions.contains(subgraphs::name(graph[n])))
                        definitions.insert(subgraphs::name(graph[n]), n);
            auto *fresh = addAction("New subgraph…", this, [this]
                                    { create(false); });
            fresh->setToolTip("Start a shared definition with a chime. Replace the action and add callers in this scene.");
            auto *split = addAction("Split branches", this, [this, i]
                                    {
            auto next=graph;
            QString yes,no;
            auto issue=subgraphs::splitBranches(next,i,yes,no);
            if(!issue.isEmpty()) {canvas.report(issue);return;}
            canvas.checkpoint();
            graph=std::move(next);
            canvas.refresh();
            canvas.report("Open "+yes+" or "+no+" to add steps to that branch."); });
            split->setEnabled(i >= 0 && graph[i].type == Condition);
            split->setToolTip("Turn the Action and Else into separate editable sequences. Check the condition once.");
            if (call && graph[i].op == "call" && graph[i].value.contains('|'))
            {
                auto *route = addAction("Route result", this, [this, i]
                                        {
                subgraphs::ResultRoute plan;
                const auto problem=this->route(i,plan);
                if(!problem.isEmpty()) canvas.report(problem); });
                route->setToolTip("Run this call once and branch to two editable subgraphs. Replace the Success and Denied messages.");
                if (subgraphs::integerCall(graph, i))
                    addAction("Route integer result…", this, [this, i]
                              { integerDialog(i); });
            }
            const auto issue = subgraphs::extractionIssue(graph, canvas.selected);
            auto *extract = addAction("Extract subgraph…", this, [this]
                                      { create(true); });
            extract->setEnabled(issue.isEmpty());
            extract->setToolTip(issue.isEmpty() ? "Replace selected actions with a call. Keep their order and original trigger." : issue);
            if (!definitions.isEmpty())
            {
                auto *open = addMenu("Open subgraph");
                auto *remove = addMenu("Remove Subgraph…");
                open->menuAction()->setToolTip("Edit every rule belonging to a shared function in this scene.");
                auto *use = addMenu(source < 0 ? "Call on Game starts" : "Add call");
                use->menuAction()->setToolTip(source < 0 ? "Add a new Game starts rule. Select a trigger or condition to call from it instead." : "Connect a shared function to the selected trigger or condition.");
                const auto blocked = subgraphs::recursiveTargets(graph, source);
                for (auto it = definitions.cbegin(); it != definitions.cend(); ++it)
                {
                    const auto key = it.key();
                    const int dest = it.value();
                    remove->addAction(key, this, [this, dest, key]
                                      {
                    if(subgraphs::entry(graph,key)==dest)canvas.removeSelection({dest},"subgraph"); });
                    open->addAction(key, this, [this, dest]
                                    { explorer.locate(dest, explorer.activeProp(), true); })
                        ->setToolTip("Edit " + graph[dest].value + " for every caller in this scene.");
                    auto *insert = use->addAction(key, this, [this, source, key]
                                                  { addCall(source, key); });
                    insert->setEnabled(!blocked.contains(key));
                    insert->setToolTip(insert->isEnabled() ? "Run " + graph[dest].value + " and return to the calling rule." : "Calling this function would create a loop.");
                }
            }
            if (target < 0)
                return;
            addSection(fn);
            if (call)
                addAction("Open definition", this, [this, i]
                          { canvas.openDefinition(i); })
                    ->setToolTip("Follow this call into the shared subgraph. Alt+Left returns here.");
            auto *callers = addMenu("Find callers");
            callers->menuAction()->setToolTip("Jump to a direct call, a prop call or a state transition using " + fn + ".");
            int number = 0;
            for (int j = 0; j < graph.size(); ++j)
            {
                const auto &n = graph[j];
                if (n.type == Action)
                    ++number;
                if (n.type < Action || !subgraphs::references(n).contains(fn))
                    continue;
                const int root = subgraphs::root(graph, j);
                QString from = "Disconnected";
                if (root >= 0)
                {
                    const auto &trigger = graph[root];
                    from = caption(trigger.op);
                    if (!trigger.value.isEmpty())
                        from += " · " + (propReference(trigger.op) && canvas.propName ? canvas.propName(trigger.value) : trigger.value.section('|', 0, 0));
                }
                if (n.op == "invoke" && canvas.propName)
                    from += " → " + canvas.propName(n.value.section('|', 0, 0));
                callers->addAction(QString("#%1  ").arg(number) + from + (n.type == Else ? " (Else)" : ""), this,
                                   [this, j]
                                   { explorer.locate(j); })
                    ->setToolTip("Focus this caller of " + fn + " in the graph.");
            }
            if (callers->isEmpty())
                callers->addAction("No callers yet")->setEnabled(false);
            addAction("Rename subgraph…", this, [this, fn]
                      { prompt("Rename subgraph", fn, [this, fn](QString next)
                               {
                canvas.checkpoint();subgraphs::rename(graph,fn,next);canvas.refresh(); }, fn); })
                ->setToolTip("Update the definition and all calls, including state transitions, in this scene.");
            if (call)
                addAction("Detach copy", this, [this, i, fn]
                          { detach(i, fn); })
                    ->setToolTip("Give just this caller its own copy. Nested subgraphs and named state remain shared.");
        }

    public:
        void integerDialog(int i)
        {
            if (!subgraphs::integerCall(graph, i))
                return;
            const auto before = encode(graph);
            auto *d = new ToolForm(&canvas);
            d->setWindowTitle("Route integer result");
            auto *layout = new QVBoxLayout(d);
            auto *intro = new QLabel("Call " + subgraphs::name(graph[i]) + " once. Match " + graph[i].value.section('|', 2) +
                                     " to one new subgraph. All other results use the fallback.");
            intro->setWordWrap(true);
            layout->addWidget(intro);
            auto *fields = new QFormLayout;
            fields->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
            layout->addLayout(fields);
            auto used = subgraphs::reserved(graph);
            auto *wrapper = new QLineEdit(subgraphs::unique("routeResult", used));
            auto *fallback = new QLineEdit(subgraphs::unique("otherwise", used));
            fields->addRow("Wrapper", wrapper);
            fields->addRow("Fallback", fallback);
            auto *grid = new QGridLayout;
            grid->addWidget(new QLabel("Integer"), 0, 0);
            grid->addWidget(new QLabel("Exit name"), 0, 1);
            grid->setColumnStretch(1, 1);
            layout->addLayout(grid);
            auto *add = new QPushButton("Add exit");
            layout->addWidget(add);
            auto *hint = new QLabel("Use distinct integers and unused function names. Open each exit to replace its message.");
            hint->setWordWrap(true);
            layout->addWidget(hint);
            layout->addStretch();
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            layout->addWidget(buttons);
            struct Row
            {
                QSpinBox *value;
                QLineEdit *name;
                QPushButton *remove;
            };
            auto &rows = d->keep<QList<Row>>();
            auto refresh = [grid, add, &rows]
            {
                add->setEnabled(rows.size() < 8);
                for (int j = 0; j < rows.size(); ++j)
                {
                    const auto &r = rows[j];
                    grid->addWidget(r.value, j + 1, 0);
                    grid->addWidget(r.name, j + 1, 1);
                    grid->addWidget(r.remove, j + 1, 2);
                    r.value->setAccessibleName(QString("Integer %1").arg(j + 1));
                    r.name->setAccessibleName(QString("Exit name %1").arg(j + 1));
                    r.remove->setAccessibleName(QString("Remove exit %1").arg(j + 1));
                    r.remove->setEnabled(rows.size() > 1);
                    r.remove->setToolTip("Keep at least one integer exit and the fallback.");
                }
            };
            auto append = [d, &rows, used, refresh]
            {
                int key = 0;
                auto taken = used;
                QSet<int> values;
                for (const auto &row : rows)
                {
                    values.insert(row.value->value());
                    taken.insert(row.name->text());
                }
                while (values.contains(key))
                    ++key;
                auto *value = new QSpinBox;
                value->setRange(-999999, 999999);
                value->setValue(key);
                auto label = key == 0 ? QString("onDenied") : key == 1 ? QString("onGranted")
                                                                       : "onResult" + QString::number(key);
                auto *name = new QLineEdit(subgraphs::unique(label, taken));
                auto *remove = new QPushButton("Remove exit");
                rows.append({value, name, remove});
                auto drop = [&rows, value, name, remove, refresh]
                {
                    if (rows.size() <= 1)
                        return;
                    rows.removeIf([value](const Row &r)
                                  { return r.value == value; });
                    for (QWidget *w : QList<QWidget *>{value, name, remove})
                    {
                        w->hide();
                        w->deleteLater();
                    }
                    refresh();
                };
                connect(remove, &QPushButton::clicked, d, drop);
                value->setContextMenuPolicy(Qt::ActionsContextMenu);
                value->addAction("Remove exit", remove, &QPushButton::click);
                refresh();
                value->setFocus();
            };
            connect(add, &QPushButton::clicked, d, append);
            append();
            append();
            connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
            connect(buttons, &QDialogButtonBox::accepted, d, [this, d, i, before, hint, wrapper, fallback, &rows]
                    {
            if(before!=encode(graph)) {hint->setText("The graph changed. Cancel and reopen this call.");return;}
            subgraphs::ResultRoute plan;
            plan.wrapper=wrapper->text().trimmed();
            plan.fallback=fallback->text().trimmed();
            for(const auto &row:rows)
                plan.cases.append(QJsonObject{{"value",row.value->value()},{"name",row.name->text().trimmed()}});
            const auto issue=route(i,plan);
            if(!issue.isEmpty()) {hint->setText(issue);return;}
            d->accept(); });
            d->present();
        }
        SubgraphMenu(Canvas &c, RuleExplorer &e, QWidget *parent) : QMenu("Subgraphs", parent), canvas(c), explorer(e), graph(c.graph)
        {
            setObjectName("Subgraphs");
            menuAction()->setToolTip("Create a reusable mechanic, open a definition, insert a call or find its callers.");
            connect(this, &QMenu::aboutToShow, this, &SubgraphMenu::rebuild);
        }
    };
}
