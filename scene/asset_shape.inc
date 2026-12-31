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
    const bool repair=tool=="Repair Mesh";
    if(repair && uv->pending()) {
        message("Finish the UV preview first or use Repair Mesh in UV.");
        return;
    }
    if(repair && shape && shape->tool!=tool) {
        message("Apply or cancel the current preview before repairing.");
        return;
    }
    if ((!repair && state.pick.items.isEmpty()) || !state.isolation.isEmpty() || state.doc.clip.active()) {
        message(!repair && state.pick.items.isEmpty() ? "Select geometry first." : !state.isolation.isEmpty()
                ? "Show all faces before changing topology." : "Clear parts and poses before changing topology.");
        return;
    }
    if (tool == "Bevel" && state.pick.mode != Edges) {
        message("Choose Edges (2) and select one shared edge to bevel.");
        return;
    }
    if ((tool=="Extrude" || tool=="Inset") && (state.pick.mode >= Edges || !flatRegion(state.doc.mesh, state.pick.faces(state.doc.mesh)))) {
        message("Choose Quads (3) or Triangles (4) and select a flat region.");
        return;
    }
    resetNavigation();
    tools->button(0)->setChecked(true);
    const double original = shape ? shape->originalAmount : amount->value();
    shape = ShapePreview{tool, revision, state.pick, original, {}, {}, {}};
    if (repair) {
        diagnostics->setChecked(true);
        toolsPanel->open();
        if(auto *scroll=qobject_cast<QScrollArea *>(left->currentWidget()))scroll->verticalScrollBar()->setValue(0);
    }
    previewShape();
    if (repair && shape && !shape->error.isEmpty()) {
        const auto issue = shape->error;
        shape.reset();
        updateUi();
        message(issue);
        return;
    }
    updateUi();
}

void Workspace::previewShape() {
    if (!shapeTargetValid()) return;
    auto doc = state.doc;
    auto pick = shape->target;
    try {
        if (shape->tool=="Repair Mesh") {
            auto result=repairMesh(doc);
            shape->marks=doc.marks;
            shape->review=result.summary();
            pick={Triangles,result.flipped};
            for(int k:result.separated)pick.items.insert(k/3);
        } else modelTool(doc, pick, shape->tool, amount->value(), axis->currentIndex(), pack565(ink));
        if (shape->tool=="Bevel") {
            // Highlight the new chamfer rather than its two original faces.
            const int strip = state.doc.mesh.size();
            pick = {Triangles, {strip, strip+1}};
        }
        shape->mesh = std::move(doc.mesh);
        shape->result = std::move(pick);
        shape->error.clear();
    } catch (const QString &error) {
        if(shape->tool=="Repair Mesh" && !error.startsWith("No mesh repairs"))
            qWarning().noquote()<<"Repair Mesh blocked"<<currentKey<<state.doc.mesh.size()<<"triangles ·"<<error;
        shape->mesh.clear();
        shape->error = error;
    }
    syncShape();
}

void Workspace::syncMeshInfo() {
    if (mode()!=ModelMode || state.generating()) return;
    const bool preview=showingShape() && shape->error.isEmpty();
    const auto &m=preview ? shape->mesh : state.doc.mesh;
    const auto &pick=preview ? shape->result : state.pick;
    auto size=dimensions(m,pick);
    measurements->setText(QString("X %1 · Y %2 · Z %3").arg(size.x(),0,'g',5).arg(size.y(),0,'g',5).arg(size.z(),0,'g',5));
    auto doc=state.doc;
    doc.mesh=m;
    const auto cost=budget(doc,detailProfile);
    stats->setText((preview ? QString("Preview · %1 → ").arg(state.doc.mesh.size()) : QString()) +
        QString("%1 / 2048 triangles · %2 KiB · %3 selected").arg(m.size())
            .arg(cost["geometryBytes"].toInt()/1024.,0,'f',2).arg(pick.faces(m).size()));
    stats->setToolTip(QString("PicoCalc mesh estimate · %1 bytes native · %2 bytes packed. Excludes scene, cache and shadows. "
                              "Editor UVs %3 bytes · texture %4 bytes.")
        .arg(cost["geometryBytes"].toInt()).arg(cost["packedFaceBytes"].toInt())
        .arg(cost["uvBytes"].toInt()).arg(cost["textureBytes"].toInt()));
    diagnosticText->setVisible(diagnostics->isChecked());
    if (!diagnostics->isChecked()) return;
    report=inspectMesh(m);
    QSet<int> affected;
    for (int k : report.nonManifold) affected << k/3;
    auto text=QString("Red · %1 open edges, %2 faces at non-manifold edges\nOrange · %3 reversed\n"
                                    "Pink · %4 duplicate, %5 flat faces\nCyan · extra islands (%6 total)")
        .arg(report.boundary.size()).arg(affected.size()).arg(report.inverted.size())
        .arg(report.duplicates.size()).arg(report.degenerate.size()).arg(report.islands);
    if(!report.splitVertices.isEmpty())text+=QString("\n%1 disconnected vertices").arg(report.splitVertices.size());
    if(preview && !shape->review.isEmpty())text=shape->review+"\n"+text;
    diagnosticText->setText(text);
}

void Workspace::syncShape() {
    const bool active = mode() == ModelMode && shapeTargetValid();
    shapeBar->setVisible(active);
    for (auto *action : meshActions)
        if (action->isCheckable()) action->setChecked(active && action->text() == shape->tool);
    syncMeshInfo();
    if (!active) return;
    const bool visible = showingShape();
    const bool valid = shape->error.isEmpty();
    const bool solid=fixedPreview(shape->tool);
    shapeName->setText(shape->tool=="Decimate" ? "Keep %" : shape->tool);
    shapeAmount->setVisible(!solid);
    shapeAmount->setToolTip(shape->tool=="Decimate" ? "Percentage to keep (1–99)" : "Drag up or down or enter an exact amount");
    shapeAmount->setEnabled(visible);
    if (operation->currentText() == shape->tool) {
        QSignalBlocker block(shapeAmount);
        shapeAmount->setValue(amount->value());
    }
    applyShape->setText(visible ? "Apply" : "Resume");
    applyShape->setEnabled(!visible || valid);
    applyShape->setToolTip(visible ? "Keep the preview as one edit · Enter" : "Return to the shape preview");
    message(!visible ? "Preview paused. Resume it before changing the selection."
            : shape->tool=="Repair Mesh" ? (valid ? shape->review : shape->error)
            : !valid ? shape->error + (solid ? " Esc to reselect." : " Adjust Amount or Esc to reselect.")
            : solid ? "Review the result · Enter to apply · Esc to cancel"
            : "Drag up or down to adjust · Shift for fine movement · Release or Enter to apply · Esc to cancel");
    canvas->update();
}

void Workspace::finishShape(bool apply) {
    if (!shape) return;
    if (canvas->gesture == Canvas::Shape) canvas->stopGesture();
    if (apply && (!showingShape() || !shape->error.isEmpty())) {
        message("Check the original selection and preview amount before applying.");
        return;
    }
    if(apply && shape->tool=="Repair Mesh" && hasTarget && targetCurrent && !targetCurrent()) {
        message("Blocked · Original target changed. Cancel and reopen Repair Mesh.");
        return;
    }
    const auto tool = shape->tool;
    const auto previous = shape->originalAmount;
    if (apply) {
        // Commit exactly the geometry shown, without repeating a costly BSP.
        auto before=state;
        state.doc.mesh=std::move(shape->mesh);
        state.doc.marks=std::move(shape->marks);
        if(tool=="Repair Mesh")qInfo().noquote()<<"Repair Mesh applied"<<currentKey<<shape->review;
        state.pick=std::move(shape->result);
        state.uvPick.reset();
        shape.reset();
        record(std::move(before));
    } else {
        shape.reset();
        if (operation->currentText()==tool) amount->setValue(previous);
        updateUi();
    }
    canvas->setFocus();
}
