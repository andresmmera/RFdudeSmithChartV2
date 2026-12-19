#include "SynthesisDialogs.h"
#include "FrequencySpinBox.h"

#include "Editors.h"
#include "SmithChartWidget.h"
#include "Synthesis.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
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

std::optional<rf::Document> runWizard(QDialog& dialog, QVBoxLayout* layout,
                                      const rf::Document& original,
                                      const std::function<rf::Document()>& generate)
{
    auto* warning = new QLabel("Applying replaces the current network and its start/goal impedances. "
                               "Cancel leaves it unchanged. Replacement can be undone.");
    warning->setWordWrap(true);
    layout->addWidget(warning);
    auto* preview = new QPlainTextEdit;
    preview->setObjectName("synthesisPreview");
    preview->setReadOnly(true);
    preview->setMinimumSize(560, 220);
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
            const auto evaluation = rf::evaluate(next);
            QString text = QString::fromStdString(next.title)
                           + QString("\nFrequency: %1 MHz; Z0: %2 Ω\nStart: %3\nGoal: %4\n\n")
                                 .arg(next.frequencyMHz, 0, 'g', 9).arg(next.referenceOhms, 0, 'g', 9)
                                 .arg(impedanceText(rf::Impedance::fromOhms(next.startOhms)),
                                      impedanceText(rf::Impedance::fromOhms(next.goalOhms)));
            if (next.components.empty()) text += "No matching elements required.\n";
            for (std::size_t i = 0; i < next.components.size(); ++i) {
                const auto& c = next.components[i];
                text += QString("%1. %2: %3\n").arg(i + 1)
                            .arg(QString::fromStdString(rf::connectionName(c.connection)), componentDescription(c));
            }
            text += "\nEndpoint: " + impedanceText(evaluation.nodes.back());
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

std::optional<rf::Document> matchWizard(QWidget* parent, const rf::Document& document)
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
    auto* frequency = addFrequencyRow(form, "Design frequency", "matchFrequency", document.frequencyMHz);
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
    auto* note = new QLabel;
    note->setWordWrap(true);
    const auto updateControls = [settings, settingsBox, type, sections, stub, reactance, weighting, ripple, halfBands, tap, loadedQ, tapInductance, note] {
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
        const auto setRowVisible = [settings, &anySettings](QWidget* field, bool visible) {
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
        settingsBox->setVisible(anySettings);
        note->setText(details.value(type->currentIndex())
                      + " Uses start/goal settings, not the selected row. Equal resistances are "
                        "preserved; no example load is substituted.");
    };
    QObject::connect(type, &QComboBox::currentIndexChanged, type, updateControls);
    QObject::connect(sections, &QSpinBox::valueChanged, sections, updateControls);
    QObject::connect(weighting, &QComboBox::currentIndexChanged, weighting, updateControls);
    updateControls();
    layout->addWidget(note);
    return runWizard(dialog, layout, document, [&] {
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
        s.startOhms = {fieldValue(startR, document.startOhms.real()),
                       fieldValue(startX, document.startOhms.imag())};
        s.goalOhms = {fieldValue(goalR, document.goalOhms.real()),
                      fieldValue(goalX, document.goalOhms.imag())};
        s.frequencyMHz = frequency->value();
        s.referenceOhms = document.referenceOhms;
        return rf::synthesizeMatch(s);
    });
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
std::optional<rf::Document> optimizationWizard(QWidget* parent, const rf::Document& document,
                                               const rf::Sweep& sweep, bool terminated)
{
    QDialog dialog(parent);
    dialog.setObjectName("optimizationWizard");
    dialog.setWindowTitle("Optimization");
    auto* layout = new QVBoxLayout(&dialog);
    auto* intro = new QLabel(QString("Adjusts the component values of the current network so that the "
        "%1 limit(s) defined in Markers / limits are met over %2 - %3 MHz (%4). The topology, "
        "measured blocks and the start/goal impedances are not changed.")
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
    auto* note = new QLabel("The result is applied only if you accept it, and can be undone. "
                            "Limits that cannot be met with this topology are reported.");
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("Optimize");
    buttons->button(QDialogButtonBox::Ok)->setDefault(true);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;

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
                QString("No better network was found, so the network is unchanged.\n\n%1\n\n"
                        "Try a wider value range, more effort, or a topology with more elements.")
                    .arg(margins()));
            return std::nullopt;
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
        QMessageBox box(result.allLimitsMet ? QMessageBox::Question : QMessageBox::Warning,
                        "Optimization", text, QMessageBox::Apply | QMessageBox::Discard, parent);
        box.setDefaultButton(QMessageBox::Apply);
        box.setDetailedText(details);
        if (box.exec() != QMessageBox::Apply) return std::nullopt;
        return next;
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, "Cannot optimize", e.what());
        return std::nullopt;
    }
}
