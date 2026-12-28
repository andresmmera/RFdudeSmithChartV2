#pragma once

#include "FrequencyResponse.h"
#include "RfModel.h"
#include "Synthesis.h"

#include <optional>

class QWidget;

/// @brief Result of the MatchMe wizard.
struct MatchOutcome
{
    /// Single frequency: the new network. Broadband matching: the document without a network yet,
    /// but with the new start / goal impedances, the S11 limit and the sweep.
    rf::Document document;
    /// Broadband matching: the topologies to inspect. The caller passes it to inspectTopologies() and
    /// replaces the network only if the user applies one; the current document must stay untouched
    /// otherwise.
    std::optional<rf::TopologyOptions> inspect;
};

std::optional<MatchOutcome> matchWizard(QWidget* parent, const rf::Document& document);
std::optional<rf::Document> filterWizard(QWidget* parent, const rf::Document& document);

/// @brief What the user decided in the optimization wizard.
struct OptimizationOutcome
{
    /// Set when the user applied a result: its components and selection replace the network.
    std::optional<rf::Document> network;
    /// The user asked to memorize the old network. It holds whether or not a result was applied.
    bool memorizeOld = false;
};

/// @brief Asks for the optimization options, runs the optimizer and offers its result.
/// @details Adjusts the component values of the current network so that the response limits
/// of @p document are met over @p sweep (see rf::optimizeMatch()), or, if the user asks for it,
/// picks the best of several common topologies (see rf::exploreTopologies()). Nothing is
/// changed here: the caller carries out the outcome with rf::applyOptimization(), which also
/// memorizes the optimized network as "Opt N". The result dialogs offer a button to memorize the
/// old network (not offered for an empty network).
/// @param sweep Sweep of the response view that the limits are checked on.
/// @param terminated True for the terminated S11 view, false for two-port S-parameters.
/// @return The outcome; empty if the user cancelled, nothing better was found or the
/// optimization could not be run.
OptimizationOutcome optimizationWizard(QWidget* parent, const rf::Document& document,
                                       const rf::Sweep& sweep, bool terminated);

/// @brief Optimizes the current network at once, with the wizard's default options.
/// @details Same as optimizationWizard() without the options dialog: the current topology is
/// kept, the search effort, value range and safety margin are the default ones, and line
/// lengths and impedances are varied. The progress and result dialogs are shown.
OptimizationOutcome optimizationRun(QWidget* parent, const rf::Document& document,
                                    const rf::Sweep& sweep, bool terminated);

/// @brief Designs, optimizes and ranks the topologies of @p options for @p document (broadband MatchMe).
/// @details Shows a cancellable progress dialog and then the ranked list (see rf::exploreTopologies()).
/// Nothing is changed here: the outcome holds the network the user applied, if any, to be set and
/// memorized by the caller with rf::applyOptimization().
OptimizationOutcome inspectTopologies(QWidget* parent, const rf::Document& document,
                                      const rf::TopologyOptions& options);
