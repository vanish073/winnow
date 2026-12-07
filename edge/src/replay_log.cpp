#include "winnow/replay_log.hpp"

#include <algorithm>
#include <fstream>
#include <regex>
#include <stdexcept>

namespace winnow {

namespace {
const std::regex kVideo(R"re("type":"video","width":(\d+),"height":(\d+),"fps":([-0-9.eE]+),"names":\[([^\]]*)\])re");
const std::regex kName(R"re("([^"]*)")re");
const std::regex kDetHead(R"re("type":"det","t":([-0-9.eE]+),)re");
const std::regex kGop(R"re("type":"gop","i":(\d+),"t":([-0-9.eE]+),.*"decode":(true|false),.*"stage0":(true|false))re");
const std::regex kBox(R"re(\["([^"]+)",([-+0-9.eE]+),([-+0-9.eE]+),([-+0-9.eE]+),([-+0-9.eE]+),([-+0-9.eE]+)\])re");
}  // namespace

void ReplayLog::parse_line(const std::string& line) {
  std::smatch m;
  if (std::regex_search(line, m, kVideo)) {
    width = std::stoi(m[1]);
    height = std::stoi(m[2]);
    fps = std::stod(m[3]);
    names.clear();
    const std::string list = m[4];
    for (auto it = std::sregex_iterator(list.begin(), list.end(), kName); it != std::sregex_iterator(); ++it)
      names.push_back((*it)[1]);
    return;
  }
  if (line.find("\"type\":\"gop\"") != std::string::npos) {
    if (std::regex_search(line, m, kGop))
      gops.push_back(LoggedGop{std::stol(m[1]), std::stod(m[2]), m[3] == "true", m[4] == "true"});
    return;
  }
  if (!std::regex_search(line, m, kDetHead)) return;
  if (names.empty()) throw std::runtime_error("replay log: detections before the video line");
  LoggedFrame f;
  f.t = std::stod(m[1]);
  const size_t b = line.find("\"boxes\":[");
  const size_t e = line.find("],\"tracks\"");
  if (b == std::string::npos) throw std::runtime_error("replay log: det line without boxes");
  const std::string boxes = line.substr(b, e == std::string::npos ? std::string::npos : e - b);
  for (auto it = std::sregex_iterator(boxes.begin(), boxes.end(), kBox); it != std::sregex_iterator(); ++it) {
    const std::smatch& x = *it;
    const auto pos = std::find(names.begin(), names.end(), x[1].str());
    if (pos == names.end()) throw std::runtime_error("replay log: unknown class " + x[1].str());
    f.dets.push_back(Detection{static_cast<int>(pos - names.begin()), std::stof(x[2]), std::stof(x[3]),
                               std::stof(x[4]), std::stof(x[5]), std::stof(x[6])});
  }
  frames.push_back(std::move(f));
}

std::vector<LoggedFrame> ReplayLog::stage0_frames() const {
  if (gops.empty()) throw std::runtime_error("replay log has no Stage-0 decisions per GOP");
  std::vector<LoggedFrame> out;
  size_t g = 0;
  for (const LoggedFrame& f : frames) {
    while (g + 1 < gops.size() && gops[g + 1].t <= f.t + 1e-6) ++g;
    if (gops[g].t > f.t + 1e-6) throw std::runtime_error("replay log: frame before the first GOP");
    if (!gops[g].decoded) throw std::runtime_error("replay log: frame in a GOP that was not decoded");
    if (gops[g].stage0) out.push_back(f);
  }
  return out;
}

ReplayLog ReplayLog::read(const std::string& path) {
  std::ifstream in(path);
  if (!in) throw std::runtime_error("can't read " + path);
  ReplayLog log;
  std::string line;
  while (std::getline(in, line)) log.parse_line(line);
  if (log.names.empty()) throw std::runtime_error(path + ": no video line (log from an older winnow_edge?)");
  return log;
}

}  // namespace winnow
