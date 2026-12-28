// Model tools preview a copy. Only a successful Apply enters document history.
void Workspace::shapeControls(QAction *generate) {
    auto *overlay = static_cast<QGridLayout *>(canvas->layout());
    auto strip = [&](QWidget *&bar, Qt::Alignment alignment) {
        auto *frame = new QFrame(canvas);
        frame->setProperty("canvasPanel", true);
        bar = frame;
        auto *layout = new QHBoxLayout(frame);
        layout->setContentsMargins(6, 4, 6, 4);
        layout->setSpacing(5);
        overlay->addWidget(frame, 1, 0, alignment);
        frame->hide();
        return layout;
    };
    auto *start = strip(emptyBar, Qt::AlignCenter);
    auto *add = button(start, {}, [this] { addPrimitive->click(); canvas->setFocus(); });
    add->setIcon(viewportIcon(ViewportIcon::AddAsset));
    auto labelAdd = [this,add] {
        add->setText("Add " + primitiveType->currentText());
        add->setAccessibleName(add->text());
    };
    labelAdd();
    connect(primitiveType, &QComboBox::currentTextChanged, this, labelAdd);
    auto *catalog = button(start, generate->text(), [generate] { generate->trigger(); });
    catalog->setIcon(generate->icon());
    catalog->setToolTip("Browse models and saved presets in Generators");

    auto *row = strip(shapeBar, Qt::AlignHCenter | Qt::AlignTop);
    shapeBar->setObjectName("ShapePreview");
    shapeName = new QLabel;
    row->addWidget(shapeName);
    shapeAmount = numberBox("Preview amount", .1, -10000, 10000, amount->decimals());
    shapeAmount->setObjectName("ShapeAmount");
    shapeAmount->setSingleStep(.01);
    shapeAmount->setToolTip("Drag up or down on the model, or enter an exact amount");
    row->addWidget(shapeAmount);
    applyShape = button(row, "Apply", [this] {
        if (!showingShape()) {
            if (!shapeTargetValid()) return;
            operation->setCurrentText(shape->tool);
            tools->button(0)->click();
            canvas->setFocus();
        } else finishShape(true);
    });
    applyShape->setObjectName("ApplyShape");
    auto *cancel = button(row, "Cancel", [this] { finishShape(false); });
    cancel->setObjectName("CancelShape");
    cancel->setToolTip("Discard this preview · Esc");
    connect(shapeAmount, &QDoubleSpinBox::valueChanged, amount, &QDoubleSpinBox::setValue);
    connect(amount, &QDoubleSpinBox::valueChanged, this, [this] {
        if (shape && shape->tool == operation->currentText()) previewShape();
    });
    connect(tools, &QButtonGroup::idClicked, this, [this] {
        if (shape) syncShape();
    });
}

void Workspace::focusGenerators() {
    toolsPanel->open();
    auto *filter = findChild<QLineEdit *>("GeneratorSearch");
    filter->setFocus();
    filter->selectAll();
}

bool Workspace::shapeTargetValid() const {
    return shape && shape->revision == revision && state.isolation.isEmpty() &&
           shape->target.mode == state.pick.mode && shape->target.items == state.pick.items;
}

bool Workspace::showingShape() const {
    return mode() == ModelMode && shapeTargetValid() && tools->checkedId() <= 0 &&
           operation->currentText() == shape->tool;
}

void Workspace::beginShape(const QString &tool) {
    if (state.generating()) {
        message("Choose Bake to Mesh before editing individual faces.");
        return;
    }
    if (state.pick.items.isEmpty() || !state.isolation.isEmpty() || state.doc.clip.active()) {
        message(state.pick.items.isEmpty() ? "Select geometry first." : !state.isolation.isEmpty()
                ? "Show all faces before changing topology." : "Clear parts and poses before changing topology.");
        return;
    }
    if (tool == "Bevel" && state.pick.mode != Edges) {
        message("Choose Edges (2) and select one shared edge to bevel.");
        return;
    }
    if (tool != "Bevel" && (state.pick.mode >= Edges || !flatRegion(state.doc.mesh, state.pick.faces(state.doc.mesh)))) {
        message("Choose Quads (3) or Triangles (4) and select a flat region.");
        return;
    }
    resetNavigation();
    tools->button(0)->setChecked(true);
    const double original = shape ? shape->originalAmount : amount->value();
    shape = ShapePreview{tool, revision, state.pick, original, {}, {}, {}};
    previewShape();
    updateUi();
}

void Workspace::previewShape() {
    if (!shapeTargetValid()) return;
    auto doc = state.doc;
    auto pick = shape->target;
    try {
        modelTool(doc, pick, shape->tool, amount->value(), axis->currentIndex(), pack565(ink));
        if (shape->tool=="Bevel") {
            // Highlight the new chamfer rather than its two original faces.
            const int strip = state.doc.mesh.size();
            pick = {Triangles, {strip, strip+1}};
        }
        shape->mesh = std::move(doc.mesh);
        shape->result = std::move(pick);
        shape->error.clear();
    } catch (const QString &error) {
        shape->mesh.clear();
        shape->error = error;
    }
    syncShape();
}

void Workspace::syncShape() {
    const bool active = mode() == ModelMode && shapeTargetValid();
    shapeBar->setVisible(active);
    for (auto *action : meshActions)
        if (action->isCheckable()) action->setChecked(active && action->text() == shape->tool);
    if (!active) return;
    const bool visible = showingShape();
    const bool valid = shape->error.isEmpty();
    shapeName->setText(shape->tool);
    shapeAmount->setEnabled(visible);
    if (operation->currentText() == shape->tool) {
        QSignalBlocker block(shapeAmount);
        shapeAmount->setValue(amount->value());
    }
    applyShape->setText(visible ? "Apply" : "Resume");
    applyShape->setEnabled(!visible || valid);
    applyShape->setToolTip(visible ? "Keep the preview as one edit · Enter" : "Return to the shape preview");
    message(!visible ? "Preview paused. Resume it before changing the selection."
            : !valid ? shape->error + " Adjust Amount or Esc to reselect."
            : "Drag up or down to adjust · Shift for fine movement · Release or Enter to apply · Esc to cancel");
    if (visible && valid)
        stats->setText(QString("Preview · %1 → %2 triangles").arg(state.doc.mesh.size()).arg(shape->mesh.size()));
    else stats->setText(QString("%1 / 2048 triangles").arg(state.doc.mesh.size()));
    canvas->update();
}

void Workspace::finishShape(bool apply) {
    if (!shape) return;
    if (canvas->gesture == Canvas::Shape) canvas->stopGesture();
    if (apply && (!showingShape() || !shape->error.isEmpty())) {
        message("Check the original selection and preview amount before applying.");
        return;
    }
    const auto tool = shape->tool;
    const auto previous = shape->originalAmount;
    shape.reset();
    if (apply) useTool(tool);
    else {
        if (operation->currentText()==tool) amount->setValue(previous);
        updateUi();
    }
    canvas->setFocus();
}
