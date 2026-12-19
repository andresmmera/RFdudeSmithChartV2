#pragma once

#include "FrequencyResponse.h"
#include "RfModel.h"

#include <functional>
#include <string>
#include <vector>

namespace rf {

/// @brief Topology of a MatchMe network.
enum class MatchType {
    LowPass,      ///< Lumped low-pass L sections.
    HighPass,     ///< Lumped high-pass L sections.
    QuarterWave,  ///< Quarter-wave transformer sections.
    SingleStub,   ///< Series line followed by a shunt stub.
    DoubleStub,   ///< Shunt stub, lambda/8 line, second shunt stub.
    Pi,           ///< Shunt, series, shunt network through a virtual resistance.
    Tee,          ///< Series, shunt, series network through a virtual resistance.
    Tapped,       ///< Tapped-C or tapped-L shunt, series, shunt network.
    DoubleTapped  ///< Double-tapped resonator: shunt L, series L and C, shunt C.
};

/// @brief Termination of the stubs of a stub match.
enum class StubTermination {
    Open,    ///< Open-circuited stub.
    Shorted  ///< Short-circuited stub.
};

/// @brief Element that matches the start reactance in the quarter-wave topology.
enum class ReactanceMatch {
    Lumped,       ///< Lumped series inductor or capacitor.
    LambdaEighth  ///< Lambda/8 line with Z = |Zstart|, then quarter-wave sections.
};

/// @brief Weighting of the impedance steps of a multisection quarter-wave transformer.
enum class SectionWeighting {
    EqualRatio,  ///< Every section has the same impedance ratio.
    Binomial,    ///< Maximally flat response around the design frequency.
    Chebyshev    ///< Equiripple response, bounded by MatchSpecification::maxReflection.
};

/// @brief Band of each half of a Pi or Tee network, goal (source) side first.
enum class HalfBands {
    LpLp,  ///< Low-pass goal half, low-pass start half.
    LpHp,  ///< Low-pass goal half, high-pass start half.
    HpLp,  ///< High-pass goal half, low-pass start half.
    HpHp   ///< High-pass goal half, high-pass start half.
};

/// @brief Element that is tapped in the tapped-resonator network.
enum class TapElement {
    Capacitor,  ///< Tapped-C: shunt inductor on the higher-resistance side.
    Inductor    ///< Tapped-L: shunt capacitor on the higher-resistance side.
};

struct MatchSpecification
{
    MatchType type = MatchType::LowPass;
    int sections = 1;  ///< Number of sections; ignored by the stub, Pi, Tee and tapped topologies.
    StubTermination stub = StubTermination::Open;  ///< Stub termination; used only by the stub topologies.
    ReactanceMatch startReactance = ReactanceMatch::Lumped;  ///< Start reactance match; used only by QuarterWave.
    double q = 5;  ///< Loaded Q; used by Pi, Tee, Tapped and DoubleTapped.
    HalfBands halves = HalfBands::LpLp;  ///< Band of each half; used only by Pi and Tee.
    TapElement tap = TapElement::Capacitor;  ///< Tapped element; used only by Tapped.
    double tapInductanceNh = 10;  ///< Series tap inductor in nH; used only by DoubleTapped.
    SectionWeighting weighting = SectionWeighting::EqualRatio;  ///< Used only by QuarterWave with several sections.
    double maxReflection = 0.05;  ///< Chebyshev ripple |Gamma|max; used only with Chebyshev weighting.
    Complex startOhms = {5, 0};
    Complex goalOhms = {50, 0};
    double frequencyMHz = 1000;
    double referenceOhms = 50;
};

Document synthesizeMatch(const MatchSpecification& specification);

enum class FilterType { LowPass, HighPass };

struct FilterSpecification
{
    FilterType type = FilterType::LowPass;
    int order = 3;
    double cutoffMHz = 1000;
    double impedanceOhms = 50;
    double rippleDb = 0.1;
    bool shuntFirst = true;
};

Document synthesizeFilter(const FilterSpecification& specification);


/// @brief Options of optimizeMatch().
struct OptimizationSettings
{
    Sweep sweep;                  ///< Frequencies at which the limits are checked.
    bool terminated = true;       ///< True: S11 of the terminated network. False: two-port S-parameters.
    int maxEvaluations = 15000;   ///< Budget of cost-function evaluations.
    double rangeFactor = 10;      ///< A value may move between initial / factor and initial * factor.
    double marginDb = 0.25;       ///< Extra margin beyond each limit that the search aims for.
    bool resistors = false;       ///< Also vary resistances (lossy; off by default).
    bool lineImpedances = true;   ///< Vary line / coax impedance and microstrip width.
    bool lineLengths = true;      ///< Vary line, stub and microstrip lengths.
    unsigned seed = 1;            ///< Seed of the random restarts; the search is deterministic.
};

struct OptimizationResult
{
    std::vector<Component> components;  ///< Optimized network (the original one if nothing better was found).
    bool improved = false;              ///< False when the original network was kept.
    bool allLimitsMet = false;          ///< Every evaluated limit passes on the full sweep.
    bool cancelled = false;
    int parameters = 0;                 ///< Number of component values that were varied.
    int evaluations = 0;
    int limitsEvaluated = 0;
    double initialWorstMarginDb = 0;    ///< Smallest margin over all evaluated limits before ...
    double finalWorstMarginDb = 0;      ///< ... and after the optimization (negative = violation).
    double finalWorstFrequencyMHz = 0;
    std::string finalWorstLimit;        ///< Name of the limit with the smallest margin.
};

/// @brief Progress callback: number of evaluations so far and the best cost found.
/// Return false to stop the search; the best network found so far is still returned.
using OptimizationProgress = std::function<bool(int evaluations, double bestCost)>;

/// @brief Adjusts the component values of @p document so that its response limits are met.
/// @details Minimizes the squared dB violation of Document::responseLimits (plus
/// OptimizationSettings::marginDb) over the sweep, using Nelder-Mead in a normalized,
/// bounded parameter space with deterministic random restarts. The topology and the
/// component kinds are kept; measured blocks are never changed.
/// @throws std::invalid_argument If no limit applies to the selected view or no component
/// has a value to vary.
OptimizationResult optimizeMatch(const Document& document, const OptimizationSettings& settings,
                                 const OptimizationProgress& progress = {});

}
