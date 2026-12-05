#include "QucsExport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <locale>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <utility>

// Qucs-S schematic format, as read by Schematic::loadDocument() and
// Schematic::pasteFromClipboard() in Qucs-S (qucs/schematic_file.cpp):
//   <Type Name active x y textX textY mirror rotation "value" visible "value" visible ...>
//   <x1 y1 x2 y2 "label" labelX labelY labelDir "nodeset">
// Components are connected only where a port or wire end lies exactly on another port or wire
// end, so every junction below is placed on wire end points and never in the middle of a wire.
//
// Geometry (component centre = (x, y), rotation 0 unless stated), from qucs/components/*.cpp:
//   R, C, L, TLIN : ports (-30,0) and (30,0). Rotation 1 makes them vertical: (0,+-30).
//   Pac           : ports (30,0) and (-30,0), and its constructor rotates it once, so it is
//                   saved with rotation 1 (vertical).
//   Tr            : ports (-30,-30), (30,-30), (30,30), (-30,30); T(V2-V3) = V1-V4.
//   GND           : port (0,0), symbol extends downwards.

namespace qucs {
namespace {

constexpr double speedOfLight = 299792458.0; // C0 of qucsator, used by TLIN.
constexpr int originX = 100;
constexpr int mainY = 200;
constexpr int lead = 40;    // wire before a series part
constexpr int branch = 100; // main-line advance after a shunt branch

// Analysis block, below the circuit. The display is aligned with the row formed by the sweep and
// equations blocks; the half width / reach are the approximate sizes of those blocks in Qucs-S.
constexpr int sweepX = originX;
constexpr int equationsX = originX + 200;
constexpr int equationsReach = 110;
constexpr int plotGap = 70; // between the equations block and the display
constexpr int plotWidth = 430;
constexpr int plotHeight = 280;
constexpr int plotMinDb = -50;
constexpr int plotMaxDb = 5;

std::string plain(double value, int digits = 8)
{
    if (!std::isfinite(value))
        throw std::invalid_argument("Qucs-S export exceeded the supported numeric range.");
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(digits) << value;
    return out.str();
}

// SI prefix form such as "3.1830989 pF". Qucs reads 'm' as milli and 'M' as mega, so a bare
// "m" unit is never produced (see lengthMm).
// Fixed-point text with at most `decimals` places and no trailing zeros ("3.50" -> "3.5").
std::string fixed(double value, int decimals)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(decimals) << value;
    auto text = out.str();
    if (text.find('.') != std::string::npos) {
        while (text.back() == '0') text.pop_back();
        if (text.back() == '.') text.pop_back();
    }
    return text == "-0" ? "0" : text;
}

// A number for a Qucs property: 8 significant digits, or at most `decimals` places when
// `decimals` is not negative.
std::string number(double value, int decimals)
{
    return decimals < 0 ? plain(value) : fixed(value, decimals);
}

std::string withUnit(double value, const std::string& unit, int decimals = -1)
{
    if (!std::isfinite(value) || value <= 0)
        throw std::invalid_argument("A Qucs-S element value is too small to represent.");
    struct Prefix { double scale; const char* name; };
    static const Prefix table[] = {{1e12, "T"}, {1e9, "G"}, {1e6, "M"}, {1e3, "k"}, {1, ""},
                                   {1e-3, "m"}, {1e-6, "u"}, {1e-9, "n"}, {1e-12, "p"}, {1e-15, "f"}};
    for (const auto& p : table)
        if (value >= p.scale * (1 - 1e-12))
            return number(value / p.scale, decimals) + " " + p.name + unit;
    return number(value * 1e15, decimals) + " f" + unit;
}

std::string lengthMm(double meters, int decimals)
{
    return number(meters * 1e3, decimals) + " mm";
}

struct Prop
{
    std::string value;
    bool visible;
};

struct Lumped
{
    char kind; // 'R', 'L' or 'C'
    std::string name;
    double value; // ohm, henry or farad
};

class Builder
{
public:
    std::vector<std::string> components;
    std::vector<std::string> wires;
    std::vector<std::string> warnings;
    std::vector<std::string> diagrams;
    int decimals = 2; // places shown for element values; negative keeps full precision
    int cx = originX;  // end of the main line
    int bottom = mainY; // lowest point of the circuit, text included

    void wire(int x1, int y1, int x2, int y2)
    {
        if (x1 == x2 && y1 == y2) return;
        if (x1 != x2 && y1 != y2)
            throw std::logic_error("Qucs-S wires must be horizontal or vertical.");
        if (x1 > x2 || y1 > y2) { std::swap(x1, x2); std::swap(y1, y2); }
        bottom = std::max(bottom, y2);
        wires.push_back("<" + std::to_string(x1) + " " + std::to_string(y1) + " "
                        + std::to_string(x2) + " " + std::to_string(y2) + " \"\" 0 0 0 \"\">");
    }

    void extendTo(int x)
    {
        wire(cx, mainY, x, mainY);
        cx = x;
    }

    void component(const std::string& type, const std::string& name, int x, int y,
                   int textX, int textY, int rotation, const std::vector<Prop>& props)
    {
        std::string line = "<" + type + " " + name + " 1 " + std::to_string(x) + " "
            + std::to_string(y) + " " + std::to_string(textX) + " " + std::to_string(textY)
            + " 0 " + std::to_string(rotation);
        int lines = 1; // the name
        for (const auto& p : props) {
            line += " \"" + p.value + "\" " + (p.visible ? "1" : "0");
            if (p.visible) ++lines;
        }
        components.push_back(line + ">");
        bottom = std::max({bottom, y + 30, y + textY + 15 * lines});
    }

    void ground(int x, int y)
    {
        components.push_back("<GND * 1 " + std::to_string(x) + " " + std::to_string(y)
                             + " 0 0 0 0>");
        bottom = std::max(bottom, y + 12);
    }

    // A lumped part centred on (x, y); vertical parts are rotated by 90 degrees.
    void lumped(const Lumped& part, int x, int y, bool vertical)
    {
        const int textX = vertical ? 15 : -26;
        const int textY = vertical ? -26 : -45;
        const int rotation = vertical ? 1 : 0;
        if (part.kind == 'R')
            component("R", part.name, x, y, textX, textY, rotation,
                      {{withUnit(part.value, "Ohm", decimals), true}, {"26.85", false}, {"0.0", false},
                       {"0.0", false}, {"26.85", false}, {"european", false}});
        else if (part.kind == 'L')
            component("L", part.name, x, y, textX, textY, rotation,
                      {{withUnit(part.value, "H", decimals), true}, {"", false}});
        else
            component("C", part.name, x, y, textX, textY, rotation,
                      {{withUnit(part.value, "F", decimals), true}, {"", false}, {"neutral", false}});
    }

    void transmissionLine(const std::string& name, double ohms, double lengthMeters, int x, int y,
                          bool vertical)
    {
        component("TLIN", name, x, y, vertical ? 15 : -26, vertical ? -26 : 20, vertical ? 1 : 0,
                  {{withUnit(ohms, "Ohm", decimals), true}, {lengthMm(lengthMeters, decimals), true},
                   {"0 dB", false},
                   {"26.85", false}});
    }

    // --- stages of the main line --------------------------------------------------------

    void series(const Lumped& part)
    {
        extendTo(cx + lead);
        lumped(part, cx + 30, mainY, false);
        cx += 60;
    }

    // Parts stacked from the main line down to ground (series RLC as a shunt branch).
    // The load at the end of the network passes advance = false: nothing follows it.
    void shuntChain(const std::vector<Lumped>& parts, bool advance = true)
    {
        int y = mainY;
        for (const auto& part : parts) {
            lumped(part, cx, y + 30, true);
            y += 60;
        }
        ground(cx, y);
        if (advance) extendTo(cx + branch);
    }

    // Parts side by side between the main line and ground (parallel RLC as a shunt branch).
    void shuntParallel(const std::vector<Lumped>& parts)
    {
        const int first = cx;
        for (std::size_t k = 0; k < parts.size(); ++k) {
            const int x = first + 120 * static_cast<int>(k);
            if (k > 0) {
                extendTo(x);
                wire(x - 120, mainY + 60, x, mainY + 60);
            }
            lumped(parts[k], x, mainY + 30, true);
        }
        ground(first, mainY + 60);
        extendTo(cx + branch);
    }

    // Parts stacked between two vertical buses (parallel RLC inserted in series).
    void seriesParallel(const std::vector<Lumped>& parts)
    {
        extendTo(cx + lead);
        const int left = cx;
        const int right = left + 60;
        for (std::size_t k = 0; k < parts.size(); ++k) {
            const int y = mainY + 60 * static_cast<int>(k);
            lumped(parts[k], left + 30, y, false);
            if (k > 0) {
                wire(left, y - 60, left, y);
                wire(right, y - 60, right, y);
            }
        }
        cx = right;
        extendTo(cx + 60);
    }

    void line(const rf::Component& c, int index)
    {
        const auto p = rf::lineParameters(c);
        if (p.attenuationNepers > 0)
            warnings.push_back("Dielectric loss of line #" + std::to_string(index)
                               + " is not exported; an ideal lossless line is used.");
        const bool through = c.connection == rf::Connection::ThroughLine;
        const bool open = c.connection == rf::Connection::OpenStub;
        if (p.lengthDegrees == 0) {
            // A zero-length line has no TLIN equivalent: through = wire, open stub = absent,
            // shorted stub = ground at the node.
            if (!through && !open) ground(cx, mainY);
            return;
        }
        // TLIN is a line in vacuum, so the physical length that gives the electrical length
        // at the reference frequency (and, being dispersionless, at every other frequency).
        const double meters = p.lengthDegrees / 360.0 * speedOfLight / (c.referenceMHz * 1e6);
        const auto name = "TL" + std::to_string(index);
        if (through) {
            extendTo(cx + lead);
            transmissionLine(name, p.impedanceOhms, meters, cx + 30, mainY, false);
            cx += 60;
        } else {
            transmissionLine(name, p.impedanceOhms, meters, cx, mainY + 30, true);
            if (!open) ground(cx, mainY + 60);
            extendTo(cx + branch);
        }
    }

    void transformer(const rf::Component& c, int index)
    {
        extendTo(cx + lead);
        const int x = cx + 30;
        // Primary (ports 1 and 4) faces the source; T = V(source side) / V(load side).
        component("Tr", "Tr" + std::to_string(index), x, mainY + 30, -26, 80, 0,
                  {{number(c.turnsRatio, decimals), true}});
        ground(x - 30, mainY + 60);
        ground(x + 30, mainY + 60);
        cx += 60;
        // Keep a following shunt branch off the secondary terminals and their ground symbols.
        extendTo(cx + lead);
    }

    void stage(const rf::Component& c, int index)
    {
        if (rf::isTransmissionLine(c.kind)) {
            line(c, index);
            return;
        }
        if (c.kind == rf::Kind::Transformer) {
            transformer(c, index);
            return;
        }
        const auto n = std::to_string(index);
        const bool shunt = c.connection == rf::Connection::Shunt;
        const double resistance = c.resistance;
        const double inductance = c.inductanceNh * 1e-9;
        const double capacitance = c.capacitancePf * 1e-12;
        if (c.kind == rf::Kind::Resistor || c.kind == rf::Kind::Inductor
            || c.kind == rf::Kind::Capacitor) {
            const char kind = c.kind == rf::Kind::Resistor ? 'R'
                : c.kind == rf::Kind::Inductor ? 'L' : 'C';
            const double value = kind == 'R' ? resistance : kind == 'L' ? inductance : capacitance;
            const Lumped part{kind, std::string(1, kind) + n, value};
            if (shunt) shuntChain({part});
            else series(part);
            return;
        }
        // Connection and internal topology are independent: a parallel RLC can be inserted in
        // series and a series RLC can be a shunt branch.
        const std::vector<Lumped> parts = {{'R', "R" + n, resistance}, {'L', "L" + n, inductance},
                                           {'C', "C" + n, capacitance}};
        const bool parallel = c.kind == rf::Kind::ParallelRlc;
        if (shunt) {
            if (parallel) shuntParallel(parts);
            else shuntChain(parts);
        } else if (parallel) {
            seriesParallel(parts);
        } else {
            for (const auto& part : parts) series(part);
        }
    }

    // Network from the source side to the load side. The model lists components from the load
    // outwards, so they are drawn in reverse order and keep their numbers from the chart.
    void network(const rf::Document& document)
    {
        for (int i = static_cast<int>(document.components.size()); i > 0; --i)
            stage(document.components[static_cast<std::size_t>(i - 1)], i);
    }
};

std::string sanitized(std::string text)
{
    for (auto& ch : text)
        if (ch == '<' || ch == '>' || ch == '=' || static_cast<unsigned char>(ch) < 0x20)
            ch = ' ';
    return text;
}

std::string safeName(const std::string& name)
{
    std::string result;
    for (const char ch : name)
        result += (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-') ? ch : '_';
    return result.empty() ? "network" : result;
}

void checkVersion(const std::string& version)
{
    const bool valid = !version.empty()
        && std::all_of(version.begin(), version.end(), [](char ch) {
               return std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '-'
                   || ch == '_' || ch == '+';
           });
    if (!valid)
        throw std::invalid_argument("The Qucs-S version must be made of digits and dots, such as 25.1.2.");
}

void checkDocument(const rf::Document& document)
{
    rf::validate(document);
    if (document.measuredLoad || std::any_of(document.components.begin(), document.components.end(),
        [](const rf::Component& c) { return c.kind == rf::Kind::Measured; }))
        throw std::invalid_argument("Qucs-S export of measured Touchstone blocks/loads is not supported. Use PNG export instead.");
}

std::string join(const std::vector<std::string>& lines)
{
    std::string text;
    for (const auto& line : lines) text += line + "\n";
    return text;
}

std::string body(const Builder& b)
{
    return "<Components>\n" + join(b.components) + "</Components>\n<Wires>\n" + join(b.wires)
        + "</Wires>\n<Diagrams>\n" + join(b.diagrams) + "</Diagrams>\n<Paintings>\n</Paintings>\n";
}

// The analysis block goes below the circuit: the S-parameter sweep, the equations that turn the
// results into dB, and a display with one trace per equation.
void addAnalysis(Builder& b, const rf::Document& document, bool twoPort)
{
    // Frequency-response settings are used when configured; otherwise a band around the chart
    // frequency.
    double startHz = document.frequencyMHz * 0.5e6;
    double stopHz = document.frequencyMHz * 1.5e6;
    int points = 201;
    bool logarithmic = false;
    if (document.frequencyResponseConfigured
        && document.frequencyResponseStopMHz > document.frequencyResponseStartMHz) {
        startHz = document.frequencyResponseStartMHz * 1e6;
        stopHz = document.frequencyResponseStopMHz * 1e6;
        points = document.frequencyResponsePoints;
        logarithmic = document.frequencyResponseLogarithmic;
    }

    const int y = (b.bottom + 100 + 9) / 10 * 10; // on the 10 px grid, below everything above
    b.component(".SP", "SP1", sweepX, y, 0, 74, 0,
                {{logarithmic ? "log" : "lin", true}, {withUnit(startHz, "Hz"), true},
                 {withUnit(stopHz, "Hz"), true}, {std::to_string(points), true}, {"no", false},
                 {"1", false}, {"2", false}, {"no", false}, {"no", false}});

    struct Trace { const char* name; const char* expression; const char* color; };
    std::vector<Trace> traces = {{"S11_dB", "dB(S[1,1])", "#0000ff"}};
    if (twoPort) {
        traces.push_back({"S21_dB", "dB(S[2,1])", "#ff0000"});
        traces.push_back({"S22_dB", "dB(S[2,2])", "#00aa00"});
    }
    std::vector<Prop> equations;
    for (const auto& t : traces)
        equations.push_back({std::string(t.name) + "=" + t.expression, true});
    equations.push_back({"yes", false}); // Export: put the results into the dataset
    b.component("Eqn", "Eqn1", equationsX, y, -28, 15, 0, equations);

    // Rectangular diagram; its position is the lower-left corner and it grows upwards. It spans
    // the same width as the sweep and equations blocks above it: its left edge is the left edge of
    // the sweep block and its right edge the right edge of the equations.
    // Rectangular diagram; its position is the lower-left corner and it grows upwards. It is
    // placed to the right of the equations block, with its top edge on the row of the sweep and
    // equations blocks.
    const int left = equationsX + equationsReach + plotGap;
    const int width = plotWidth;
    const int height = plotHeight;
    const int top = y;
    std::string diagram = "<Rect " + std::to_string(left) + " " + std::to_string(top + height)
        + " " + std::to_string(width) + " " + std::to_string(height) + " 3 #c0c0c0 1 "
        + (logarithmic ? "10" : "00") + " 1 " + plain(startHz) + " 1 " + plain(stopHz)
        + " 0 " + std::to_string(plotMinDb) + " 5 " + std::to_string(plotMaxDb)
        + " 1 -1 1 1 315 0 225 \"frequency, Hz\" \"\" \"\">";
    b.diagrams.push_back(diagram);
    for (const auto& t : traces)
        b.diagrams.push_back(std::string("<\"") + t.name + "\" " + t.color + " 0 3 0 0 0>");
    b.diagrams.push_back("</Rect>");
}

// Source port, network, termination and analysis. A real, positive starting impedance becomes a
// second port with that impedance, which gives S21 and S22; a complex one is realized with R
// and one L or C and only S11 is calculated.
Builder testBench(const rf::Document& document, int decimals)
{
    const double frequencyHz = document.frequencyMHz * 1e6;
    Builder b;
    b.decimals = decimals;

    // Source: a Qucs power port (Num=1) with the chart reference impedance, vertical, with its
    // second terminal grounded.
    b.component("Pac", "P1", originX, mainY + 30, 18, -26, 1,
                {{"1", true}, {withUnit(document.referenceOhms, "Ohm", decimals), true}, {"0 dBm", false},
                 {withUnit(frequencyHz, "Hz"), false}, {"26.85", false}});
    b.ground(originX, mainY + 60);
    b.extendTo(originX + lead);
    b.network(document);
    b.extendTo(b.cx + lead);

    const double resistance = document.startOhms.real();
    const double reactance = document.startOhms.imag();
    const bool port2 = reactance == 0 && resistance > 0;
    if (port2) {
        b.component("Pac", "P2", b.cx, mainY + 30, 18, -26, 1,
                    {{"2", true}, {withUnit(resistance, "Ohm", decimals), true}, {"0 dBm", false},
                     {withUnit(frequencyHz, "Hz"), false}, {"26.85", false}});
        b.ground(b.cx, mainY + 60);
    } else {
        std::vector<Lumped> load;
        if (resistance > 0) load.push_back({'R', "Rload", resistance});
        if (reactance != 0) {
            const double omega = 2 * std::numbers::pi * frequencyHz;
            load.push_back(reactance > 0 ? Lumped{'L', "Lload", reactance / omega}
                                         : Lumped{'C', "Cload", -1 / (omega * reactance)});
            b.warnings.push_back(
                "The starting impedance is complex, so it is realized with R and one L or C, exact only at "
                + plain(document.frequencyMHz) + " MHz, and only S11 is calculated. A real starting "
                "impedance would also give S21 and S22.");
        }
        if (load.empty()) b.ground(b.cx, mainY);
        else b.shuntChain(load, false);
    }
    addAnalysis(b, document, port2);
    return b;
}

}

Export clipboard(const rf::Document& document, const std::string& qucsVersion, int decimals)
{
    checkDocument(document);
    checkVersion(qucsVersion);
    auto b = testBench(document, decimals);
    return {"<Qucs Schematic " + qucsVersion + ">\n" + body(b), std::move(b.warnings)};
}

Export schematic(const rf::Document& document, const std::string& baseName,
                 const std::string& qucsVersion, int decimals)
{
    checkDocument(document);
    checkVersion(qucsVersion);
    auto b = testBench(document, decimals);
    const auto base = safeName(baseName);
    std::string text = "<Qucs Schematic " + qucsVersion + ">\n<Properties>\n"
        "  <View=0,0,1200,1200,1,0,0>\n  <Grid=10,10,1>\n"
        "  <DataSet=" + base + ".dat>\n  <DataDisplay=" + base + ".dpl>\n  <OpenDisplay=1>\n"
        "  <Script=" + base + ".m>\n  <RunScript=0>\n  <showFrame=0>\n"
        "  <FrameText0=" + sanitized(document.title) + ">\n  <FrameText1=Drawn By:>\n"
        "  <FrameText2=Date:>\n  <FrameText3=Revision:>\n</Properties>\n<Symbol>\n</Symbol>\n"
        + body(b);
    return {std::move(text), std::move(b.warnings)};
}

}
