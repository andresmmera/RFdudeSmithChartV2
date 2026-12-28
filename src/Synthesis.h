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
    /// Mixed ladders: one entry per section, counted from the start (load) side; true makes that
    /// section high-pass, false low-pass. Empty (the default) makes every section of the ladder
    /// low-pass or high-pass according to @ref type. Used only by LowPass and HighPass, where the
    /// size must equal @ref sections.
    std::vector<bool> highPassSections;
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


/// @brief Options of exploreTopologies().
struct TopologyOptions
{
    /// Sweep, view and search options shared by every topology. The view must be the terminated
    /// S11 view, and maxEvaluations is the budget of each topology, not of the whole exploration.
    OptimizationSettings optimization;
    int maxSections = 3;             ///< Largest number of sections of ladders and quarter-wave transformers.
    bool lumpedLadders = true;       ///< Low-pass and high-pass L-section ladders.
    bool mixedLadders = true;        ///< Ladders mixing low-pass and high-pass L-sections (2 to 4 sections).
    bool resonantNetworks = true;    ///< Pi, Tee and tapped-C / tapped-L networks.
    bool transmissionLines = true;   ///< Quarter-wave transformers and single / double stubs.
    bool includeCurrent = true;      ///< Also optimize the network that is in the document.
};

struct TopologyResult
{
    std::string name;                ///< For example "Pi network (LP-HP)".
    bool current = false;            ///< The network that was in the document.
    int elements = 0;                ///< Number of components.
    OptimizationResult optimization; ///< Includes the optimized components and the margins.
};

struct TopologyExploration
{
    std::vector<TopologyResult> results;  ///< Best first, see exploreTopologies().
    std::vector<std::string> skipped;     ///< "name: reason" of topologies that do not apply.
    bool cancelled = false;
    double centerMHz = 0;                 ///< Frequency at which the topologies were designed.
};

/// @brief Progress callback of exploreTopologies().
/// @param fraction Overall progress, 0 to 1.
/// @param topology Name of the topology being optimized.
/// @param index Zero-based number of that topology, out of @p total.
/// @param bestCost Best cost found so far for that topology.
/// Return false to stop; the topologies finished so far are still returned.
using ExplorationProgress = std::function<bool(double fraction, const std::string& topology,
                                               int index, int total, double bestCost)>;

/// @brief Tries common matching topologies and optimizes each against the response limits.
/// @details The load is the starting impedance at the centre of the band covered by the S11
/// limits, and the target is the port impedance of the sweep. For that load, every enabled
/// topology of synthesizeMatch() is designed at the centre frequency (L-section ladders,
/// Pi / Tee / tapped networks, quarter-wave transformers with equal-ratio, binomial and
/// Chebyshev weighting, single and double stubs) and then optimized with optimizeMatch().
/// Variants of one topology (loaded Q, weighting, start-reactance match) are reduced to the
/// best one. The result is ranked: topologies that meet every limit come first, the ones
/// with fewer components before those with more, then the larger worst margin; topologies
/// that do not meet the limits follow, ordered by their worst margin.
/// @throws std::invalid_argument If the view is not the terminated S11 view, no S11 limit lies
/// inside the sweep, the network contains measured blocks, or the load is not usable.
TopologyExploration exploreTopologies(const Document& document, const TopologyOptions& options,
                                      const ExplorationProgress& progress = {});


/// @brief Names under which the optimization memorizes networks.
struct OptimizationMemoryNames
{
    std::string before;     ///< "Before Opt N": the network that was replaced.
    std::string optimized;  ///< "Opt N": the optimized network.
};

/// @brief Lowest N for which neither "Opt N" nor "Before Opt N" is used by a memory of @p document.
OptimizationMemoryNames optimizationMemoryNames(const Document& document);

/// @brief Which of the requested networks applyOptimization() could memorize.
struct OptimizationMemorized
{
    bool before = false;
    bool optimized = false;
};

/// @brief Applies an optimization result to @p document and memorizes networks.
/// @details In this order: if @p memorizeBefore is set and the network is not empty, the current
/// network is memorized as "Before Opt N"; then, if @p optimized is given, its components and
/// selection replace the network and the new network is memorized as "Opt N". A memory is skipped
/// when the document already holds maxMemorizedNetworks of them; the result tells which were stored.
/// @param optimized Network to apply (only components and selected are used), or nullptr to only
/// memorize the old network.
OptimizationMemorized applyOptimization(Document& document, const Document* optimized, bool memorizeBefore);

}
