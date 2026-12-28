// Shared by the catalog, Inspector and the generator's component properties.
QCheckBox *advancedNumbers(QBoxLayout *layout,const QString &section) {
    auto *toggle=check(layout,"Advanced");
    toggle->setObjectName(section+"Advanced");
    toggle->setAccessibleName("Advanced "+section+" controls");
    toggle->setToolTip("Show exact number entry alongside the sliders");
    return toggle;
}

class GeneratorSlider final : public QSlider {
    int dragRevision=-1;
    int grab=0, startX=0, startValue=0;
    bool fine=false;

    QRect handle() const {
        QStyleOptionSlider option;
        initStyleOption(&option);
        return style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderHandle,this);
    }
    void positionAt(int x) {
        if(fine) {
            setSliderPosition(startValue+(isRightToLeft()?startX-x:x-startX));
            return;
        }
        setSliderPosition(QStyle::sliderValueFromPosition(minimum(),maximum(),x-grab,
                          qMax(1,width()-handle().width()),isRightToLeft()));
    }
    // Click anywhere on the track, then fine-tune with the arrow keys.
    void mousePressEvent(QMouseEvent *e) override {
        if(e->button()!=Qt::LeftButton) return e->ignore();
        fine=e->modifiers().testFlag(Qt::ShiftModifier) && maximum()-minimum()>width();
        startX=e->pos().x();
        startValue=value();
        auto knob=handle();
        grab=knob.contains(e->pos()) ? e->pos().x()-knob.x() : knob.width()/2;
        setSliderDown(true);
        if(!fine && !knob.contains(e->pos())) positionAt(e->pos().x());
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if(isSliderDown()) positionAt(e->pos().x());
    }
    void mouseReleaseEvent(QMouseEvent *e) override {
        if(e->button()==Qt::LeftButton) setSliderDown(false);
    }
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }

  public:
    GeneratorSlider():QSlider(Qt::Horizontal) {
        setFocusPolicy(Qt::StrongFocus);
        setMinimumWidth(44);
        setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        setMinimumHeight(24);
        setStyleSheet("QSlider::groove:horizontal{height:4px;background:palette(mid);border-radius:2px;}"
                      "QSlider::sub-page:horizontal{background:palette(highlight);border-radius:2px;}"
                      "QSlider::handle:horizontal{background:palette(button-text);border:1px solid palette(base);"
                      "width:12px;margin:-5px 0;border-radius:7px;}"
                      "QSlider::handle:horizontal:hover,QSlider::handle:horizontal:focus{"
                      "background:palette(highlight);border-color:palette(button-text);}");
        connect(this,&QSlider::sliderPressed,this,[this]{dragRevision=-1;});
    }
    void edit(QDoubleSpinBox *box,double value,int &revision,bool &continuing) {
        // Only edits emitted by this gesture may share a history entry.
        const int before=revision;
        QScopedValueRollback<bool> guard(continuing,isSliderDown() && dragRevision==before);
        box->setValue(value);
        if(isSliderDown() && revision!=before) dragRevision=revision;
    }
};

struct GeneratorControls {
    int &revision;
    bool &continuing;

    QDoubleSpinBox *add(QHBoxLayout *line,QCheckBox *advanced,const Parameter &p,QString id) const {
        auto *box=numberBox(p.label,p.initial,p.minimum,p.maximum,p.decimals);
        box->setObjectName(id);
        box->setToolTip("Enter exact "+p.label+" and press Enter");
        box->setFixedWidth(qMax(80,box->sizeHint().width()));
        box->setSingleStep(1.0/p.ticksPerUnit());
        auto *slider=new GeneratorSlider;
        slider->setObjectName(id+"Slider");
        slider->setAccessibleName(p.label);
        const int scale=p.ticksPerUnit();
        slider->setRange(qRound(p.minimum*scale),qRound(p.maximum*scale));
        slider->setPageStep(qMax(1,(slider->maximum()-slider->minimum())/10));
        auto *value=new QLabel;
        value->setObjectName(id+"Value");
        value->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
        auto format=[=](double n){return box->locale().toString(n,'f',p.decimals);};
        const auto font=value->fontMetrics();
        value->setFixedWidth(qMax(36,qMax(font.horizontalAdvance(format(p.minimum)),
                                            font.horizontalAdvance(format(p.maximum)))+3));
        line->addWidget(slider,1);
        line->addWidget(value);
        line->addWidget(box);
        auto show=[=](bool exact){box->setVisible(exact);value->setVisible(!exact);};
        QObject::connect(advanced,&QCheckBox::toggled,box,show);
        show(advanced->isChecked());
        auto sync=[=] {
            QSignalBlocker block(slider);
            slider->setValue(qRound(box->value()*scale));
            value->setText(format(box->value()));
            slider->setToolTip(p.label+" · "+value->text()+"\nDrag or use arrow keys. Shift-drag for fine changes on wide ranges.\nChoose Advanced for exact entry.");
        };
        QObject::connect(box,&QDoubleSpinBox::valueChanged,slider,sync);
        QObject::connect(slider,&QSlider::valueChanged,box,[=,history=*this](int n){
            slider->edit(box,double(n)/scale,history.revision,history.continuing);
            sync(); // Bounds or validation may have clamped the proposed value.
        });
        sync();
        return box;
    }
};
