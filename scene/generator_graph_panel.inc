// Generator document controls for the Node Editor. Every edit commits a validated
// recipe through Workspace::regenerate, including wire and layout changes.
class AssemblyPanel final : public QDockWidget {
    QJsonObject draft;
    int index=1;
    QComboBox *target,*source,*parentNode,*addSource;
    QWidget *props;
    QPushButton *remove;
    QVector<std::function<void(QJsonObject)>> readers;
    studio_nodes::GeneratorView view;
    std::function<void(QJsonObject)> commit;
    std::function<void(QString)> report;
    bool reading=false;

    void submit(QJsonObject cmd,int select) {
        try {
            auto next=graphEdit(draft,cmd);
            index=select;
            commit(next);
            load(next);
        } catch (const QString &issue) {
            load(draft);
            report(issue);
        }
    }
    void change(const QString &key,QJsonValue value) {
        if (reading || index<1) return;
        submit({{"op","edit"},{"index",index},{"values",QJsonObject{{key,value}}}},index);
    }
    void add(int parent,QString type) {
        submit({{"op","add"},{"parent",qMax(0,parent)},{"source",type}},draft["nodes"].toArray().size()+1);
    }
    void deleteNode(int i) {
        if (i<=0) {report("The Model root combines all components and cannot be removed.");return;}
        submit({{"op","remove"},{"index",i}},qMax(1,i-1));
    }
    void selectNode(int i) {
        QScopedValueRollback<bool> guard(reading,true);
        index=qMax(0,i);
        target->setCurrentIndex(i);
        auto node=draft["nodes"].toArray().at(index-1).toObject();
        props->setEnabled(!node.isEmpty());
        remove->setEnabled(!node.isEmpty() && target->count()>2);
        remove->setToolTip(remove->isEnabled() ? "Remove this component · Delete" : "Keep Model and at least one component");
        if (node.isEmpty())return;
        source->setCurrentText(node["source"].toString());
        parentNode->clear();
        const auto nodes=draft["nodes"].toArray();
        for(int candidate=0;candidate<target->count();++candidate) {
            int ancestor=candidate;
            while(ancestor && ancestor!=index)ancestor=nodes.at(ancestor-1).toObject()["parent"].toInt();
            if(!ancestor)parentNode->addItem(target->itemText(candidate),candidate);
        }
        parentNode->setCurrentIndex(parentNode->findData(node["parent"].toInt()));
        for(const auto &read:readers)read(node);
    }

  public:
    AssemblyPanel(QWidget *host,GeneratorControls numbers,std::function<void(QJsonObject)> edit,std::function<void(QString)> message)
        :QDockWidget("Node Editor · Generator",host),commit(edit),report(message) {
        setObjectName("GeneratorGraph");
        setAllowedAreas(Qt::BottomDockWidgetArea|Qt::TopDockWidgetArea);
        auto *root=new QWidget;
        auto *layout=new QVBoxLayout(root);
        layout->setContentsMargins(4,2,4,4);
        auto *commands=row(layout);
        target=combo(commands,{},"Selected node");
        target->setObjectName("ComponentIndex");
        addSource=combo(commands,componentSources(),"New component");
        addSource->setCurrentText("Box");
        addSource->setObjectName("NewComponent");
        button(commands,"Add Node",[this]{add(index,addSource->currentText());})->setObjectName("AddComponent");
        remove=button(commands,"Remove Node",[this]{deleteNode(index);});
        remove->setObjectName("RemoveComponent");
        button(commands,"Frame All",[this]{view.frame();});
        auto *split=new QSplitter(Qt::Horizontal);
        split->setChildrenCollapsible(false);
        layout->addWidget(split);
        view=studio_nodes::generatorView([this](int i){selectNode(i);},[this](int i) {
            auto *menu=new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            for(const auto &type:componentSources())
                menu->addAction("Add "+type,this,[this,i,type,before=draft]{
                    if(before==draft)add(i,type);
                });
            menu->popup(QCursor::pos());
        },[this](int i){deleteNode(i);},commit,report);
        split->addWidget(view.canvas);
        auto *scroll=new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setMinimumWidth(255);
        split->addWidget(scroll);
        split->setStretchFactor(0,1);
        split->setSizes({740,295});
        props=new QWidget;
        scroll->setWidget(props);
        auto *fields=new QVBoxLayout(props);
        fields->setContentsMargins(4,4,4,4);
        fields->setSpacing(3);
        auto *line=row(fields);
        label(line,"Component");
        source=combo(line,componentSources(),"Component source");
        line=row(fields);
        label(line,"Parent");
        parentNode=combo(line,{},"Parent component");
        parentNode->setObjectName("ComponentParent");
        connect(target,&QComboBox::activated,this,[this](int i){index=i;view.load(draft,index);});
        connect(source,&QComboBox::activated,this,[this]{change("source",source->currentText());});
        connect(parentNode,&QComboBox::activated,this,[this](int i){change("parent",parentNode->itemData(i).toInt());});
        auto *advanced=advancedNumbers(fields,"Component");
        label(fields,"Check a value to expose it in Inspector.");
        for(auto f:componentFields()) {
            auto *pair=row(fields);
            auto *expose=check(pair,f.label);
            expose->setObjectName("Expose_"+f.key);
            expose->setMinimumWidth(80);
            expose->setAccessibleName("Expose "+f.label);
            connect(expose,&QCheckBox::clicked,this,[=](bool enabled) {
                auto list=draft["nodes"].toArray().at(index-1).toObject()["expose"].toArray();
                if(enabled)list.append(f.key);
                else for(int i=list.size()-1;i>=0;--i)if(list[i]==f.key)list.removeAt(i);
                change("expose",list);
            });
            readers << [=](QJsonObject n){expose->setChecked(n["expose"].toArray().contains(f.key));};
            if(f.choices.isEmpty()) {
                auto *box=numbers.add(pair,advanced,f,"Component_"+f.key);
                connect(box,&QDoubleSpinBox::valueChanged,this,[=](double x){change(f.key,x);});
                readers << [=](QJsonObject n){box->setValue(n[f.key].toDouble());};
            } else {
                auto *box=combo(pair,f.choices,f.label);
                connect(box,&QComboBox::activated,this,[=](int j){change(f.key,j);});
                readers << [=](QJsonObject n){box->setCurrentIndex(n[f.key].toInt());};
            }
        }
        fields->addStretch();
        setWidget(root);
    }
    void load(const QJsonObject &r) {
        QScopedValueRollback<bool> guard(reading,true);
        draft=r;
        auto nodes=r["nodes"].toArray();
        QStringList names{"Model"};
        for(auto item:nodes)names << QString("#%1 %2").arg(names.size()).arg(item.toObject()["source"].toString());
        target->clear();
        target->addItems(names);
        index=qBound(0,index,int(nodes.size()));
        view.load(r,index);
    }
};
