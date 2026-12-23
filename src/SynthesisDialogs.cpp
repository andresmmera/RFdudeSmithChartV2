#include "SynthesisDialogs.h"
#include "FrequencySpinBox.h"

#include "Editors.h"
#include "SmithChartWidget.h"
#include "Synthesis.h"
#include "Touchstone.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QList>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace {
QDoubleSpinBox* field(QFormLayout* form, const QString& label, const QString& name,
                      double value, int decimals, double minimum = 1e-9, double maximum = 1e12)
{
    auto* spin = new QDoubleSpinBox;
    spin->setObjectName(name);
    spin->setDecimals(decimals);
    spin->setRange(minimum, maximum);
    spin->setValue(value);
    spin->setKeyboardTracking(false);
    form->addRow(label, spin);
    return spin;
}

/// A group box holding one impedance on a single line: R [..] + jX [..] ohm.
struct ImpedanceBox {
    QGroupBox* box;
    QDoubleSpinBox* resistance;
    QDoubleSpinBox* reactance;
};

ImpedanceBox impedanceBox(const QString& title, const QString& resistanceName,
                          const QString& reactanceName, double resistance, double reactance,
                          double minimumResistance, int decimals)
{
    const auto spin = [decimals](const QString& name, const QString& tip, double value, double minimum) {
        auto* result = new QDoubleSpinBox;
        result->setObjectName(name);
        result->setToolTip(tip);
        result->setDecimals(decimals);
        result->setRange(minimum, 1e12);
        result->setValue(value);
        result->setKeyboardTracking(false);
        return result;
    };
    auto* box = new QGroupBox(title);
    auto* row = new QHBoxLayout(box);
    auto* r = spin(resistanceName, "Resistance (Ω)", resistance, minimumResistance);
    auto* x = spin(reactanceName, "Reactance (Ω)", reactance, -1e12);
    row->addWidget(new QLabel("R"));
    row->addWidget(r, 1);
    row->addWidget(new QLabel("+ jX"));
    row->addWidget(x, 1);
    row->addWidget(new QLabel("Ω"));
    return {box, r, x};
}

QComboBox* choices(QFormLayout* form, const QString& label, const QString& name,
                   const QStringList& values)
{
    auto* box = new QComboBox;
    box->setObjectName(name);
    box->addItems(values);
    form->addRow(label, box);
    return box;
}

/// Read-only preview with a chosen preferred height (the default of a text area is 192 pixels,
/// whatever its minimum). It still grows when the dialog is enlarged.
class PreviewEdit : public QPlainTextEdit
{
public:
    explicit PreviewEdit(int height) : height_(height) {}
    QSize sizeHint() const override { return {560, height_}; }

private:
    int height_;
};

/// Extra preview text from a wizard's decorate hook.
struct Decoration
{
    QString text;
    /// Replaces the list of components and the endpoint (for wizards that do not produce a network yet).
    bool replacesNetworkSummary = false;
};

/// @param decorate Optional: adjusts the new document further (for example adds limits) and returns
/// text for the preview. It may throw to reject the current settings.
/// @param replacementNote Show the line that explains that applying replaces the current network.
/// @param previewHeight Minimum height in pixels of the preview area.
std::optional<rf::Document> runWizard(QDialog& dialog, QVBoxLayout* layout,
                                      const rf::Document& original,
                                      const std::function<rf::Document()>& generate,
                                      const std::function<Decoration(rf::Document&)>& decorate = {},
                                      bool replacementNote = true, int previewHeight = 220)
{
    if (replacementNote) {
        auto* warning = new QLabel("Applying replaces the current network and its start/goal impedances. "
                                   "Cancel leaves it unchanged. Replacement can be undone.");
        warning->setWordWrap(true);
        layout->addWidget(warning);
    }
    auto* preview = new PreviewEdit(previewHeight);
    preview->setObjectName("synthesisPreview");
    preview->setReadOnly(true);
    preview->setMinimumSize(560, previewHeight);
    layout->addWidget(preview);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("Replace network");
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    layout->addWidget(buttons);
    std::optional<rf::Document> result;
    const auto update = [&] {
        try {
            auto generated = generate();
            // Synthesis owns the circuit/specification fields, not unrelated
            // preferences such as tuning step, frequency presets, or polar view.
            // Work on a copy: preview and Cancel must never mutate the document.
            auto next = original;
            next.components = std::move(generated.components);
            next.startOhms = generated.startOhms;
            next.measuredLoad.reset();
            next.goalOhms = generated.goalOhms;
            next.frequencyMHz = generated.frequencyMHz;
            next.referenceOhms = generated.referenceOhms;
            next.title = std::move(generated.title);
            next.selected = generated.selected;
            next.vswrCircle = generated.vswrCircle;
            next.qCurves = original.qCurves || generated.qCurves;
            const Decoration extra = decorate ? decorate(next) : Decoration{};
            const auto evaluation = rf::evaluate(next);
            QString text = QString::fromStdString(next.title)
                           + QString("\nFrequency: %1 MHz; Z0: %2 Ω\nStart: %3\nGoal: %4\n\n")
                                 .arg(next.frequencyMHz, 0, 'g', 9).arg(next.referenceOhms, 0, 'g', 9)
                                 .arg(impedanceText(rf::Impedance::fromOhms(next.startOhms)),
                                      impedanceText(rf::Impedance::fromOhms(next.goalOhms)));
            if (!extra.replacesNetworkSummary) {
                if (next.components.empty()) text += "No matching elements required.\n";
                for (std::size_t i = 0; i < next.components.size(); ++i) {
                    const auto& c = next.components[i];
                    text += QString("%1. %2: %3\n").arg(i + 1)
                                .arg(QString::fromStdString(rf::connectionName(c.connection)), componentDescription(c));
                }
                text += "\nEndpoint: " + impedanceText(evaluation.nodes.back());
            }
            if (!extra.text.isEmpty()) text += (extra.replacesNetworkSummary ? "" : "\n\n") + extra.text;
            preview->setPlainText(text);
            result = std::move(next);
            buttons->button(QDialogButtonBox::Ok)->setEnabled(true);
        } catch (const std::exception& e) {
            // Invalidate any previous successful preview so invalid controls
            // cannot accidentally apply a stale circuit.
            result.reset();
            preview->setPlainText(QString("Cannot synthesize: %1").arg(e.what()));
            buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
        }
    };
    for (auto* spin : dialog.findChildren<QDoubleSpinBox*>())
        QObject::connect(spin, &QDoubleSpinBox::valueChanged, &dialog, update);
    for (auto* spin : dialog.findChildren<QSpinBox*>())
        QObject::connect(spin, &QSpinBox::valueChanged, &dialog, update);
    for (auto* box : dialog.findChildren<QComboBox*>())
        QObject::connect(box, &QComboBox::currentIndexChanged, &dialog, update);
    for (auto* check : dialog.findChildren<QCheckBox*>())
        QObject::connect(check, &QCheckBox::toggled, &dialog, update);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        // Re-read values after the focused spin box has committed its edit.
        // MainWindow applies this returned document as a single undo operation.
        update();
        if (result) dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    return result;
}
}

std::optional<MatchOutcome> matchWizard(QWidget* parent, const rf::Document& document)
{
    QDialog dialog(parent);
    dialog.setObjectName("matchWizard");
    dialog.setWindowTitle("Simple MatchMe wizard");
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* type = choices(form, "Topology", "matchType",
                         {"Lumped low-pass", "Lumped high-pass", "Quarter-wave transformer",
                          "Single stub", "Double stub", "Pi network", "Tee network",
                          "Tapped resonator", "Double-tapped resonator"});
    auto* typeLabel = form->labelForField(type);
    auto* broadband = new QCheckBox("Broadband matching");
    broadband->setObjectName("matchBroadband");
    broadband->setToolTip("Match over a band instead of at one frequency: choose which topologies to inspect; "
                          "each is designed at the centre of the band and optimized to meet an S11 limit over "
                          "the band, and you pick the one that replaces the network.");
    form->addRow(broadband);
    auto* frequency = addFrequencyRow(form, "Design frequency", "matchFrequency", document.frequencyMHz);
    auto* frequencyLabel = form->labelForField(frequency->parentWidget());
    auto* bandBox = new QGroupBox("Design Band");
    bandBox->setObjectName("matchBand");
    auto* bandForm = new QFormLayout(bandBox);
    auto* bandStart = addFrequencyRow(bandForm, "Start Freq.", "matchBandStart", document.frequencyMHz * 0.8);
    auto* bandStop = addFrequencyRow(bandForm, "End Freq.", "matchBandStop", document.frequencyMHz * 1.2);
    auto* targetS11 = field(bandForm, "Target S11 (dB)", "matchTargetS11", -15,
                            std::max(document.decimalPlaces, 1), -100, -0.1);
    targetS11->setToolTip("S11 must stay at or below this level over the whole band.");
    bandBox->setVisible(false);
    layout->addWidget(bandBox);
    const auto updateBroadband = [&dialog, broadband, frequency, frequencyLabel, bandBox] {
        const bool on = broadband->isChecked();
        frequency->parentWidget()->setVisible(!on);
        if (frequencyLabel) frequencyLabel->setVisible(!on);
        bandBox->setVisible(on);
        if (auto* buttons = dialog.findChild<QDialogButtonBox*>())
            buttons->button(QDialogButtonBox::Ok)->setText(on ? "Inspect topologies" : "Replace network");
    };
    QObject::connect(broadband, &QCheckBox::toggled, broadband, updateBroadband);
    // Start and goal impedances sit side by side, each with R + jX on one line.
    auto* terminations = new QHBoxLayout;
    layout->addLayout(terminations);
    const auto start = impedanceBox("Starting impedance", "matchStartR", "matchStartX",
                                    document.startOhms.real(), document.startOhms.imag(), 0,
                                    document.decimalPlaces);
    const auto goal = impedanceBox("Goal impedance", "matchGoalR", "matchGoalX",
                                   document.goalOhms.real(), document.goalOhms.imag(), 1e-9,
                                   document.decimalPlaces);
    terminations->addWidget(start.box);
    terminations->addWidget(goal.box);
    auto* startR = start.resistance;
    auto* startX = start.reactance;
    auto* goalR = goal.resistance;
    auto* goalX = goal.reactance;
    // An imported one-port (S1P) load replaces the starting impedance fields. At one frequency they
    // show the impedance the file gives at the design frequency; over a band only the file's name.
    const auto& load = document.measuredLoad;
    if (load) {
        const QString name = QString::fromStdString(load->name);
        start.box->setTitle("Starting impedance (S1P: " + name + ")");
        for (auto* spin : {startR, startX}) {
            spin->setRange(-1e12, 1e12);
            spin->setReadOnly(true);
            spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
            spin->setToolTip("Impedance of the imported S1P load at the design frequency");
        }
        auto* loadName = new QLabel("Imported load: " + name);
        loadName->setObjectName("matchLoadName");
        loadName->setToolTip(measuredDescription(*load));
        loadName->setWordWrap(true);
        loadName->setVisible(false);
        const QList<QWidget*> startFields = start.box->findChildren<QWidget*>(Qt::FindDirectChildrenOnly);
        start.box->layout()->addWidget(loadName);
        const auto showLoad = [=, box = start.box] {
            const bool wide = broadband->isChecked();
            for (auto* widget : startFields) widget->setVisible(!wide);
            loadName->setVisible(wide);
            box->setTitle(wide ? QString("Starting impedance") : "Starting impedance (S1P: " + name + ")");
        };
        QObject::connect(broadband, &QCheckBox::toggled, broadband, showLoad);
    }
    // Topology-specific options; the whole box is hidden when the topology has none.
    auto* settingsBox = new QGroupBox("Settings");
    auto* settings = new QFormLayout(settingsBox);
    layout->addWidget(settingsBox);
    auto* sections = new QSpinBox;
    sections->setObjectName("matchSections");
    sections->setRange(1, 10);
    sections->setValue(1);
    settings->addRow("Sections (1-10)", sections);
    auto* stub = choices(settings, "Stub termination", "matchStub", {"Open", "Shorted"});
    auto* reactance = choices(settings, "Start reactance matching", "matchReactance",
                              {"Lumped L/C", "Lambda/8 line"});
    auto* weighting = choices(settings, "Section weighting", "matchWeighting",
                              {"Equal ratio", "Binomial (maximally flat)", "Chebyshev (equiripple)"});
    auto* ripple = field(settings, "Max reflection coefficient", "matchRipple", 0.05,
                         std::max(document.decimalPlaces, 3), 0.001, 1);
    auto* halfBands = choices(settings, "Network type (goal side first)", "matchHalves",
                              {"LP-LP", "LP-HP", "HP-LP", "HP-HP"});
    auto* tap = choices(settings, "Tapped element", "matchTap",
                        {"Capacitor (tapped-C)", "Inductor (tapped-L)"});
    auto* loadedQ = field(settings, "Loaded Q", "matchQ", 5, document.decimalPlaces, 0.1, 100);
    auto* tapInductance = field(settings, "Tap inductor (nH)", "matchTapInductance", 10,
                                document.decimalPlaces, 0, 1e6);
    // Broadband matching: only these are shown in Settings, and the rows above are hidden.
    QList<QWidget*> inspectRows;
    const auto inspectRow = [&](QWidget* widget) { settings->addRow(widget); inspectRows << widget; return widget; };
    auto* inspectTitle = new QLabel("<b>Topologies to inspect</b>");
    inspectRow(inspectTitle);
    const auto inspectCheck = [&](const QString& name, const QString& text, const QString& tip) {
        auto* box = new QCheckBox(text);
        box->setObjectName(name);
        box->setToolTip(tip);
        box->setChecked(true);
        inspectRow(box);
        return box;
    };
    auto* inspectLadders = inspectCheck("matchInspectLadders", "Lumped L-section ladders (low-pass and high-pass)",
        "Ladders whose sections are all low-pass or all high-pass.");
    auto* inspectMixed = inspectCheck("matchInspectMixed", "Mixed low-pass / high-pass L-section ladders (2 to 4 sections)",
        "Ladders whose sections are not all low-pass or all high-pass, for example LP-HP. "
        "The pattern in the result list starts at the load.");
    auto* inspectResonant = inspectCheck("matchInspectResonant", "Pi, Tee and tapped-resonator networks",
        "Pi and Tee networks with every combination of low-pass and high-pass halves, tapped-C and tapped-L.");
    auto* inspectLines = inspectCheck("matchInspectLines", "Transmission lines: quarter-wave transformers and stubs",
        "Quarter-wave transformers (equal-ratio, binomial, Chebyshev) and single / double, open / shorted stubs.");
    auto* inspectSections = new QSpinBox;
    inspectSections->setObjectName("matchInspectSections");
    inspectSections->setRange(1, 6);
    inspectSections->setValue(3);
    auto* inspectSectionsLabel = new QLabel("Maximum sections of ladders and quarter-wave transformers");
    settings->addRow(inspectSectionsLabel, inspectSections);
    inspectRows << inspectSectionsLabel << inspectSections;
    auto* note = new QLabel;
    note->setWordWrap(true);
    const auto updateControls = [settings, settingsBox, type, typeLabel, broadband, inspectRows, sections, stub, reactance, weighting, ripple, halfBands, tap, loadedQ, tapInductance, note] {
        // Indexed like rf::MatchType.
        static const QStringList details = {
                                             "Legacy MatchMe: equal-ratio resistance steps, with series reactance compensation at the ends.",
                                             "Legacy MatchMe: equal-ratio resistance steps, with series reactance compensation at the ends.",
                                             "Equal-ratio resistance steps with quarter-wave lines. The start reactance is matched with a "
                                             "lumped element or a lambda/8 line; the goal reactance always uses a lumped element. "
                                             "With several sections the impedance steps can be equal-ratio, binomial (maximally flat) or "
                                             "Chebyshev (equiripple; even-order designs reach the maximum reflection at the design frequency).",
                                             "A series line then a shunt stub, using the goal resistance as impedance (goal reactance must "
                                             "be 0). The start reactance is matched directly.",
                                             "A stub across the load, a lambda/8 line, then a second stub, using the goal resistance as "
                                             "impedance (goal reactance must be 0). The start reactance is matched directly.",
                                             "Shunt, series, shunt network through a virtual resistance below both terminations; Q must "
                                             "exceed sqrt(Rmax/Rmin - 1). The start reactance is matched directly; the goal reactance "
                                             "uses a lumped series element.",
                                             "Series, shunt, series network through a virtual resistance above both terminations; Q must "
                                             "exceed sqrt(Rmax/Rmin - 1). The start reactance is matched directly; the goal reactance "
                                             "uses a lumped series element.",
                                             "Shunt, series, shunt network with a tapped capacitor (tapped-C) or inductor (tapped-L); Q "
                                             "is that of the shunt element on the higher resistance and must exceed sqrt(Rmax/Rmin - 1). "
                                             "The start and goal reactances use lumped series elements.",
                                             "Shunt L, series tap inductor and capacitor, shunt C. Q is that of the shunt L across the goal "
                                             "resistance; the tap inductor must be large enough for a positive series capacitor. The start "
                                             "and goal reactances use lumped series elements."};
        const auto topology = static_cast<rf::MatchType>(type->currentIndex());
        const bool stubs = topology == rf::MatchType::SingleStub || topology == rf::MatchType::DoubleStub;
        bool anySettings = false;
        const bool wide = broadband->isChecked();
        const auto setRowVisible = [settings, &anySettings, wide](QWidget* field, bool visible) {
            visible = visible && !wide;  // broadband matching inspects several topologies at once
            field->setVisible(visible);
            settings->labelForField(field)->setVisible(visible);
            anySettings = anySettings || visible;
        };
        setRowVisible(sections, topology == rf::MatchType::LowPass || topology == rf::MatchType::HighPass
                                    || topology == rf::MatchType::QuarterWave);
        setRowVisible(stub, stubs);
        setRowVisible(reactance, topology == rf::MatchType::QuarterWave);
        const bool weightable = topology == rf::MatchType::QuarterWave && sections->value() > 1;
        setRowVisible(weighting, weightable);
        setRowVisible(ripple, weightable
                                  && weighting->currentIndex() == static_cast<int>(rf::SectionWeighting::Chebyshev));
        const bool halves = topology == rf::MatchType::Pi || topology == rf::MatchType::Tee;
        const bool tapped = topology == rf::MatchType::Tapped;
        setRowVisible(halfBands, halves);
        setRowVisible(tap, tapped);
        const bool doubleTapped = topology == rf::MatchType::DoubleTapped;
        setRowVisible(loadedQ, halves || tapped || doubleTapped);
        setRowVisible(tapInductance, doubleTapped);
        for (auto* widget : inspectRows) widget->setVisible(wide);
        type->setVisible(!wide);
        if (typeLabel) typeLabel->setVisible(!wide);
        note->setVisible(!wide);
        settingsBox->setVisible(anySettings || wide);
        note->setText(details.value(type->currentIndex())
                      + " Uses start/goal settings, not the selected row. Equal resistances are "
                        "preserved; no example load is substituted.");
    };
    QObject::connect(type, &QComboBox::currentIndexChanged, type, updateControls);
    QObject::connect(sections, &QSpinBox::valueChanged, sections, updateControls);
    QObject::connect(weighting, &QComboBox::currentIndexChanged, weighting, updateControls);
    QObject::connect(broadband, &QCheckBox::toggled, broadband, updateControls);
    updateControls();
    layout->addWidget(note);
    const auto generate = [&] {
        rf::MatchSpecification s;
        s.type = static_cast<rf::MatchType>(type->currentIndex());
        s.sections = sections->value();
        s.stub = static_cast<rf::StubTermination>(stub->currentIndex());
        s.startReactance = static_cast<rf::ReactanceMatch>(reactance->currentIndex());
        s.halves = static_cast<rf::HalfBands>(halfBands->currentIndex());
        s.tap = static_cast<rf::TapElement>(tap->currentIndex());
        s.weighting = static_cast<rf::SectionWeighting>(weighting->currentIndex());
        s.maxReflection = ripple->value();
        s.tapInductanceNh = tapInductance->value();
        s.q = loadedQ->value();
        s.goalOhms = {fieldValue(goalR, document.goalOhms.real()),
                      fieldValue(goalX, document.goalOhms.imag())};
        s.referenceOhms = document.referenceOhms;
        if (load) {
            // The file has no data outside its frequency range, and the design uses the load at
            // the design frequency or, over a band, at its centre.
            const bool wide = broadband->isChecked();
            const double low = wide ? bandStart->value() : frequency->value();
            const double high = wide ? bandStop->value() : frequency->value();
            const double first = load->samples.front().frequencyMHz;
            const double last = load->samples.back().frequencyMHz;
            if (low < first || high > last)
                throw std::invalid_argument(std::string(wide ? "The band" : "The design frequency")
                    + " must lie inside the frequency range of the S1P load ("
                    + QString::number(first, 'g', 7).toStdString() + " - "
                    + QString::number(last, 'g', 7).toStdString() + " MHz).");
            s.startOhms = rf::startingImpedance(document, (low + high) / 2).ohms();
            if (!wide) {  // show what the file gives at the design frequency
                const QSignalBlocker blockR(startR);
                const QSignalBlocker blockX(startX);
                startR->setValue(s.startOhms.real());
                startX->setValue(s.startOhms.imag());
            }
        } else {
            s.startOhms = {fieldValue(startR, document.startOhms.real()),
                           fieldValue(startX, document.startOhms.imag())};
        }
        if (broadband->isChecked()) {
            if (!(bandStop->value() > bandStart->value()))
                throw std::invalid_argument("The end frequency must be above the start frequency.");
            if (s.goalOhms.imag() != 0)
                throw std::invalid_argument("Broadband matching needs a purely resistive goal impedance: "
                                            "S11 is measured against its resistance.");
            if (!(s.startOhms.real() > 0))
                throw std::invalid_argument("Broadband matching needs a starting impedance with a positive resistance.");
            if (!inspectLadders->isChecked() && !inspectMixed->isChecked() && !inspectResonant->isChecked()
                && !inspectLines->isChecked())
                throw std::invalid_argument("Select at least one topology to inspect.");
            // No network yet: the topologies are designed and ranked after this dialog, and the
            // network is replaced only by the one the user applies.
            rf::Document wide;
            wide.title = "MatchMe: broadband matching";
            wide.startOhms = s.startOhms;
            wide.goalOhms = s.goalOhms;
            wide.frequencyMHz = (bandStart->value() + bandStop->value()) / 2;
            wide.referenceOhms = s.referenceOhms;
            wide.selected = -1;
            return wide;
        }
        s.frequencyMHz = frequency->value();
        return rf::synthesizeMatch(s);
    };
    // Broadband matching also sets the goal: an S11 limit over the band, shown on a sweep that
    // surrounds it, in the terminated view where the load is matched.
    const auto decorate = [&](rf::Document& next) -> Decoration {
        next.measuredLoad = load;  // an S1P stays the load; runWizard clears it for typed impedances
        if (!broadband->isChecked()) return {};
        const double low = bandStart->value();
        const double high = bandStop->value();
        rf::ResponseLimit limit;
        limit.name = "MatchMe S11";
        limit.trace = rf::LimitTrace::S11;
        limit.type = rf::LimitType::Maximum;
        limit.startMHz = low;
        limit.stopMHz = high;
        limit.levelDb = targetS11->value();
        auto& limits = next.responseLimits;
        const auto same = std::find_if(limits.begin(), limits.end(),
                                       [&](const rf::ResponseLimit& l) { return l.name == limit.name; });
        if (same != limits.end()) *same = limit;
        else if (limits.size() >= rf::maxResponseLimits)
            throw std::invalid_argument("At most " + std::to_string(rf::maxResponseLimits)
                                        + " limits can be defined; remove one first.");
        else limits.push_back(limit);
        next.frequencyResponseConfigured = true;
        next.frequencyResponseStartMHz = std::max(low - (high - low), low / 10);
        next.frequencyResponseStopMHz = std::min(high + (high - low), 1e12);
        next.frequencyResponsePoints = 401;
        next.frequencyResponseLogarithmic = high / low > 10;
        if (load) {  // no extrapolation: the sweep stays inside the file's range
            next.frequencyResponseStartMHz = std::max(next.frequencyResponseStartMHz, load->samples.front().frequencyMHz);
            next.frequencyResponseStopMHz = std::min(next.frequencyResponseStopMHz, load->samples.back().frequencyMHz);
        }
        next.frequencyResponsePortOhms = next.goalOhms.real();
        next.frequencyResponseTerminated = true;
        QStringList families;
        if (inspectLadders->isChecked()) families << "lumped L-section ladders";
        if (inspectMixed->isChecked()) families << "mixed LP/HP ladders";
        if (inspectResonant->isChecked()) families << "Pi, Tee and tapped networks";
        if (inspectLines->isChecked()) families << "quarter-wave transformers and stubs";
        return {QString("Broadband matching: S11 <= %1 dB over %2 - %3 MHz (designed at %4 MHz).\n\n"
                        "Topologies to inspect: %5 (up to %6 sections).")
                    .arg(limit.levelDb, 0, 'g', 6).arg(low, 0, 'g', 9).arg(high, 0, 'g', 9)
                    .arg(next.frequencyMHz, 0, 'g', 9).arg(families.join(", ")).arg(inspectSections->value()),
                true};
    };
    auto result = runWizard(dialog, layout, document, generate, decorate, false, 120);
    if (!result) return std::nullopt;
    MatchOutcome outcome{std::move(*result), std::nullopt};
    if (broadband->isChecked()) {
        const auto& d = outcome.document;
        rf::TopologyOptions options;
        options.optimization.sweep = {d.frequencyResponseStartMHz, d.frequencyResponseStopMHz,
                                      d.frequencyResponsePoints, d.frequencyResponseLogarithmic,
                                      d.frequencyResponsePortOhms};
        options.optimization.terminated = true;
        options.optimization.maxEvaluations = 5000;  // per topology: a third of the "Normal" effort
        options.maxSections = inspectSections->value();
        options.lumpedLadders = inspectLadders->isChecked();
        options.mixedLadders = inspectMixed->isChecked();
        options.resonantNetworks = inspectResonant->isChecked();
        options.transmissionLines = inspectLines->isChecked();
        options.includeCurrent = false;  // the document has no network yet
        outcome.inspect = options;
    }
    return outcome;
}


std::optional<rf::Document> filterWizard(QWidget* parent, const rf::Document& document)
{
    QDialog dialog(parent);
    dialog.setObjectName("filterWizard");
    dialog.setWindowTitle("Simple HPF/LPF synthesis wizard");
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* type = choices(form, "Chebyshev topology", "filterType", {"Low-pass", "High-pass"});
    auto* orientation = choices(form, "First element (from starting impedance)", "filterFirst",
                                {"Shunt", "Series"});
    auto* cutoff = addFrequencyRow(form, "Ripple cutoff", "filterCutoff", document.frequencyMHz);
    auto* ripple = field(form, "Passband ripple / loss at cutoff (dB)", "filterRipple", 0.1,
                         std::max(document.decimalPlaces, 4), 1e-4, 10);
    auto* order = new QSpinBox;
    order->setObjectName("filterOrder");
    order->setRange(3, 15);
    order->setValue(3);
    form->addRow("Order (3-15; even rounds up to odd)", order);
    auto* impedance = field(form, "Termination / chart impedance (Ω)", "filterImpedance",
                            document.referenceOhms, document.decimalPlaces);
    auto* note = new QLabel("Legacy simple filter synthesis: odd-order Chebyshev LC ladder, "
                            "equal real start/goal terminations. The preview shows the effective "
                            "odd order. Analysis frequency is set to the ripple cutoff.");
    note->setWordWrap(true);
    layout->addWidget(note);
    return runWizard(dialog, layout, document, [&] {
        rf::FilterSpecification s;
        s.type = static_cast<rf::FilterType>(type->currentIndex());
        s.order = order->value();
        s.cutoffMHz = cutoff->value();
        s.impedanceOhms = fieldValue(impedance, document.referenceOhms);
        s.rippleDb = ripple->value();
        s.shuntFirst = orientation->currentIndex() == 0;
        return rf::synthesizeFilter(s);
    });
}
namespace {
QString networkText(const rf::Document& network)
{
    QString text;
    for (std::size_t i = 0; i < network.components.size(); ++i)
        text += QString("%1. %2: %3\n").arg(i + 1)
            .arg(QString::fromStdString(rf::connectionName(network.components[i].connection)),
                 componentDescription(network.components[i]));
    return text;
}

/// Memory controls shared by the result dialogs: a "Memorize old network" button (not for an empty
/// network) and a note on what Apply memorizes. Pressing the button only records the request in
/// @p memorizeOld; the caller memorizes after the dialog closed, however it was closed.
void addMemoryControls(QVBoxLayout* layout, QDialogButtonBox* buttons, const rf::Document& document,
                       bool& memorizeOld)
{
    const auto names = rf::optimizationMemoryNames(document);
    auto* note = new QLabel;
    note->setObjectName("memoryNote");
    note->setWordWrap(true);
    layout->addWidget(note);
    const auto refresh = [note, names, &document, &memorizeOld] {
        const int used = static_cast<int>(document.memories.size()) + (memorizeOld ? 1 : 0);
        QString text = used < static_cast<int>(rf::maxMemorizedNetworks)
            ? QString("Apply also memorizes the optimized network as \"%1\".")
                  .arg(QString::fromStdString(names.optimized))
            : QString("The memory is full (%1 networks): the optimized network will not be memorized.")
                  .arg(rf::maxMemorizedNetworks);
        if (memorizeOld)
            text += QString(" The old network is memorized as \"%1\".")
                        .arg(QString::fromStdString(names.before));
        note->setText(text);
    };
    refresh();
    if (document.components.empty()) return;  // nothing worth keeping
    auto* button = buttons->addButton("Memorize old network", QDialogButtonBox::ActionRole);
    button->setObjectName("memorizeOldButton");
    button->setAutoDefault(false);
    if (document.memories.size() >= rf::maxMemorizedNetworks) {
        button->setEnabled(false);
        button->setToolTip("The memory is full. Remove a memorized network first.");
        return;
    }
    button->setToolTip(QString("Keeps the network as it is now, as \"%1\", whether or not the "
                               "result is applied.").arg(QString::fromStdString(names.before)));
    QObject::connect(button, &QPushButton::clicked, button, [button, names, refresh, &memorizeOld] {
        memorizeOld = true;
        button->setEnabled(false);
        button->setText(QString("Old network memorized as \"%1\"").arg(QString::fromStdString(names.before)));
        refresh();
    });
}

/// Result dialog of an optimization of the current topology. True if the user applies the result.
bool confirmResult(QWidget* parent, const QString& text, const QString& details,
                   const rf::Document& document, bool& memorizeOld)
{
    QDialog dialog(parent);
    dialog.setObjectName("optimizationResult");
    dialog.setWindowTitle("Optimization");
    auto* layout = new QVBoxLayout(&dialog);
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto* list = new QPlainTextEdit(details);
    list->setObjectName("optimizationValues");
    list->setReadOnly(true);
    list->setMinimumHeight(120);
    layout->addWidget(list, 1);
    auto* buttons = new QDialogButtonBox;
    auto* apply = buttons->addButton("Apply", QDialogButtonBox::AcceptRole);
    apply->setObjectName("optimizationApply");
    apply->setDefault(true);
    buttons->addButton("Discard", QDialogButtonBox::RejectRole);
    addMemoryControls(layout, buttons, document, memorizeOld);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    return dialog.exec() == QDialog::Accepted;
}

/// Ranked list of the explored topologies; returns the row the user applies.
std::optional<std::size_t> chooseTopology(QWidget* parent, const rf::Document& document,
                                          const rf::TopologyExploration& exploration, bool& memorizeOld)
{
    QDialog dialog(parent);
    dialog.setObjectName("topologyResults");
    dialog.setWindowTitle("Matching topologies");
    dialog.resize(720, 560);
    auto* layout = new QVBoxLayout(&dialog);
    const auto met = std::count_if(exploration.results.begin(), exploration.results.end(),
        [](const rf::TopologyResult& r) { return r.optimization.allLimitsMet; });
    QString summary = QString("Topologies were designed at %1 MHz (centre of the limit band) and "
        "optimized against the limits: %2 of %3 meet all of them. Topologies that meet the limits "
        "come first, with the fewest components first; the others follow by worst margin.")
        .arg(exploration.centerMHz, 0, 'g', 9).arg(met).arg(exploration.results.size());
    if (exploration.cancelled) summary += " The search was stopped early.";
    auto* header = new QLabel(summary);
    header->setWordWrap(true);
    layout->addWidget(header);
    if (!exploration.skipped.empty()) {
        QStringList lines;
        for (const auto& line : exploration.skipped) lines << QString::fromStdString(line);
        auto* skipped = new QLabel(QString("%1 topology(ies) do not apply to this load (hover for the reasons).")
                                       .arg(exploration.skipped.size()));
        skipped->setToolTip(lines.join('\n'));
        layout->addWidget(skipped);
    }

    auto* table = new QTableWidget(static_cast<int>(exploration.results.size()), 4);
    table->setObjectName("topologyTable");
    table->setHorizontalHeaderLabels({"Topology", "Components", "Worst margin (dB)", "Limits"});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto& r = exploration.results[static_cast<std::size_t>(row)];
        table->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(r.name)));
        table->setItem(row, 1, new QTableWidgetItem(QString::number(r.elements)));
        table->setItem(row, 2, new QTableWidgetItem(
            QString::number(r.optimization.finalWorstMarginDb, 'f', 2)));
        table->setItem(row, 3, new QTableWidgetItem(r.optimization.allLimitsMet ? "met" : "not met"));
        for (int column = 1; column < 4; ++column)
            table->item(row, column)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    layout->addWidget(table, 1);

    auto* preview = new QPlainTextEdit;
    preview->setObjectName("topologyPreview");
    preview->setReadOnly(true);
    preview->setMinimumHeight(140);
    layout->addWidget(preview);
    const auto showSelected = [&] {
        const int row = table->currentRow();
        if (row < 0) return;
        const auto& r = exploration.results[static_cast<std::size_t>(row)];
        auto network = document;
        network.components = r.optimization.components;
        preview->setPlainText(QString("%1\nWorst margin: %2 dB (limit \"%3\" at %4 MHz).\n\n%5")
            .arg(QString::fromStdString(r.name))
            .arg(r.optimization.finalWorstMarginDb, 0, 'f', 2)
            .arg(QString::fromStdString(r.optimization.finalWorstLimit))
            .arg(r.optimization.finalWorstFrequencyMHz, 0, 'g', 9)
            .arg(networkText(network)));
    };
    QObject::connect(table, &QTableWidget::itemSelectionChanged, table, showSelected);
    auto* note = new QLabel("Applying replaces the whole network with the selected one. "
                            "The replacement can be undone.");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("Apply selected");
    addMemoryControls(layout, buttons, document, memorizeOld);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(table, &QTableWidget::cellDoubleClicked, &dialog, [&dialog](int, int) { dialog.accept(); });
    table->selectRow(0);
    showSelected();
    if (dialog.exec() != QDialog::Accepted || table->currentRow() < 0) return std::nullopt;
    return static_cast<std::size_t>(table->currentRow());
}

OptimizationOutcome runExploration(QWidget* parent, const rf::Document& document,
                                           const rf::TopologyOptions& options)
{
    try {
        QProgressDialog progress("Trying matching topologies...", "Stop", 0, 1000, parent);
        progress.setObjectName("exploreProgress");
        progress.setWindowTitle("Optimization");
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(0);
        progress.setAutoClose(false);
        progress.setAutoReset(false);
        progress.setValue(0);
        const auto exploration = rf::exploreTopologies(document, options,
            [&](double fraction, const std::string& name, int index, int total, double cost) {
                progress.setLabelText(QString("Topology %1 of %2: %3\nBest cost: %4")
                    .arg(index + 1).arg(total).arg(QString::fromStdString(name)).arg(cost, 0, 'g', 4));
                progress.setValue(static_cast<int>(std::clamp(fraction, 0.0, 1.0) * 1000));  // processes events
                return !progress.wasCanceled();
            });
        progress.close();
        if (exploration.results.empty()) {
            QMessageBox box(QMessageBox::Information, "Optimization",
                            "No topology could be designed and optimized for this load.", QMessageBox::Ok, parent);
            QStringList lines;
            for (const auto& line : exploration.skipped) lines << QString::fromStdString(line);
            box.setDetailedText(lines.join('\n'));
            box.exec();
            return {};
        }
        OptimizationOutcome outcome;
        const auto chosen = chooseTopology(parent, document, exploration, outcome.memorizeOld);
        if (!chosen) return outcome;  // the old network may still have been memorized
        auto next = document;
        next.components = exploration.results[*chosen].optimization.components;
        const int count = static_cast<int>(next.components.size());
        next.selected = count == 0 ? -1 : (document.selected >= 0 && document.selected < count ? document.selected : 0);
        outcome.network = std::move(next);
        return outcome;
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, "Cannot optimize", e.what());
        return {};
    }
}
}

namespace {
/// What the user asked for: optimize the current topology, or try several.
struct OptimizationRequest
{
    rf::OptimizationSettings settings;
    bool explore = false;
    rf::TopologyOptions topologies;  ///< Used when @ref explore is set.
};

/// Runs an optimization or an exploration with progress, shows the result and returns the decision.
OptimizationOutcome runOptimization(QWidget* parent, const rf::Document& document,
                                    const OptimizationRequest& request)
{
    if (request.explore) return runExploration(parent, document, request.topologies);
    const auto& settings = request.settings;
    try {
        QProgressDialog progress("Optimizing the network...", "Stop", 0, settings.maxEvaluations, parent);
        progress.setObjectName("optimizeProgress");
        progress.setWindowTitle("Optimization");
        progress.setWindowModality(Qt::WindowModal);
        progress.setMinimumDuration(0);
        progress.setAutoClose(false);
        progress.setAutoReset(false);
        progress.setValue(0);
        const auto result = rf::optimizeMatch(document, settings, [&](int evaluations, double cost) {
            progress.setLabelText(QString("Optimizing the network...\nEvaluations: %1   Best cost: %2")
                                      .arg(evaluations).arg(cost, 0, 'g', 4));
            progress.setValue(std::min(evaluations, settings.maxEvaluations));  // also processes events
            return !progress.wasCanceled();
        });
        progress.close();

        const auto margins = [&] {
            return QString("Worst margin: %1 dB (limit \"%2\" at %3 MHz); before: %4 dB.")
                .arg(result.finalWorstMarginDb, 0, 'f', 2)
                .arg(QString::fromStdString(result.finalWorstLimit))
                .arg(result.finalWorstFrequencyMHz, 0, 'g', 9)
                .arg(result.initialWorstMarginDb, 0, 'f', 2);
        };
        if (!result.improved) {
            QMessageBox::information(parent, "Optimization",
                result.allLimitsMet
                    ? QString("The network already meets all %1 limit(s), so nothing was changed.\n\n%2")
                          .arg(result.limitsEvaluated).arg(margins())
                    : QString("No better network was found, so the network is unchanged.\n\n%1\n\n"
                              "Try a wider value range, more effort, or a topology with more elements.")
                          .arg(margins()));
            return {};
        }
        QString text = result.allLimitsMet
            ? QString("All %1 limit(s) are met.").arg(result.limitsEvaluated)
            : QString("The limits could not all be met with this network; this is the best result found. "
                      "A topology with more elements, or a wider value range, may be needed.");
        if (result.cancelled) text += "\nThe search was stopped early.";
        text += "\n\n" + margins() + "\n\nApply the optimized values?";
        auto next = document;
        next.components = result.components;
        QString details;
        for (std::size_t i = 0; i < next.components.size(); ++i)
            details += QString("%1. %2: %3\n").arg(i + 1)
                .arg(QString::fromStdString(rf::connectionName(next.components[i].connection)),
                     componentDescription(next.components[i]));
        OptimizationOutcome outcome;
        if (confirmResult(parent, text, details, document, outcome.memorizeOld))
            outcome.network = std::move(next);
        return outcome;
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, "Cannot optimize", e.what());
        return {};
    }
}
}

OptimizationOutcome optimizationWizard(QWidget* parent, const rf::Document& document,
                                       const rf::Sweep& sweep, bool terminated)
{
    QDialog dialog(parent);
    dialog.setObjectName("optimizationWizard");
    dialog.setWindowTitle("Optimization");
    auto* layout = new QVBoxLayout(&dialog);
    auto* intro = new QLabel(QString("Adjusts the component values of the current network so that the "
        "%1 limit(s) defined in Markers / limits are met over %2 - %3 MHz (%4). Unless other "
        "topologies are tried, the topology, measured blocks and the start/goal impedances are kept.")
        .arg(document.responseLimits.size()).arg(sweep.startMHz, 0, 'g', 9).arg(sweep.stopMHz, 0, 'g', 9)
        .arg(terminated ? "terminated S11 view; limits on other traces are ignored"
                        : "two-port view"));
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* form = new QFormLayout;
    layout->addLayout(form);
    auto* effort = choices(form, "Search effort", "optimizeEffort",
                           {"Quick (3 000 evaluations)", "Normal (15 000)", "Thorough (60 000)"});
    effort->setCurrentIndex(1);
    auto* range = choices(form, "Value range", "optimizeRange",
                          {"Narrow: 1/3 to 3 times the current value",
                           "Medium: 1/10 to 10 times",
                           "Wide: 1/100 to 100 times"});
    range->setCurrentIndex(1);
    auto* margin = new QDoubleSpinBox;
    margin->setObjectName("optimizeMargin");
    margin->setDecimals(std::max(document.decimalPlaces, 2));
    margin->setRange(0, 20);
    margin->setSingleStep(0.25);
    margin->setValue(0.25);
    margin->setSuffix(" dB");
    margin->setToolTip("The search aims to beat every limit by this much, so the result "
                       "does not sit exactly on a limit line.");
    form->addRow("Safety margin", margin);
    auto* lengths = new QCheckBox("Vary line, stub and microstrip lengths");
    lengths->setObjectName("optimizeLengths");
    lengths->setChecked(true);
    auto* impedances = new QCheckBox("Vary line impedances (microstrip: strip width)");
    impedances->setObjectName("optimizeImpedances");
    impedances->setChecked(true);
    auto* resistors = new QCheckBox("Vary resistances (lossy; RLC blocks include R)");
    resistors->setObjectName("optimizeResistors");
    layout->addWidget(lengths);
    layout->addWidget(impedances);
    layout->addWidget(resistors);

    const bool hasMeasuredBlock = std::any_of(document.components.begin(), document.components.end(),
        [](const rf::Component& c) { return c.kind == rf::Kind::Measured; });
    const bool canExplore = terminated && !hasMeasuredBlock;
    auto* explore = new QCheckBox("Also try other common matching topologies");
    explore->setObjectName("optimizeExplore");
    explore->setEnabled(canExplore);
    explore->setToolTip(!terminated ? "Only available in the terminated S11 view, where the load is known."
        : hasMeasuredBlock ? "A network with measured blocks cannot be replaced by other topologies."
        : "Designs L-section, Pi, Tee, tapped, quarter-wave and stub matching networks for the load "
          "at the centre of the limit band, optimizes each one and ranks them. Each topology gets a "
          "third of the search effort.");
    explore->setChecked(false);  // on by default whenever it is available
    layout->addWidget(explore);
    auto* topologies = new QGroupBox("Topologies to try");
    topologies->setObjectName("optimizeTopologies");
    auto* topologyLayout = new QVBoxLayout(topologies);
    auto* ladders = new QCheckBox("Lumped L-section ladders (low-pass and high-pass)");
    ladders->setObjectName("optimizeLadders");
    auto* mixed = new QCheckBox("Mixed low-pass / high-pass L-section ladders (2 to 4 sections)");
    mixed->setObjectName("optimizeMixed");
    mixed->setToolTip("Ladders whose sections are not all low-pass or all high-pass, for example "
                      "LP-HP. The pattern in the result list starts at the load.");
    auto* resonant = new QCheckBox("Pi, Tee and tapped-resonator networks");
    resonant->setObjectName("optimizeResonant");
    auto* lines = new QCheckBox("Transmission lines: quarter-wave transformers and stubs");
    lines->setObjectName("optimizeLines");
    for (auto* box : {ladders, mixed, resonant, lines}) {
        box->setChecked(true);
        topologyLayout->addWidget(box);
    }
    auto* sectionRow = new QHBoxLayout;
    auto* maxSections = new QSpinBox;
    maxSections->setObjectName("optimizeSections");
    maxSections->setRange(1, 6);
    maxSections->setValue(3);
    sectionRow->addWidget(new QLabel("Maximum sections of ladders and quarter-wave transformers"));
    sectionRow->addWidget(maxSections);
    sectionRow->addStretch(1);
    topologyLayout->addLayout(sectionRow);
    topologies->setEnabled(explore->isChecked());
    layout->addWidget(topologies);
    QObject::connect(explore, &QCheckBox::toggled, topologies, &QWidget::setEnabled);

    auto* note = new QLabel("The result is applied only if you accept it, and can be undone. "
                            "Limits that cannot be met with a topology are reported.");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("Optimize");
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    // Exploring needs at least one family of topologies (the current network is always tried).
    const auto updateOk = [=] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(
            !explore->isChecked() || ladders->isChecked() || mixed->isChecked() || resonant->isChecked()
            || lines->isChecked());
    };
    for (auto* box : {explore, ladders, mixed, resonant, lines})
        QObject::connect(box, &QCheckBox::toggled, &dialog, updateOk);
    if (dialog.exec() != QDialog::Accepted) return {};

    rf::OptimizationSettings settings;
    settings.sweep = sweep;
    settings.terminated = terminated;
    constexpr int budgets[] = {3000, 15000, 60000};
    constexpr double ranges[] = {3, 10, 100};
    settings.maxEvaluations = budgets[std::clamp(effort->currentIndex(), 0, 2)];
    settings.rangeFactor = ranges[std::clamp(range->currentIndex(), 0, 2)];
    settings.marginDb = margin->value();
    settings.lineLengths = lengths->isChecked();
    settings.lineImpedances = impedances->isChecked();
    settings.resistors = resistors->isChecked();

    OptimizationRequest request;
    request.settings = settings;
    if (explore->isChecked()) {
        request.explore = true;
        request.topologies.optimization = settings;
        request.topologies.optimization.maxEvaluations = std::max(300, settings.maxEvaluations / 3);  // per topology
        request.topologies.maxSections = maxSections->value();
        request.topologies.lumpedLadders = ladders->isChecked();
        request.topologies.mixedLadders = mixed->isChecked();
        request.topologies.resonantNetworks = resonant->isChecked();
        request.topologies.transmissionLines = lines->isChecked();
    }
    return runOptimization(parent, document, request);
}

OptimizationOutcome optimizationRun(QWidget* parent, const rf::Document& document,
                                    const rf::Sweep& sweep, bool terminated)
{
    OptimizationRequest request;  // the defaults of rf::OptimizationSettings: the wizard's "Normal" choices
    request.settings.sweep = sweep;
    request.settings.terminated = terminated;
    return runOptimization(parent, document, request);
}

OptimizationOutcome inspectTopologies(QWidget* parent, const rf::Document& document,
                                      const rf::TopologyOptions& options)
{
    return runExploration(parent, document, options);
}
