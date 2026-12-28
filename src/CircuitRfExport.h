#pragma once

#include "RfModel.h"

#include <string>
#include <vector>

/// Export of the matching network to circuitRF (https://github.com/potatobeanradio/circuitRF).
///
/// The result is a circuitRF netlist (.cnl) and the Touchstone files it refers to. circuitRF
/// simulates it directly (`circuitrf sparam network.cnl`) and can draw the schematic from it
/// (`circuitrf netlist network.cnl --to-schematic -o network.csch`).
///
/// The generator is independent of Qt: it returns plain text, and the caller decides where to
/// write it. It throws std::invalid_argument when the document cannot be represented.
namespace circuitrf {

/// A file that the netlist refers to. It has to be written next to the netlist.
struct File
{
    std::string name;  ///< File name without folder, derived from the base name.
    std::string text;  ///< Touchstone data.
};

struct Export
{
    std::string netlist;               ///< Netlist text, with '\n' line endings.
    std::vector<File> files;           ///< Touchstone files: the imported load and blocks, or a constant load.
    std::vector<std::string> warnings; ///< Approximations the user should know about.
};

/// @brief The test bench of the terminated S11 view: a port on the goal side, the network, and
/// the load, followed by an S-parameter analysis over the response sweep of the document.
/// @details Element values (R, L, C, line impedance and electrical length, turns ratio, and the
/// port and load impedances) are written with at most `decimals` places in the units the program
/// shows (ohm, nH, pF, degrees), trailing zeros removed, as the Qucs-S export does. The caller
/// passes the document's setting (Document::decimalPlaces). A negative `decimals` keeps 15
/// significant digits, so that the simulation agrees with this program's own calculation to
/// rounding error. A value that would round to zero keeps 3 significant digits instead, because
/// a component of zero is not valid. The reference frequency, the line loss, the sweep and
/// Touchstone data are never rounded.
///
/// - The source port has the port impedance of the response view (the chart reference
///   impedance when the response has not been configured).
/// - An imported one-port load becomes a Touchstone block with complex-linear interpolation, as
///   in this program. A real starting impedance becomes a second port, which adds S21 and S22.
///   A complex one is written as a one-port Touchstone file of constant reflection, which is
///   exact at every frequency (a resistor with a reactance would be exact at one frequency only).
/// - Lines, coaxial cables and microstrip become ideal transmission lines with the same
///   impedance, electrical length and loss; stubs are open or grounded lines.
/// - Imported two-port blocks become Touchstone blocks whose port 1 faces the goal.
/// - The sweep is the one of the response view; without one, the measured frequency range of the
///   imported data, or half to one and a half times the analysis frequency.
///
/// `baseName` is the netlist's file name without suffix; the Touchstone files are named after it
/// (`<base>_load.s1p`, `<base>_block<N>.s2p`).
/// @throws std::invalid_argument For a negative starting resistance, or an imported block that is
/// not in series.
Export netlist(const rf::Document& document, const std::string& baseName, int decimals);

}
