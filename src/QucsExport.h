#pragma once

#include "RfModel.h"

#include <string>
#include <vector>

/// Export of the matching network to the Qucs-S schematic format.
///
/// The generator is independent of Qt: it returns plain text, and the caller decides whether
/// to put it on the clipboard or write it to a file. Both functions throw
/// std::invalid_argument when the document cannot be represented (for example measured
/// Touchstone blocks).
namespace qucs {

struct Export
{
    std::string text;                  ///< Schematic text, with '\n' line endings.
    std::vector<std::string> warnings; ///< Approximations the user should know about.
};

/// Both functions write element values (R, L, C, line impedance and length, turns ratio, load and
/// port impedances) with at most `decimals` places, trailing zeros removed: 2 by default, negative
/// for full precision. Sweep frequencies are always written in full.

/// @brief Version written when the user has not told us which Qucs-S they run.
/// Qucs-S opens older schematic versions without complaint.
inline constexpr const char* defaultFileVersion = "0.0.19";

/// @brief The same content as schematic(), in the format that Qucs-S puts on its clipboard (no
/// file properties), so that it can be pasted into an open schematic: source port, network,
/// termination, S-parameter sweep, equations in dB and a display with the traces.
///
/// Qucs-S refuses to paste text whose version differs from its own, so `qucsVersion` must be
/// the exact version of the running Qucs-S (for example "25.1.2").
Export clipboard(const rf::Document& document, const std::string& qucsVersion, int decimals = 2);

/// @brief Complete schematic: source port, network, termination and, below the circuit, an
/// S-parameter sweep, equations (S11_dB, and S21_dB / S22_dB when the starting impedance is real)
/// and a display. A real starting impedance becomes a second port.
/// `baseName` is the file name without suffix; it names the dataset Qucs-S creates.
Export schematic(const rf::Document& document, const std::string& baseName,
                 const std::string& qucsVersion = defaultFileVersion, int decimals = 2);

}
