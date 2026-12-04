// The committed INT8 model through the C++ ONNX Runtime session, against a Python reference.
#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

#include "winnow/detector.hpp"

using namespace winnow;

namespace {
std::vector<float> synthetic_input(int size) {
  // Same formula as the Python fixture generator: x[c,y,x] = ((7x + 13y + 29c) mod 256) / 255.
  std::vector<float> t(3 * static_cast<size_t>(size) * static_cast<size_t>(size));
  size_t i = 0;
  for (int c = 0; c < 3; ++c)
    for (int y = 0; y < size; ++y)
      for (int x = 0; x < size; ++x) t[i++] = static_cast<float>((x * 7 + y * 13 + c * 29) % 256) / 255.0f;
  return t;
}
}  // namespace

TEST(Detector, LoadsModelMetadata) {
  Detector det(WINNOW_MODEL_PATH, {});
  EXPECT_EQ(det.input_size(), 640);
  EXPECT_EQ(det.names(), (std::vector<std::string>{"pedestrian", "rider", "car", "bus", "truck", "two_wheeler",
                                                   "bicycle", "autorickshaw", "animal"}));
}

TEST(Detector, RawOutputMatchesPythonOnnxRuntime) {
  // tests/data/parity_synthetic.txt holds 64 raw output values from Python ONNX Runtime 1.32.0 on
  // the same synthetic input (generator command in tests/data/README.md).
  Detector det(WINNOW_MODEL_PATH, {.threads = 1});
  auto in = synthetic_input(640);
  det.detect(in);
  const std::vector<float>& raw = det.last_raw_output();
  ASSERT_EQ(raw.size(), 13u * 8400u);

  std::ifstream f(std::string(WINNOW_TEST_DATA) + "/parity_synthetic.txt");
  ASSERT_TRUE(f) << "missing parity fixture";
  std::string line;
  int checked = 0;
  while (std::getline(f, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream ss(line);
    size_t idx = 0;
    float ref = 0;
    ss >> idx >> ref;
    ASSERT_LT(idx, raw.size());
    EXPECT_NEAR(raw[idx], ref, 1e-3f * std::max(1.0f, std::abs(ref))) << "index " << idx;
    ++checked;
  }
  EXPECT_EQ(checked, 64);
}

TEST(Detector, RejectsWrongInputSize) {
  Detector det(WINNOW_MODEL_PATH, {});
  std::vector<float> wrong(10);
  EXPECT_THROW(det.detect(wrong), std::invalid_argument);
}
