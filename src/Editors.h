#pragma once

#include "RfModel.h"

#include <QString>
#include <optional>

class QDoubleSpinBox;
class QWidget;

/// @brief Side of the selected component where a new one goes, as drawn in the schematic
/// (source on the left, load on the right).
enum class Placement { Left, Right };

 /// @brief Shows the modal component editor.
 /// RLC blocks the dialog:
 ///    - Resistance, Inductance or Capacitance as the keyboard tuning parameter
 ///    - Transmission lines, coax, microstrip and stubs it offers Length or Characteristic impedance.
 /// The choice is stored in rf::Component::tune and the matching value field receives initial focus.
 ///
 /// @param parent    Parent widget for the dialog.
 /// @param component Component to edit; measured blocks are shown read-only.
 /// @return The edited component, or std::nullopt if the dialog was cancelled.
/// @param decimals  Decimal places accepted by the value fields.
/// @param placement If not null, the dialog also asks where to place the component. The pointed
///                  value is the initial choice and receives the user's choice on OK.
std::optional<rf::Component> editComponent(QWidget* parent, const rf::Component& component,
                                           int decimals, Placement* placement = nullptr);

/// @brief Value of @p spin, or @p original unchanged if the field still shows it (rounded).
/// Prevents OK from silently rounding values that have more decimals than the field shows.
double fieldValue(const QDoubleSpinBox* spin, double original);
std::optional<rf::Document> editSettings(QWidget* parent, const rf::Document& document,
                                       const QString& focusField = {});

/// @brief Returns a one-line summary of a component for lists, tooltips and exports.
/// @param decimals Maximum decimal places for values (trailing zeros trimmed); negative keeps full precision.
QString componentDescription(const rf::Component& component, int decimals = -1);
QString measuredDescription(const rf::TouchstoneData& data);

/// @brief Reads and parses a Touchstone file of at most 16 MiB.
/// @param ports 1 for an .s1p file, 2 for an .s2p file; the suffix must match.
/// @throws std::exception With a message fit to show to the user.
rf::TouchstoneData readTouchstoneFile(const QString& path, int ports);
