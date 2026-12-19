#pragma once

#include "FrequencyResponse.h"
#include "RfModel.h"

#include <optional>

class QWidget;

std::optional<rf::Document> matchWizard(QWidget* parent, const rf::Document& document);
std::optional<rf::Document> filterWizard(QWidget* parent, const rf::Document& document);

/// @brief Asks for the optimization options, runs the optimizer and offers its result.
/// @details Adjusts the component values of the current network so that the response limits
/// of @p document are met over @p sweep (see rf::optimizeMatch()). Nothing is changed unless
/// the user applies the result.
/// @param sweep Sweep of the response view that the limits are checked on.
/// @param terminated True for the terminated S11 view, false for two-port S-parameters.
/// @return The document with the optimized components, or std::nullopt if the user cancelled,
/// nothing better was found or the optimization could not be run.
std::optional<rf::Document> optimizationWizard(QWidget* parent, const rf::Document& document,
                                               const rf::Sweep& sweep, bool terminated);
