#include "CircuitRfExport.h"

#include "FrequencyResponse.h"
#include "Touchstone.h"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <tuple>

namespace circuitrf {
namespace {

/// Significant digits, without trailing zeros.
std::string significant(double value, int digits)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(digits) << value;
    return out.str();
}

/// Fixed-point text with at most `decimals` places and no trailing zeros ("3.50" -> "3.5").
/// A negative `decimals` keeps full precision. Never turns a non-zero value into zero.
std::string number(double value, int decimals)
{
    if (decimals < 0) return significant(value, 15);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(decimals) << value;
    auto text = out.str();
    if (text.find('.') != std::string::npos) {
        while (text.back() == '0') text.pop_back();
        if (text.back() == '.') text.pop_back();
    }
    if (text == "-0") text = "0";
    return text == "0" && value != 0 ? significant(value, 3) : text;
}

/// A value that is not rounded: a frequency, a loss, or a number that is only a convention.
std::string exact(double value) { return significant(value, 15); }

/// File names must not need quoting inside the netlist.
std::string fileSafe(std::string name)
{
    for (auto& ch : name)
        if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '.' && ch != '_' && ch != '-') ch = '_';
    return name.empty() ? "network" : name;
}

std::string oneLine(std::string text)
{
    std::replace_if(text.begin(), text.end(), [](char ch) { return ch == '\n' || ch == '\r'; }, ' ');
    return text;
}

}

Export netlist(const rf::Document& document, const std::string& baseName, int decimals)
{
    using namespace rf;
    Export result;
    std::ostringstream out;
    const std::string base = fileSafe(baseName);
    const double port = document.frequencyResponseConfigured ? document.frequencyResponsePortOhms
                                                             : document.referenceOhms;
    bool lossy = false;
    bool distributed = false;
    bool hasMeasured = document.measuredLoad.has_value();

    out << "; Matching network exported from RFdude Smith Chart: " << oneLine(document.title) << "\n";
    out << "; The goal side is port 1; the components follow from the goal toward the load.\n";
    out << "Port:P1 g 0 Num=1 Z=" << number(port, decimals) << " Ohm\n";

    std::string net = "g";
    int nets = 0;
    const auto newNet = [&] { return "n" + std::to_string(++nets); };
    // Components are stored from the load toward the goal; the netlist starts at the goal.
    for (std::size_t index = document.components.size(); index > 0; --index) {
        const Component& c = document.components[index - 1];
        const std::string id = std::to_string(index);
        if (isTransmissionLine(c.kind)) {
            const auto line = lineParameters(c);
            std::string text = " Z=" + number(line.impedanceOhms, decimals) + " Ohm E=" + number(line.lengthDegrees, decimals)
                               + " deg F=" + exact(c.referenceMHz / 1000) + " GHz";
            if (line.attenuationNepers > 0) {  // total dB at F, growing with frequency, as in this program
                text += " A=" + exact(line.attenuationNepers * 8.685889638065035) + " dB";
                lossy = true;
            }
            if (c.kind != Kind::Line) distributed = true;
            if (c.connection == Connection::ThroughLine) {
                const auto next = newNet();
                out << "TLIN:TL" << id << " " << net << " " << next << text << "\n";
                net = next;
            } else if (c.connection == Connection::ShortStub) {
                out << "TLIN:TL" << id << " " << net << " 0" << text << "\n";
            } else {
                out << "TLIN:TL" << id << " " << net << " open" << id << text << "\n";  // far end left open
            }
            continue;
        }
        if (c.kind == Kind::Transformer) {
            // The primary faces the goal, and V(primary) = N * V(secondary) with N the turns ratio.
            const auto next = newNet();
            out << "Transformer:TR" << id << " " << net << " 0 " << next << " 0 N=" << number(c.turnsRatio, decimals) << "\n";
            net = next;
            continue;
        }
        if (c.kind == Kind::Measured) {
            if (c.connection != Connection::Series && c.connection != Connection::ThroughLine)
                throw std::invalid_argument("An imported Touchstone block can only be exported in series.");
            const std::string file = base + "_block" + id + ".s2p";
            result.files.push_back({file, formatTouchstone(c.measured.samples, 2, c.measured.referenceOhms)});
            const auto next = newNet();
            out << "SnP:BLK" << id << " " << net << " " << next << " NumPorts=2 File=\"" << file
                << "\" InterpMode=\"Linear\" InterpDomain=\"RI\"\n";
            net = next;
            hasMeasured = true;
            continue;
        }
        std::string type;
        std::string values;
        switch (c.kind) {
        case Kind::Resistor: type = "R"; values = "R=" + number(c.resistance, decimals) + " Ohm"; break;
        case Kind::Inductor: type = "L"; values = "L=" + number(c.inductanceNh, decimals) + " nH"; break;
        case Kind::Capacitor: type = "C"; values = "C=" + number(c.capacitancePf, decimals) + " pF"; break;
        default:
            type = c.kind == Kind::SeriesRlc ? "SRLC" : "PRLC";
            values = "R=" + number(c.resistance, decimals) + " Ohm L=" + number(c.inductanceNh, decimals)
                     + " nH C=" + number(c.capacitancePf, decimals) + " pF";
        }
        if (c.connection == Connection::Shunt) {
            out << type << ":" << type << id << " " << net << " 0 " << values << "\n";
        } else {
            const auto next = newNet();
            out << type << ":" << type << id << " " << net << " " << next << " " << values << "\n";
            net = next;
        }
    }

    // The load.
    // The impedance is rounded like the other values, so the circuit is the one that is shown.
    const auto shown = [&](double value) { return std::stod(number(value, decimals)); };
    const auto constantReflection = [&](const Complex& z) {
        const Complex gamma = (z - port) / (z + port);
        const SParameters s{gamma, 0, 0, 0};
        return formatTouchstone({{1e-3, s}, {1e9, s}}, 1, port);  // the same at every frequency
    };
    if (document.measuredLoad) {
        const std::string file = base + "_load.s1p";
        result.files.push_back({file, formatTouchstone(document.measuredLoad->samples, 1,
                                                       document.measuredLoad->referenceOhms)});
        out << "SnP:LOAD " << net << " NumPorts=1 File=\"" << file
            << "\" InterpMode=\"Linear\" InterpDomain=\"RI\"\n";
    } else {
        const Complex z{shown(document.startOhms.real()), shown(document.startOhms.imag())};
        if (z.real() < 0) throw std::invalid_argument("The starting resistance must not be negative.");
        if (z.imag() == 0 && z.real() > 0) {
            out << "Port:P2 " << net << " 0 Num=2 Z=" << number(z.real(), decimals) << " Ohm\n";
        } else {
            const std::string file = base + "_load.s1p";
            result.files.push_back({file, constantReflection(z)});
            out << "SnP:LOAD " << net << " NumPorts=1 File=\"" << file
                << "\" InterpMode=\"Linear\" InterpDomain=\"RI\"\n";
            result.warnings.push_back("The complex starting impedance is exported as a one-port Touchstone "
                                      "file with the same reflection at every frequency, as in this program.");
        }
    }

    // The analysis.
    double start = document.frequencyMHz * 0.5;
    double stop = document.frequencyMHz * 1.5;
    int points = 201;
    bool logarithmic = false;
    if (document.frequencyResponseConfigured) {
        start = document.frequencyResponseStartMHz;
        stop = document.frequencyResponseStopMHz;
        points = document.frequencyResponsePoints;
        logarithmic = document.frequencyResponseLogarithmic;
    } else if (hasMeasured) {
        std::tie(start, stop) = measuredFrequencyRange(document);
    }
    if (!(stop > start)) {  // a single frequency
        stop = start;
        points = 1;
        logarithmic = false;
    }
    out << "analysis SP1 type=sparam start=" << exact(start) << " stop=" << exact(stop)
        << " npts=" << points << (logarithmic ? " log" : "") << " Unit=MHz\n";

    if (distributed)
        result.warnings.push_back("Coaxial cables and microstrip lines are exported as ideal transmission "
                                  "lines with the same impedance and electrical length; their geometry is not exported.");
    if (lossy)
        result.warnings.push_back("Line loss is exported as the attenuation of the transmission line. circuitRF "
                                  "models lossy lines slightly differently, so |S11| can differ by about 1e-3.");
    result.netlist = out.str();
    return result;
}

}
