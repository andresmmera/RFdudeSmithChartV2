#pragma once

#include "RfModel.h"

#include <string_view>
#include <utility>

namespace rf {

TouchstoneData parseTouchstone(std::string_view text, int ports, const std::string& name);
std::string formatTouchstone(const std::vector<ResponseSample>& samples, int ports,
                             double referenceOhms);
void validate(const TouchstoneData& data);
SParameters measuredParameters(const TouchstoneData& data, double frequencyMHz, double portOhms);
/// Installs a one-port Touchstone file as the starting load of @p document, as the file import does:
/// the samples are stored, the response is set to the terminated S11 view over the file's frequency
/// range (401 points, linear, the file's reference impedance as port impedance), and the analysis
/// frequency is moved into the measured range.
/// @throws std::invalid_argument If @p data is not a valid one-port file or has no frequency range
/// in common with the measured blocks of the network.
void setMeasuredLoad(Document& document, TouchstoneData data);
Impedance startingImpedance(const Document& document);
Impedance startingImpedance(const Document& document, double frequencyMHz);
std::pair<double, double> measuredFrequencyRange(const Document& document);
double clampMeasuredFrequency(const Document& document, double frequencyMHz);
std::vector<double> measuredFrequencies(const Document& document);
double nearestMeasuredFrequency(const Document& document, double frequencyMHz);
double stepMeasuredFrequency(const Document& document, double frequencyMHz, int direction);

}
