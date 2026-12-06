// ds4linux GUI — ProfileEditor implementation

#include "ds4linux/profile_editor.h"
#include "ds4linux/constants.h"
#include "ds4linux/gui_util.h"
#include "ds4linux/ipc_client.h"
#include "ds4linux/led_picker.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSlider>
#include <QTableWidget>
#include <QVBoxLayout>

namespace ds4linux::gui {

namespace {

// Display names for the remap table, in DS4Button order.
const char* const kButtonLabels[] = {
    "Cross", "Circle", "Square", "Triangle",
    "L1", "R1", "L2", "R2",
    "Share", "Options", "L3", "R3", "PS", "Touchpad click",
    "D-pad up", "D-pad down", "D-pad left", "D-pad right",
};
static_assert(std::size(kButtonLabels) == kDS4ButtonCount);

const QString kDefaultName = toQString(kDefaultProfile);

} // namespace

ProfileEditor::ProfileEditor(IpcClient* ipc, QWidget* parent)
    : QWidget(parent), ipc_(ipc)
{
    auto* root = new QHBoxLayout(this);

    // ── Left: profile list ───────────────────────────────────────────────────
    auto* left = new QVBoxLayout;
    list_ = new QListWidget(this);
    list_->setMinimumWidth(170);
    left->addWidget(list_);
    auto* newBtn  = new QPushButton("New", this);
    auto* copyBtn = new QPushButton("Duplicate", this);
    deleteBtn_    = new QPushButton("Delete", this);
    auto* listBtns = new QHBoxLayout;
    listBtns->addWidget(newBtn);
    listBtns->addWidget(copyBtn);
    listBtns->addWidget(deleteBtn_);
    left->addLayout(listBtns);
    root->addLayout(left);

    // ── Right: editor ────────────────────────────────────────────────────────
    editor_ = new QWidget(this);
    auto* form = new QVBoxLayout(editor_);
    title_ = new QLabel(editor_);
    title_->setStyleSheet("font-size: 16px; font-weight: bold;");
    form->addWidget(title_);

    auto* general = new QGroupBox("General", editor_);
    auto* gl = new QFormLayout(general);
    output_ = new QComboBox(general);
    for (auto m : {OutputMode::DS4, OutputMode::X360}) {
        output_->addItem(outputModeLabel(m), static_cast<int>(m));
    }
    output_->setToolTip("Which virtual controller games see");
    gl->addRow("Emulated controller", output_);
    lightbar_ = new LedPicker(general);
    gl->addRow("Lightbar", lightbar_);
    auto* rumbleRow = new QHBoxLayout;
    rumble_ = new QSlider(Qt::Horizontal, general);
    rumble_->setRange(0, 100);
    rumbleLbl_ = new QLabel(general);
    rumbleLbl_->setMinimumWidth(40);
    rumbleRow->addWidget(rumble_);
    rumbleRow->addWidget(rumbleLbl_);
    gl->addRow("Rumble strength", rumbleRow);
    form->addWidget(general);

    auto* dz = new QGroupBox("Deadzones", editor_);
    auto* dzl = new QGridLayout(dz);
    dzl->addWidget(new QLabel("<b>Type</b>"), 0, 1);
    dzl->addWidget(new QLabel("<b>Inner %</b>"), 0, 2);
    dzl->addWidget(new QLabel("<b>Outer %</b>"), 0, 3);
    leftStick_  = makeDeadzone(true);
    rightStick_ = makeDeadzone(true);
    l2_         = makeDeadzone(false);
    r2_         = makeDeadzone(false);
    const std::pair<const char*, DeadzoneControls*> rows[] = {
        {"Left stick", &leftStick_}, {"Right stick", &rightStick_},
        {"L2 trigger", &l2_}, {"R2 trigger", &r2_},
    };
    int r = 1;
    for (const auto& [label, c] : rows) {
        dzl->addWidget(new QLabel(label), r, 0);
        if (c->type) dzl->addWidget(c->type, r, 1);
        dzl->addWidget(c->inner, r, 2);
        dzl->addWidget(c->outer, r, 3);
        ++r;
    }
    dz->setToolTip("Input below Inner reads as zero; input above Outer reads as full.");
    form->addWidget(dz);

    auto* gyro = new QGroupBox("Gyro steering", editor_);
    auto* gyl = new QFormLayout(gyro);
    gyroEnabled_ = new QCheckBox("Tilt the controller to steer with the left stick", gyro);
    gyroEnabled_->setToolTip("Rolling the controller like a steering wheel moves the left "
                             "stick left / right, added to the thumbstick.");
    gyl->addRow(gyroEnabled_);
    auto angleSpin = [&](double min, double max, const QString& tip) {
        auto* s = new QDoubleSpinBox(gyro);
        s->setRange(min, max);
        s->setDecimals(0);
        s->setSuffix(" °");
        s->setToolTip(tip);
        connect(s, &QDoubleSpinBox::valueChanged, this, [this]() { setDirty(true); });
        return s;
    };
    gyroMaxAngle_ = angleSpin(10, 90, "Tilt that gives full stick deflection");
    gyroDeadzone_ = angleSpin(0, 30, "Tilt around level that still reads as centre");
    gyroInvert_   = new QCheckBox("Invert direction", gyro);
    gyl->addRow("Full lock at", gyroMaxAngle_);
    gyl->addRow("Deadzone", gyroDeadzone_);
    gyl->addRow(gyroInvert_);
    auto updateGyro = [this]() {
        const bool on = gyroEnabled_->isChecked();
        gyroMaxAngle_->setEnabled(on);
        gyroDeadzone_->setEnabled(on);
        gyroInvert_->setEnabled(on);
        setDirty(true);
    };
    connect(gyroEnabled_, &QCheckBox::toggled, this, updateGyro);
    connect(gyroInvert_,  &QCheckBox::toggled, this, [this]() { setDirty(true); });
    form->addWidget(gyro);

    auto* remapBox = new QGroupBox("Button remapping", editor_);
    auto* rl = new QVBoxLayout(remapBox);
    remap_ = new QTableWidget(static_cast<int>(kDS4ButtonCount), 2, remapBox);
    remap_->setHorizontalHeaderLabels({"Button", "Acts as"});
    remap_->verticalHeader()->hide();
    remap_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    remap_->setSelectionMode(QAbstractItemView::NoSelection);
    remap_->setMinimumHeight(260);
    for (std::size_t i = 0; i < kDS4ButtonCount; ++i) {
        auto* name = new QTableWidgetItem(kButtonLabels[i]);
        name->setFlags(Qt::ItemIsEnabled);
        remap_->setItem(static_cast<int>(i), 0, name);
        auto* target = new QComboBox;
        for (std::size_t t = 0; t < kDS4ButtonCount; ++t) {
            target->addItem(t == i ? QString("%1 (default)").arg(kButtonLabels[t])
                                   : QString(kButtonLabels[t]), static_cast<int>(t));
        }
        target->addItem("Disabled", static_cast<int>(DS4Button::None));
        target->setCurrentIndex(static_cast<int>(i));
        connect(target, &QComboBox::currentIndexChanged, this, [this]() { setDirty(true); });
        remap_->setCellWidget(static_cast<int>(i), 1, target);
    }
    rl->addWidget(remap_);
    auto* resetRemap = new QPushButton("Reset all buttons", remapBox);
    connect(resetRemap, &QPushButton::clicked, this, [this]() {
        for (int i = 0; i < remap_->rowCount(); ++i) {
            qobject_cast<QComboBox*>(remap_->cellWidget(i, 1))->setCurrentIndex(i);
        }
    });
    rl->addWidget(resetRemap, 0, Qt::AlignLeft);
    form->addWidget(remapBox);

    auto* actions = new QHBoxLayout;
    revertBtn_ = new QPushButton("Revert", editor_);
    saveBtn_   = new QPushButton("Save", editor_);
    saveBtn_->setDefault(true);
    actions->addStretch();
    actions->addWidget(revertBtn_);
    actions->addWidget(saveBtn_);
    form->addLayout(actions);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setWidget(editor_);
    root->addWidget(scroll, 1);

    // ── Signals ──────────────────────────────────────────────────────────────
    connect(list_, &QListWidget::currentTextChanged, this, [this](const QString& name) {
        if (name.isEmpty() || name == current_) return;
        if (!confirmDiscard()) {
            QSignalBlocker block(list_);
            const auto items = list_->findItems(current_, Qt::MatchExactly);
            if (!items.isEmpty()) list_->setCurrentItem(items.first());
            return;
        }
        loadProfile(name);
    });
    connect(newBtn,  &QPushButton::clicked, this, [this]() { createProfile(false); });
    connect(copyBtn, &QPushButton::clicked, this, [this]() { createProfile(true); });
    connect(deleteBtn_, &QPushButton::clicked, this, &ProfileEditor::deleteProfile);
    connect(saveBtn_,   &QPushButton::clicked, this, &ProfileEditor::save);
    connect(revertBtn_, &QPushButton::clicked, this, [this]() { loadProfile(current_); });
    connect(output_, &QComboBox::currentIndexChanged, this, [this]() { setDirty(true); });
    connect(lightbar_, &LedPicker::colorChanged, this, [this]() { setDirty(true); });
    connect(rumble_, &QSlider::valueChanged, this, [this](int v) {
        rumbleLbl_->setText(QString("%1%").arg(v));
        setDirty(true);
    });

    editor_->setEnabled(false);
    setDirty(false);
}

ProfileEditor::DeadzoneControls ProfileEditor::makeDeadzone(bool stick) {
    DeadzoneControls c;
    if (stick) {
        c.type = new QComboBox(this);
        c.type->addItem("None", static_cast<int>(DeadzoneType::None));
        c.type->addItem("Circular", static_cast<int>(DeadzoneType::Circular));
        c.type->addItem("Square", static_cast<int>(DeadzoneType::Square));
        connect(c.type, &QComboBox::currentIndexChanged, this, [this]() { setDirty(true); });
    }
    auto spin = [&](double min, double max) {
        auto* s = new QDoubleSpinBox(this);
        s->setRange(min, max);
        s->setDecimals(0);
        s->setSuffix(" %");
        connect(s, &QDoubleSpinBox::valueChanged, this, [this]() { setDirty(true); });
        return s;
    };
    c.inner = spin(0, 95);
    c.outer = spin(5, 100);
    return c;
}

void ProfileEditor::setDeadzone(const DeadzoneControls& c, const DeadzoneParams& dz) const {
    if (c.type) c.type->setCurrentIndex(c.type->findData(static_cast<int>(dz.type)));
    c.inner->setValue(dz.inner * 100.0);
    c.outer->setValue(dz.outer * 100.0);
}

DeadzoneParams ProfileEditor::getDeadzone(const DeadzoneControls& c) const {
    // Validated / fixed up by the daemon.  Triggers have no type control.
    DeadzoneParams dz = trigger_deadzone(c.inner->value() / 100.0, c.outer->value() / 100.0);
    if (c.type) dz.type = static_cast<DeadzoneType>(c.type->currentData().toInt());
    return dz;
}

void ProfileEditor::refreshProfileList() {
    ipc_->request("ListProfiles", {}, [this](const QJsonObject& r) {
        if (r.value("type").toString() != "ProfileList") return;
        QStringList names;
        for (const auto& v : r.value("profiles").toArray()) names << v.toString();
        names_ = names;
        emit profilesChanged(names);

        QSignalBlocker block(list_);
        list_->clear();
        list_->addItems(names);
        QString select = names.contains(current_) ? current_ : names.value(0);
        const auto items = list_->findItems(select, Qt::MatchExactly);
        if (!items.isEmpty()) list_->setCurrentItem(items.first());
        if (select != current_ || !dirty_) loadProfile(select);
    });
}

void ProfileEditor::loadProfile(const QString& name) {
    if (name.isEmpty()) return;
    ipc_->request("LoadProfile", {{"name", name}}, [this](const QJsonObject& r) {
        if (showIpcError(this, r)) return;
        showProfile(profileFromJson(r.value("profile").toObject()));
    });
}

void ProfileEditor::showProfile(const Profile& p) {
    loading_ = true;
    current_ = QString::fromStdString(p.name);
    title_->setText(current_);
    output_->setCurrentIndex(output_->findData(static_cast<int>(p.output_mode)));
    lightbar_->setColor(toQColor(p.lightbar_color));
    rumble_->setValue(qRound(p.rumble_strength * 100.0));
    rumbleLbl_->setText(QString("%1%").arg(rumble_->value()));
    setDeadzone(leftStick_,  p.left_stick_dz);
    setDeadzone(rightStick_, p.right_stick_dz);
    setDeadzone(l2_, p.left_trigger_dz);
    setDeadzone(r2_, p.right_trigger_dz);
    gyroMaxAngle_->setValue(p.gyro_steering.max_angle);
    gyroDeadzone_->setValue(p.gyro_steering.deadzone);
    gyroInvert_->setChecked(p.gyro_steering.invert);
    gyroEnabled_->setChecked(p.gyro_steering.enabled);
    for (QWidget* w : std::initializer_list<QWidget*>{gyroMaxAngle_, gyroDeadzone_, gyroInvert_}) {
        w->setEnabled(p.gyro_steering.enabled);
    }

    for (int i = 0; i < remap_->rowCount(); ++i) {
        auto* combo = qobject_cast<QComboBox*>(remap_->cellWidget(i, 1));
        const auto it = p.button_map.find(static_cast<DS4Button>(i));
        const int idx = it == p.button_map.end() ? i : combo->findData(static_cast<int>(it->second));
        combo->setCurrentIndex(idx >= 0 ? idx : i);
    }

    deleteBtn_->setEnabled(current_ != kDefaultName);
    editor_->setEnabled(true);
    loading_ = false;
    setDirty(false);
}

Profile ProfileEditor::collect() const {
    Profile p;
    p.name        = current_.toStdString();
    p.output_mode = static_cast<OutputMode>(output_->currentData().toInt());
    p.lightbar_color = toLightbar(lightbar_->currentColor());
    p.rumble_strength  = rumble_->value() / 100.0;
    p.left_stick_dz    = getDeadzone(leftStick_);
    p.right_stick_dz   = getDeadzone(rightStick_);
    p.left_trigger_dz  = getDeadzone(l2_);
    p.right_trigger_dz = getDeadzone(r2_);
    p.gyro_steering.enabled   = gyroEnabled_->isChecked();
    p.gyro_steering.max_angle = gyroMaxAngle_->value();
    p.gyro_steering.deadzone  = gyroDeadzone_->value();
    p.gyro_steering.invert    = gyroInvert_->isChecked();
    for (int i = 0; i < remap_->rowCount(); ++i) {
        auto* combo = qobject_cast<QComboBox*>(remap_->cellWidget(i, 1));
        if (combo->currentIndex() != i) {
            p.button_map[static_cast<DS4Button>(i)] =
                static_cast<DS4Button>(combo->currentData().toInt());
        }
    }
    return p;
}

void ProfileEditor::saveProfile(const Profile& p, const std::function<void()>& onSaved) {
    ipc_->request("SaveProfile", {{"profile", profileToJson(p)}}, [this, onSaved](const QJsonObject& r) {
        if (showIpcError(this, r)) return;
        onSaved();
    });
}

void ProfileEditor::save() {
    if (current_.isEmpty()) return;
    saveProfile(collect(), [this]() { setDirty(false); });
}

bool ProfileEditor::confirmDiscard(const QString& note) {
    if (!dirty_) return true;
    QString text = QString("Discard unsaved changes to \"%1\"?").arg(current_);
    if (!note.isEmpty()) text += "\n" + note;
    return QMessageBox::question(this, "DS4Linux", text) == QMessageBox::Yes;
}

void ProfileEditor::createProfile(bool copyCurrent) {
    // The new profile replaces the one being edited in the editor
    if (!confirmDiscard(copyCurrent ? "The copy will include them." : QString())) return;
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, copyCurrent ? "Duplicate profile" : "New profile", "Profile name:",
        QLineEdit::Normal, copyCurrent ? current_ + " copy" : QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    if (!is_valid_profile_name(name.toStdString())) {
        QMessageBox::warning(this, "DS4Linux",
                             "Use up to 64 letters, digits, spaces, '_', '.' or '-'.");
        return;
    }
    if (names_.contains(name)) {
        QMessageBox::warning(this, "DS4Linux", QString("\"%1\" already exists.").arg(name));
        return;
    }

    auto saveAs = [this, name](Profile p) {
        p.name = name.toStdString();
        saveProfile(p, [this, name]() {
            current_ = name;
            dirty_ = false;
            refreshProfileList();
        });
    };
    if (copyCurrent && !current_.isEmpty()) {
        saveAs(collect());
    } else {
        ipc_->request("LoadProfile", {{"name", kDefaultName}}, [this, saveAs](const QJsonObject& r) {
            if (showIpcError(this, r)) return;
            saveAs(profileFromJson(r.value("profile").toObject()));
        });
    }
}

void ProfileEditor::deleteProfile() {
    if (current_.isEmpty() || current_ == kDefaultName) return;
    if (QMessageBox::question(this, "DS4Linux",
                              QString("Delete profile \"%1\"? Controllers using it switch to Default.")
                                  .arg(current_)) != QMessageBox::Yes) {
        return;
    }
    ipc_->request("DeleteProfile", {{"name", current_}}, [this](const QJsonObject& r) {
        if (showIpcError(this, r)) return;
        current_.clear();
        dirty_ = false;
        refreshProfileList();
    });
}

void ProfileEditor::setDirty(bool dirty) {
    if (loading_) return;
    dirty_ = dirty;
    saveBtn_->setEnabled(dirty);
    revertBtn_->setEnabled(dirty);
    title_->setText(current_ + (dirty ? "  •  unsaved changes" : ""));
}

} // namespace ds4linux::gui
